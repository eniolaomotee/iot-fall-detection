// =====================================================================
//  Fall-detection lab - ESP32 SAMPLING node
//  ESP32 + MPU6050 + SSD1306 OLED on one I2C bus.
//
//  Samples the IMU at 100 Hz in a FreeRTOS task and publishes the raw data
//  in batches to the broker ESP32; the fall-logic ESP32 runs the detector.
//    iot/fall/node01/raw        QoS 0   10 samples per message, 10 msg/s
//    iot/fall/node01/telemetry  QoS 0   2 Hz summary for the dashboard
//    iot/fall/node01/status     QoS 0, retained, heartbeat every 5 s
//  and shows the detector state it receives from the logic node:
//    iot/fall/node01/state      (retained, published by logic01)
//
//  If the broker is unreachable, up to BACKLOG_BATCHES raw batches (5 s) are
//  kept and sent when the link returns, so the logic node still analyses
//  them (late). Longer outages lose data: the logic node counts the gaps.
//
//  Libraries: Adafruit MPU6050, Adafruit SSD1306 (+ GFX, BusIO, Unified
//  Sensor), MQTT by Joel Gaehwiler (256dpi) >= 2.5, ArduinoJson >= 7
//  Board: ESP32-S3-WROOM-1 (DevKitC-1) -> Tools > Board > "ESP32S3 Dev Module".
//    I2C on GPIO 8 (SDA) / 9 (SCL), see config.h. Use the USB port marked UART
//    (or COM) for upload and Serial Monitor; on the other port ("USB"), set
//    Tools > USB CDC On Boot > Enabled first. Classic ESP32 boards also work
//    ("ESP32 Dev Module", I2C 21/22).
//  Works on its own: without Wi-Fi or broker the OLED shows Accel, rate and
//  "Logic: NO LINK", and the raw stream is still available on Serial.
//  Serial 115200: 1/0/r = raw sample stream on/off/toggle, s = status
//  Educational prototype - not a certified medical or emergency device.
// =====================================================================

#if __has_include("config.h")
#include "config.h"
#else
#error "Copy config.example.h to config.h and fill in your Wi-Fi / MQTT settings."
#endif

#include <WiFi.h>
#include <Wire.h>
#include <time.h>
#include <sys/time.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <MQTT.h>
#include <ArduinoJson.h>

#define T_NODE "iot/fall/" DEVICE_ID
static const char T_RAW[] = T_NODE "/raw";
static const char T_TELEMETRY[] = T_NODE "/telemetry";
static const char T_STATUS[] = T_NODE "/status";
static const char T_STATE[] = T_NODE "/state";

Adafruit_MPU6050 mpu;
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
bool oledOk = false;
WiFiClient net;
MQTTClient mqtt(1024, 1024);

// ---------------------------------------------------------------------
// Sensor task -> loop()
// ---------------------------------------------------------------------
struct Sample {
  uint32_t t;        // millis() when read
  int16_t a[3];      // milli-g
  int16_t g[3];      // deci-degrees per second
};
QueueHandle_t sampleQueue;
SemaphoreHandle_t i2cMutex;
volatile uint32_t totalSamples = 0, i2cErrors = 0, queueOverflows = 0;
volatile bool rawSerial = false;
volatile float lastMag = 1.0f;

float gyroBias[3] = {0, 0, 0};
float accelScale = 1.0f;

// ---------------------------------------------------------------------
// Batching and backlog (loop() only)
// ---------------------------------------------------------------------
Sample batch[BATCH_SAMPLES];
int batchN = 0;
uint32_t batchSeq = 0;
static const int RAW_MAX = 768;
char backlog[BACKLOG_BATCHES][RAW_MAX];
int backHead = 0, backCount = 0;
uint32_t batchesSent = 0, batchesDropped = 0;

// Telemetry window
float winSum = 0, winMax = 0, winGyroMax = 0;
uint32_t winN = 0, telemetrySeq = 0;

// Detector state received from the logic node
char logicState[16] = "?";
bool logicAlert = false;
float logicPeak = 0;
uint32_t lastStateAt = 0;

