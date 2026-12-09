// Copy this file to config.h (same folder) and fill in your values.
// config.h is listed in .gitignore: never commit real passwords.
#pragma once

#define DEVICE_ID          "node01"
#define FIRMWARE_VERSION   "1.0.0"

// Wi-Fi: the lab router, or the broker's own network in AP mode
#define WIFI_SSID          "fall-broker"
#define WIFI_PASSWORD      "change-me"

// MQTT broker = the broker ESP32 (its reserved IP; 192.168.4.1 in AP mode)
#define MQTT_HOST          "192.168.4.1"
#define MQTT_PORT          1883
#define MQTT_USER          "esp32_node"
#define MQTT_PASSWORD      "change-me"

// NTP gives UTC sample timestamps (latency measurement). Needs internet via the
// router; in broker AP mode time stays unsynced and epoch_ms is null.
#define NTP_SERVER         "pool.ntp.org"

// I2C (single shared bus: MPU6050 + OLED)
// ESP32-S3 (WROOM-1 / DevKitC-1): SDA = GPIO 8, SCL = GPIO 9 (the S3 has no GPIO 22).
// Classic ESP32 boards: 21 / 22.
#define I2C_SDA            8
#define I2C_SCL            9
#define MPU_ADDR           0x68   // 0x69 if AD0 is pulled high
#define OLED_ADDR          0x3C   // some modules use 0x3D

// Rates
#define SAMPLE_PERIOD_MS   10     // 100 Hz IMU sampling
#define BATCH_SAMPLES      10     // 10 samples per raw message -> 10 messages/s
#define BACKLOG_BATCHES    50     // 5 s of raw data kept while the broker is unreachable
#define TELEMETRY_MS       500    // 2 Hz telemetry summary
#define OLED_REFRESH_MS    250
