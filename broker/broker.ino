#if __has_include("config.h")
#include "config.h"
#else
#error "Copy config.example.h to config.h and fill in the Wi-Fi and MQTT passwords."
#endif

#include <WiFi.h>
#include <sMQTTBroker.h>

class FallBroker : public sMQTTBroker {
public:
  bool onEvent(sMQTTEvent* event) override {
    if (event->Type() == NewClient_sMQTTEventType) {
      auto* e = static_cast<sMQTTNewClientEvent*>(event);
      bool sensorOk = e->Login() == NODE_USER && e->Password() == NODE_PASSWORD;
      bool screenOk = e->Login() == DASH_USER && e->Password() == DASH_PASSWORD;
      if (sensorOk || screenOk) {
        Serial.println("conexao aceita");
        return true;
      }
      Serial.println("conexao recusada");
      return false;
    }
    return true;
  }
};

FallBroker broker;

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("IP do broker: ");
  Serial.println(WiFi.softAPIP());
  broker.init(MQTT_PORT, false);
  Serial.printf("broker ligado na porta %d\n", MQTT_PORT);
}

void loop() {
  broker.update();
}