uint32_t nextMqttAttempt = 0, mqttBackoff = 1000, mqttConnects = 0, lastWifiKick = 0;
uint32_t lastTelemetry = 0, lastStatus = 0, lastOled = 0;
float rateHz = 0;
uint32_t rateT = 0, rateSamples = 0;

// ---------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------
bool timeSynced() { return time(nullptr) > 1700000000; }
int64_t epochMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}
void putTimestamp(JsonDocument &doc, const char *key, int64_t ms) {
  if (ms <= 0) { doc[key] = nullptr; return; }
  char buf[32];
  time_t s = ms / 1000;
  struct tm tmv;
  gmtime_r(&s, &tmv);
  size_t n = strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tmv);
  snprintf(buf + n, sizeof(buf) - n, ".%03dZ", (int)(ms % 1000));
  doc[key] = buf;
}

// ---------------------------------------------------------------------
// IMU
// ---------------------------------------------------------------------
bool readImu(float &ax, float &ay, float &az, float &gx, float &gy, float &gz) {
  sensors_event_t a, g, temp;
  if (xSemaphoreTake(i2cMutex, pdMS_TO_TICKS(40)) != pdTRUE) return false;
  bool ok = mpu.getEvent(&a, &g, &temp);
  xSemaphoreGive(i2cMutex);
  if (!ok) return false;
  const float G = 9.80665f, RAD2DEG = 57.2957795f;
  ax = a.acceleration.x / G * accelScale;
  ay = a.acceleration.y / G * accelScale;
  az = a.acceleration.z / G * accelScale;
  gx = g.gyro.x * RAD2DEG - gyroBias[0];
  gy = g.gyro.y * RAD2DEG - gyroBias[1];
  gz = g.gyro.z * RAD2DEG - gyroBias[2];
  return true;
}

// Sensor still: removes gyro bias and scales |a| to 1 g. A single orientation
// cannot separate per-axis accelerometer offsets (documented limitation).
void calibrateAtRest() {
  const int N = 300;
  double sa[3] = {0}, sg[3] = {0};
  int got = 0;
  for (int i = 0; i < N; i++) {
    float ax, ay, az, gx, gy, gz;
    if (readImu(ax, ay, az, gx, gy, gz)) {
      sa[0] += ax; sa[1] += ay; sa[2] += az;
      sg[0] += gx; sg[1] += gy; sg[2] += gz;
      got++;
    }
    delay(5);
  }
  if (got < N / 2) { Serial.println("[cal] too few samples, skipped"); return; }
  for (int k = 0; k < 3; k++) gyroBias[k] = sg[k] / got;
  float mx = sa[0] / got, my = sa[1] / got, mz = sa[2] / got;
  float mag = sqrtf(mx * mx + my * my + mz * mz);
  if (mag > 0.8f && mag < 1.2f) accelScale = 1.0f / mag;
  Serial.printf("[cal] rest |a|=%.4f g -> scale %.4f; gyro bias %.2f %.2f %.2f dps\n", mag, accelScale,
                gyroBias[0], gyroBias[1], gyroBias[2]);
}

static int16_t clamp16(float v) { return v > 32767 ? 32767 : (v < -32768 ? -32768 : (int16_t)lroundf(v)); }

void sensorTask(void *) {
  TickType_t lastWake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
    float ax, ay, az, gx, gy, gz;
    if (!readImu(ax, ay, az, gx, gy, gz)) { i2cErrors++; continue; }
    Sample s;
    s.t = millis();
    s.a[0] = clamp16(ax * 1000); s.a[1] = clamp16(ay * 1000); s.a[2] = clamp16(az * 1000);
    s.g[0] = clamp16(gx * 10);   s.g[1] = clamp16(gy * 10);   s.g[2] = clamp16(gz * 10);
    if (xQueueSend(sampleQueue, &s, 0) != pdTRUE) queueOverflows++;
    totalSamples++;
    lastMag = sqrtf(ax * ax + ay * ay + az * az);
    if (rawSerial)  // same format as before: python/trial_logger.py --serial reads it
      Serial.printf("R,%lu,%.3f,%.3f,%.3f,%.1f,%.1f,%.1f\n", (unsigned long)s.t, s.a[0] / 1000.0f,
                    s.a[1] / 1000.0f, s.a[2] / 1000.0f, s.g[0] / 10.0f, s.g[1] / 10.0f, s.g[2] / 10.0f);
  }
}

