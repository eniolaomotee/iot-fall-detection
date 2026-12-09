// =====================================================================
//  Fall-detection lab - ESP32 LOGIC node
//  Subscribes to the sampler's raw batches, runs the detector, and
//  publishes its state back for the sampler's OLED.
//    in : iot/fall/node01/raw
//    out: iot/fall/node01/state   (retained, at least every 3 s)
//         iot/fall/node01/event   (one JSON message per confirmed alert)
//  Libraries: MQTT by Joel Gaehwiler (256dpi), ArduinoJson >= 7
//  Educational prototype - not a certified medical or emergency device.
// =====================================================================

#if __has_include("config.h")
#include "config.h"
#else
#error "Copy config.example.h to config.h and fill in your Wi-Fi / MQTT settings."
#endif
#include <WiFi.h>
#include <MQTT.h>
#include <ArduinoJson.h>
#include <Preferences.h>

#define T_NODE "iot/fall/" DEVICE_ID
static const char T_RAW[]   = T_NODE "/raw";
static const char T_STATE[] = T_NODE "/state";
static const char T_EVENT[] = T_NODE "/event";

#define ALGORITHM_VERSION "baseline-1"
// Events use QoS 1 (at-least-once), as the brief asks. Tested with the ESP32
// broker: events arrive and the node stays connected. Duplicates are possible,
// so the dashboard must drop repeated event_id values.
const int EVENT_QOS = 1;

WiFiClient net;
MQTTClient mqtt(1024, 1024);           // raw batches are ~550 bytes

const char *state = "NORMAL";
float lastPeakG = 0;
uint32_t lastSeq = 0, gaps = 0, batches = 0;
uint32_t lastStatePub = 0, lastReport = 0, nextAttempt = 0;

// ---------------------------------------------------------------------
// Detector settings (starting values; tune from training trials only)
// ---------------------------------------------------------------------
const float    IMPACT_G     = 2.5f;    // magnitude that starts a candidate
const uint32_t SETTLE_MS    = 500;     // wait after impact before judging
const uint32_t VERIFY_MS    = 2000;    // observation window
const float    STILL_G      = 0.15f;   // "still" = magnitude within 1 g +/- this
const float    STILL_DPS    = 30.0f;   // "still" = gyro below this
const float    STILL_RATIO  = 0.8f;    // fraction of the window that must be still
const uint32_t COOLDOWN_MS  = 5000;    // how long ALERT is held

enum Det { NORMAL, CANDIDATE, VERIFY, ALERT };
Det det = NORMAL;
uint32_t stateSince = 0;               // sample time when the current state began
uint32_t stillCount = 0, verifyCount = 0;
bool alertPending = false;             // set by the detector, handled in loop()
const char *lastPublished = nullptr;   // state name last sent on T_STATE

// Evidence collected for the event message
uint32_t impactT = 0;                  // sampler time of the impact
float gyroPeak = 0;                    // highest rotation rate around the impact
float motionSum = 0;                   // sum of |magnitude - 1 g| during VERIFY
float postMotion = 0, stillRatio = 0;  // results of the VERIFY window

// Event numbering survives reboots (stored in flash), so IDs never repeat.
Preferences prefs;
uint32_t eventSeq = 0;
char eventBuf[512];
bool eventReady = false;               // built, waiting to be sent

void enter(Det next, uint32_t tMs) {
  static const char *names[] = {"NORMAL", "CANDIDATE", "VERIFY", "ALERT"};
  det = next;
  state = names[next];
  stateSince = tMs;
}

// Called once per sample, in time order. All timing uses the sample's own
// timestamp (tMs), because batches can arrive late after an outage.
void processSample(uint32_t tMs, float magG, float gyroDps) {
  uint32_t elapsed = tMs - stateSince;

  switch (det) {
    case NORMAL:
      // An acceleration spike starts a candidate. It is not yet a fall.
      if (magG > IMPACT_G) {
        lastPeakG = magG;
        gyroPeak = gyroDps;
        impactT = tMs;
        enter(CANDIDATE, tMs);
      }
      break;

    case CANDIDATE:
      // Let the impact and its bounces finish, keeping the highest peak.
      if (magG > lastPeakG) lastPeakG = magG;
      if (gyroDps > gyroPeak) gyroPeak = gyroDps;
      if (elapsed >= SETTLE_MS) {
        stillCount = 0;
        verifyCount = 0;
        motionSum = 0;
        enter(VERIFY, tMs);
      }
      break;

    case VERIFY:
      // Count how much of the observation window the sensor lies still:
      // magnitude close to 1 g (gravity only) and little rotation.
      verifyCount++;
      motionSum += fabsf(magG - 1.0f);
      if (fabsf(magG - 1.0f) < STILL_G && gyroDps < STILL_DPS) stillCount++;
      if (elapsed >= VERIFY_MS) {
        float ratio = verifyCount > 0 ? (float)stillCount / verifyCount : 0;
        if (ratio >= STILL_RATIO) {
          stillRatio = ratio;
          postMotion = motionSum / verifyCount;
          alertPending = true;         // impact followed by inactivity
          enter(ALERT, tMs);
        } else {
          enter(NORMAL, tMs);          // kept moving: reject the candidate
        }
      }
      break;

    case ALERT:
      // Hold the alert, ignoring new impacts, then re-arm.
      if (elapsed >= COOLDOWN_MS) enter(NORMAL, tMs);
      break;
  }
}

