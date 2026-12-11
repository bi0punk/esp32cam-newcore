#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"
#include "led.h"
#include "net_wifi.h"
#include "http_server.h"
#include "frame_hub.h"
#include "console.h"
#include "ota.h"
#include "mqtt.h"
#include "motion.h"

#include <esp_system.h>
#include <esp_task_wdt.h>
#include "log.h"

static uint32_t lastHttpTry = 0;
static IPAddress lastIp;

void setup() {
  Serial.begin(115200);
  logbuf::begin();
  delay(300);
  LOGF("=== %s %s (%s) ===", FW_NAME, FW_VERSION, FW_BOARD);
  LOGF("Reset reason: %d", (int)esp_reset_reason());
  LOGF("Flash: %u KB  PSRAM: %u KB  Heap: %u KB",
       ESP.getFlashChipSize() / 1024, ESP.getPsramSize() / 1024,
       ESP.getFreeHeap() / 1024);

  cfg::begin();
  LOGF("Arranque #%u", cfg::boots());
  LOGF("Config: ssid='%s' host='%s' fs=%u q=%u",
       cfg::get().ssid, cfg::get().hostname,
       cfg::get().framesize, cfg::get().quality);

  bool camOk = camera::begin();
  LOGF("[cam] %s\n", camOk ? "inicializada" : camera::status().error);

  if (!hub::begin()) {
    LOGL("[hub] no disponible: streams deshabilitados");
  }

  led::begin();   // después de la cámara: comparte periférico LEDC
  console::begin();

  // Task watchdog: 30 s. La tarea de loop y el productor se suscriben.
  esp_task_wdt_config_t twdt = {};
  twdt.timeout_ms     = 30000;
  twdt.idle_core_mask = 0;
  twdt.trigger_panic  = true;
  if (esp_task_wdt_reconfigure(&twdt) != ESP_OK) {
    esp_task_wdt_init(&twdt);
  }
  esp_task_wdt_add(nullptr);

  net::begin();
  mqtt::begin();
  motion::begin();
}

void loop() {
  net::loop();

  // El portal usa el puerto 80: el API debe haberse cerrado antes.
  if (net::state() == net::State::Portal && httpd::started()) {
    httpd::stop();
  }

  if (net::connected()) {
    IPAddress ip = net::ip();
    if (httpd::started() && ip != lastIp) {
      LOGL("[http] IP cambió, reiniciando servidores");
      httpd::stop();
    }
    if (!httpd::started() && millis() - lastHttpTry > 2000) {
      lastHttpTry = millis();
      if (httpd::begin()) {
        LOGF("[http] listo en http://%s/\n", net::ip().toString().c_str());
      } else {
        LOGF("[http] error: %s\n", httpd::lastError());
      }
    }
    lastIp = ip;
  }

  if (cfg::get().otaArduino && net::connected()) {
    if (!ota::started()) ota::begin();
    ota::loop();
  }

  mqtt::loop();
  camera::loop();
  led::loop();
  cfg::loop();
  console::loop();
  esp_task_wdt_reset();
  delay(10);
}