// ---------------------------------------------------------------------
// Raw batches
// ---------------------------------------------------------------------
void pushBacklog(const char *json) {
  if (backCount == BACKLOG_BATCHES) {  // full: drop the oldest
    backHead = (backHead + 1) % BACKLOG_BATCHES;
    backCount--;
    batchesDropped++;
  }
  strncpy(backlog[(backHead + backCount) % BACKLOG_BATCHES], json, RAW_MAX - 1);
  backlog[(backHead + backCount) % BACKLOG_BATCHES][RAW_MAX - 1] = 0;
  backCount++;
}

void closeBatch() {
  JsonDocument doc;
  doc["schema_version"] = 1;
  doc["device_id"] = DEVICE_ID;
  doc["seq"] = ++batchSeq;
  uint32_t t0 = batch[0].t;
  doc["t0_ms"] = t0;
  // UTC of the first sample: current UTC minus how long ago it was taken
  if (timeSynced()) doc["epoch_ms"] = epochMs() - (int64_t)(millis() - t0);
  else doc["epoch_ms"] = nullptr;
  JsonArray tt = doc["t_ms"].to<JsonArray>();
  JsonArray a = doc["a_mg"].to<JsonArray>();
  JsonArray g = doc["g_ddps"].to<JsonArray>();
  for (int i = 0; i < batchN; i++) {
    tt.add(batch[i].t - t0);
    for (int k = 0; k < 3; k++) a.add(batch[i].a[k]);
    for (int k = 0; k < 3; k++) g.add(batch[i].g[k]);
  }
  char out[RAW_MAX];
  size_t n = serializeJson(doc, out, sizeof(out));
  if (n > 0 && n < sizeof(out) - 1) pushBacklog(out);
  batchN = 0;
}

void drainSamples() {
  Sample s;
  while (xQueueReceive(sampleQueue, &s, 0) == pdTRUE) {
    batch[batchN++] = s;
    float mag = sqrtf((float)s.a[0] * s.a[0] + (float)s.a[1] * s.a[1] + (float)s.a[2] * s.a[2]) / 1000.0f;
    float gmag = sqrtf((float)s.g[0] * s.g[0] + (float)s.g[1] * s.g[1] + (float)s.g[2] * s.g[2]) / 10.0f;
    winSum += mag; winN++;
    if (mag > winMax) winMax = mag;
    if (gmag > winGyroMax) winGyroMax = gmag;
    if (batchN == BATCH_SAMPLES) closeBatch();
  }
}

void flushBacklog() {
  // Up to 5 batches per pass: catches up after an outage without starving loop().
  for (int k = 0; k < 5 && backCount > 0 && mqtt.connected(); k++) {
    if (!mqtt.publish(T_RAW, backlog[backHead], false, 0)) break;
    backHead = (backHead + 1) % BACKLOG_BATCHES;
    backCount--;
    batchesSent++;
  }
}

// ---------------------------------------------------------------------
// Telemetry, status, state from the logic node
// ---------------------------------------------------------------------
void publishTelemetry() {
  if (winN == 0) return;
  JsonDocument doc;
  doc["schema_version"] = 1;
  doc["device_id"] = DEVICE_ID;
  doc["seq"] = ++telemetrySeq;
  doc["device_uptime_ms"] = millis();
  putTimestamp(doc, "timestamp_utc", timeSynced() ? epochMs() : 0);
  doc["accel_mag_g"] = roundf(lastMag * 1000) / 1000;
  doc["accel_mag_mean_g"] = roundf(winSum / winN * 1000) / 1000;
  doc["accel_mag_max_g"] = roundf(winMax * 1000) / 1000;
  doc["gyro_max_dps"] = roundf(winGyroMax * 10) / 10;
  doc["samples"] = winN;
  doc["state"] = logicState;  // as last reported by the logic node
  doc["rssi_dbm"] = WiFi.RSSI();
  winSum = winMax = winGyroMax = 0;
  winN = 0;
  char out[512];
  serializeJson(doc, out, sizeof(out));
  mqtt.publish(T_TELEMETRY, out, false, 0);
}