void onMessage(String &topic, String &payload) {
  if (topic != T_RAW) return;
  JsonDocument doc;
  if (deserializeJson(doc, payload)) return;

  uint32_t seq = doc["seq"];
  if (lastSeq && seq != lastSeq + 1) gaps++;      // lost batches
  lastSeq = seq;
  batches++;

  uint32_t t0 = doc["t0_ms"];
  JsonArray tt = doc["t_ms"], a = doc["a_mg"], g = doc["g_ddps"];
  for (size_t i = 0; i < tt.size(); i++) {
    float ax = a[3 * i].as<float>(), ay = a[3 * i + 1].as<float>(), az = a[3 * i + 2].as<float>();
    float gx = g[3 * i].as<float>(), gy = g[3 * i + 1].as<float>(), gz = g[3 * i + 2].as<float>();
    float magG    = sqrtf(ax * ax + ay * ay + az * az) / 1000.0f;
    float gyroDps = sqrtf(gx * gx + gy * gy + gz * gz) / 10.0f;
    processSample(t0 + tt[i].as<uint32_t>(), magG, gyroDps);
  }
}

void publishState() {
  JsonDocument doc;
  doc["state"] = state;
  doc["alert"] = strcmp(state, "ALERT") == 0;
  doc["last_peak_g"] = lastPeakG;
  char out[128];
  serializeJson(doc, out, sizeof(out));
  mqtt.publish(T_STATE, out, true, 0);
  lastPublished = state;
}

// Builds the event JSON (fields from slide 17 of the brief) into eventBuf.
void buildEvent() {
  char id[32];
  snprintf(id, sizeof(id), "%s-%06lu", DEVICE_ID, (unsigned long)eventSeq);
  JsonDocument doc;
  doc["schema_version"] = 1;
  doc["device_id"] = DEVICE_ID;
  doc["event_id"] = id;
  doc["device_uptime_ms"] = impactT;   // sampler clock at the impact
  doc["timestamp_utc"] = nullptr;      // no internet time on the broker's network;
                                       // the dashboard adds its receive time
  doc["state"] = "POSSIBLE_FALL";
  doc["accel_peak_g"] = roundf(lastPeakG * 100) / 100;
  doc["post_impact_motion_g"] = roundf(postMotion * 1000) / 1000;
  doc["gyro_peak_dps"] = roundf(gyroPeak * 10) / 10;
  doc["still_ratio"] = roundf(stillRatio * 100) / 100;
  doc["algorithm_version"] = ALGORITHM_VERSION;
  serializeJson(doc, eventBuf, sizeof(eventBuf));
}

void maintainMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected()) return;
  if ((int32_t)(millis() - nextAttempt) < 0) return;
  char id[32];
  snprintf(id, sizeof(id), "logic01-%08lx", (unsigned long)esp_random());
  if (mqtt.connect(id, MQTT_USER, MQTT_PASSWORD)) {
    Serial.println("[mqtt] connected");
    mqtt.subscribe(T_RAW, 0);
  } else {
    nextAttempt = millis() + 2000;
  }
}

void setup() {
  Serial.begin(115200);
  prefs.begin("fall", false);
  eventSeq = prefs.getUInt("seq", 0);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  mqtt.begin(MQTT_HOST, MQTT_PORT, net);
  mqtt.setTimeout(2000);
  mqtt.onMessage(onMessage);
}

void loop() {
  maintainMqtt();
  if (mqtt.connected()) mqtt.loop();

  uint32_t now = millis();
  // Heartbeat every second, plus immediately whenever the state changes.
  if (mqtt.connected() && (state != lastPublished || now - lastStatePub >= 1000)) {
    lastStatePub = now;
    publishState();
  }
  if (alertPending) {
    alertPending = false;
    eventSeq++;
    prefs.putUInt("seq", eventSeq);
    buildEvent();
    eventReady = true;
    Serial.printf("ALERT: possible fall, peak %.2f g\n", lastPeakG);
  }
  // Held until it is sent, so an alert raised while offline goes out on reconnect.
  if (eventReady && mqtt.connected() && mqtt.publish(T_EVENT, eventBuf, false, EVENT_QOS)) {
    eventReady = false;
    Serial.printf("[event] sent %s\n", eventBuf);
  }
  if (now - lastReport >= 5000) {
    lastReport = now;
    Serial.printf("batches=%lu gaps=%lu peak=%.2f g state=%s\n",
                  (unsigned long)batches, (unsigned long)gaps, lastPeakG, state);
  }
  delay(1);
}
