#include "ota.h"
#include "app_config.h"
#include "config_store.h"
#include <ArduinoOTA.h>

namespace ota {

static bool gStarted = false;

void begin() {
  if (gStarted) return;

  ArduinoOTA.setHostname(cfg::get().hostname);
  ArduinoOTA.setPassword(cfg::get().authPass);

  ArduinoOTA.onStart([]() {
    Serial.println("\n[ota] inicio de actualización ArduinoOTA");
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("\n[ota] actualización completada");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    static unsigned int last = 0;
    unsigned int pct = total ? (progress * 100 / total) : 0;
    if (pct != last && pct % 10 == 0) {
      Serial.printf("[ota] %u%%\n", pct);
      last = pct;
    }
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("[ota] error %u\n", (unsigned)error);
  });

  ArduinoOTA.begin();
  gStarted = true;
  Serial.printf("[ota] ArduinoOTA listo (host %s, puerto 3232)\n", cfg::get().hostname);
}

void loop() {
  if (gStarted) ArduinoOTA.handle();
}

bool started() { return gStarted; }

}  // namespace ota