void publishStatus() {
  JsonDocument doc;
  doc["schema_version"] = 1;
  doc["device_id"] = DEVICE_ID;
  doc["online"] = true;
  doc["role"] = "sampler";
  doc["firmware_version"] = FIRMWARE_VERSION;
  doc["ip"] = WiFi.localIP().toString();
  doc["rssi_dbm"] = WiFi.RSSI();
  doc["device_uptime_ms"] = millis();
  putTimestamp(doc, "timestamp_utc", timeSynced() ? epochMs() : 0);
  doc["time_synced"] = timeSynced();
  doc["sample_rate_hz"] = roundf(rateHz * 10) / 10;
  doc["i2c_errors"] = (uint32_t)i2cErrors;
  doc["queue_overflows"] = (uint32_t)queueOverflows;
  doc["raw_batches_sent"] = batchesSent;
  doc["raw_backlog"] = backCount;
  doc["raw_batches_dropped"] = batchesDropped;
  doc["mqtt_reconnects"] = mqttConnects;
  char out[640];
  serializeJson(doc, out, sizeof(out));
  mqtt.publish(T_STATUS, out, true, 0);  // retained => QoS 0 (ESP32 broker limitation)
}

void onMessage(String &topic, String &payload) {
  if (topic != T_STATE) return;
  JsonDocument doc;
  if (deserializeJson(doc, payload)) return;
  strncpy(logicState, doc["state"] | "?", sizeof(logicState) - 1);
  logicAlert = doc["alert"] | false;
  logicPeak = doc["last_peak_g"] | 0.0f;
  lastStateAt = millis();
}

// ---------------------------------------------------------------------
// Connectivity
// ---------------------------------------------------------------------
void maintainWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (millis() - lastWifiKick > 10000) {
    lastWifiKick = millis();
    Serial.println("[wifi] reconnecting...");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}

void maintainMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  if ((int32_t)(millis() - nextMqttAttempt) < 0) return;
  char clientId[48];
  snprintf(clientId, sizeof(clientId), "%s-%08lx", DEVICE_ID, (unsigned long)esp_random());
  // connect() blocks loop() up to the timeout; samples keep queuing meanwhile
  if (mqtt.connect(clientId, MQTT_USER, MQTT_PASSWORD)) {
    Serial.println("[mqtt] connected");
    mqttConnects++;
    mqttBackoff = 1000;
    mqtt.subscribe(T_STATE, 0);
    publishStatus();
  } else {
    Serial.printf("[mqtt] connect failed: err %d rc %d, retry in %lu ms\n", (int)mqtt.lastError(),
                  (int)mqtt.returnCode(), (unsigned long)mqttBackoff);
    nextMqttAttempt = millis() + mqttBackoff;
    mqttBackoff = mqttBackoff * 2 > 30000 ? 30000 : mqttBackoff * 2;
  }
}

// ---------------------------------------------------------------------
// OLED
// ---------------------------------------------------------------------
void oledMessage(const char *l1, const char *l2) {
  if (!oledOk) return;
  oled.clearDisplay();
  oled.setTextSize(1);
  oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 0);
  oled.println("FALL MONITOR / " DEVICE_ID);
  oled.setCursor(0, 24);
  oled.println(l1);
  oled.println(l2);
  oled.display();
}

