// Copy config.example.h to config.h (same folder) and fill in your values.
// config.h is listed in .gitignore: never commit real passwords.
#pragma once

// Wi-Fi network created by the broker board (access point)
#define WIFI_SSID          "fall-broker"
#define WIFI_PASSWORD      "change-me"   // at least 8 characters

#define MQTT_PORT          1883

// One account for the ESP32 nodes, another for the dashboard
#define NODE_USER          "esp32_node"
#define NODE_PASSWORD      "change-me"
#define DASH_USER          "dashboard"
#define DASH_PASSWORD      "change-me"
