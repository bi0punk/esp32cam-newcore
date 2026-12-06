#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"
#include "led.h"
#include "net_wifi.h"
#include "http_server.h"
#include "frame_hub.h"
#include "console.h"
#include "ota.h"

#include <esp_system.h>

static uint32_t lastHttpTry = 0;

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.printf("\n=== %s %s (%s) ===\n", FW_NAME, FW_VERSION, FW_BOARD);
  Serial.printf("Reset reason: %d\n", (int)esp_reset_reason());
  Serial.printf("Flash: %u KB  PSRAM: %u KB  Heap: %u KB\n",
                ESP.getFlashChipSize() / 1024, ESP.getPsramSize() / 1024,
                ESP.getFreeHeap() / 1024);

  cfg::begin();
  Serial.printf("Config: ssid='%s' host='%s' fs=%u q=%u\n",
                cfg::get().ssid, cfg::get().hostname,
                cfg::get().framesize, cfg::get().quality);

  bool camOk = camera::begin();
  Serial.printf("[cam] %s\n", camOk ? "inicializada" : camera::lastError());

  hub::begin();

  led::begin();   // después de la cámara: comparte periférico LEDC
  console::begin();
  net::begin();
}

void loop() {
  net::loop();

  if (net::connected() && !httpd::started()) {
    if (millis() - lastHttpTry > 2000) {
      lastHttpTry = millis();
      if (httpd::begin()) {
        Serial.printf("[http] listo en http://%s/\n", net::ip().toString().c_str());
      } else {
        Serial.printf("[http] error: %s\n", httpd::lastError());
      }
    }
  }

  if (cfg::get().otaArduino && net::connected()) {
    if (!ota::started()) ota::begin();
    ota::loop();
  }

  camera::loop();
  led::loop();
  cfg::loop();
  console::loop();
  delay(10);
}