void drawOled() {
  if (!oledOk) return;
  bool logicFresh = lastStateAt && millis() - lastStateAt < 3000;
  // Skip while the logic node is evaluating a candidate: a full redraw holds
  // the shared I2C bus ~25 ms and delays IMU reads.
  if (logicFresh && (!strcmp(logicState, "CANDIDATE") || !strcmp(logicState, "VERIFY"))) return;
  const char *link = WiFi.status() != WL_CONNECTED ? "NO WIFI" : mqtt.connected() ? "OK" : "OFFLINE";
  if (xSemaphoreTake(i2cMutex, pdMS_TO_TICKS(20)) != pdTRUE) return;
  oled.clearDisplay();
  oled.setTextSize(1);
  oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 0);
  oled.println("FALL MONITOR / " DEVICE_ID);
  oled.drawFastHLine(0, 10, 128, SSD1306_WHITE);
  if (logicFresh && logicAlert) {
    oled.setCursor(0, 14);
    oled.printf("Peak: %.2f g\n", logicPeak);
    oled.setTextSize(2);
    oled.setCursor(0, 26);
    oled.println("POSSIBLE");
    oled.println("FALL");
    oled.setTextSize(1);
  } else {
    oled.setCursor(0, 14);
    oled.printf("Accel: %.2f g\n", lastMag);
    oled.setCursor(0, 26);
    oled.printf("Logic: %s\n", logicFresh ? logicState : "NO LINK");
    oled.setCursor(0, 38);
    oled.printf("MQTT: %s\n", link);
    oled.setCursor(0, 50);
    oled.printf("%.0f Hz  buf:%d", rateHz, backCount);
  }
  oled.display();
  xSemaphoreGive(i2cMutex);
}

void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'r' || c == '1' || c == '0') {
      rawSerial = (c == 'r') ? !rawSerial : (c == '1');
      Serial.printf("# raw stream %s\n", rawSerial ? "ON" : "OFF");
    } else if (c == 's') {
      Serial.printf("# wifi=%d mqtt=%d rate=%.1fHz i2c_err=%lu qovf=%lu sent=%lu backlog=%d dropped=%lu logic=%s\n",
                    WiFi.status() == WL_CONNECTED, mqtt.connected(), rateHz, (unsigned long)i2cErrors,
                    (unsigned long)queueOverflows, (unsigned long)batchesSent, backCount,
                    (unsigned long)batchesDropped, logicState);
    }
  }
}

// ---------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n# Sampling node " DEVICE_ID " fw " FIRMWARE_VERSION);

  i2cMutex = xSemaphoreCreateMutex();
  sampleQueue = xQueueCreate(256, sizeof(Sample));  // 2.5 s of samples

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(400000);
  oledOk = oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (!oledOk) Serial.println("[oled] not found - check address 0x3C/0x3D");
  oledMessage("Starting...", "");
  if (!mpu.begin(MPU_ADDR, &Wire)) {
    Serial.println("[imu] MPU6050 not found - run the I2C scanner");
    oledMessage("MPU6050 NOT FOUND", "check wiring/addr");
    while (true) delay(1000);
  }
  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
  mpu.setGyroRange(MPU6050_RANGE_1000_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_44_HZ);
  oledMessage("Calibrating...", "keep sensor still");
  calibrateAtRest();

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // modem sleep adds 100+ ms of jitter to a 10 msg/s stream
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWifiKick = millis();
  configTime(0, 0, NTP_SERVER);

  mqtt.begin(MQTT_HOST, MQTT_PORT, net);
  mqtt.setKeepAlive(10);
  mqtt.setCleanSession(true);
  mqtt.setTimeout(2000);
  mqtt.onMessage(onMessage);

  xTaskCreatePinnedToCore(sensorTask, "sensor", 4096, nullptr, 3, nullptr, 1);
  rateT = millis();
}

void loop() {
  handleSerial();
  maintainWifi();
  maintainMqtt();
  if (mqtt.connected()) mqtt.loop();
  drainSamples();
  flushBacklog();

  uint32_t now = millis();
  if (now - lastTelemetry >= TELEMETRY_MS) {
    lastTelemetry = now;
    if (mqtt.connected()) publishTelemetry();
  }
  if (mqtt.connected() && now - lastStatus >= 5000) {
    lastStatus = now;
    publishStatus();
  }
  if (now - rateT >= 5000) {
    uint32_t total = totalSamples;
    rateHz = (total - rateSamples) * 1000.0f / (now - rateT);
    rateSamples = total;
    rateT = now;
  }
  if (now - lastOled >= OLED_REFRESH_MS) {
    lastOled = now;
    drawOled();
  }
  delay(1);
}
