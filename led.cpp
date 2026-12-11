#include "led.h"
#include "app_config.h"
#include "config_store.h"
#include <atomic>
#include "log.h"

namespace led {

static std::atomic<int>  gClients{0};
static std::atomic<bool> gManual{false};
static bool              gReady = false;
static int               gDuty  = 0;
static uint32_t          gManualSince = 0;

static constexpr uint32_t MANUAL_SAFETY_MS = 5UL * 60UL * 1000UL;

void begin() {
  if (!ledcAttach(LED_GPIO_NUM, 5000, 8)) {
    LOGL("[led] no se pudo configurar PWM; LED deshabilitado");
    gReady = false;
    return;
  }
  gClients = 0;
  gManual  = cfg::get().ledEnabled;
  gManualSince = millis();
  gReady = true;
  apply();
}

void apply() {
  if (!gReady) return;
  cfg::Data& c = cfg::get();
  // Solo control manual: el stream nunca enciende el LED.
  int duty = gManual.load() ? c.ledIntensity : 0;
  if (!ledcWrite(LED_GPIO_NUM, duty)) {
    LOGF("[led] escritura PWM falló para duty=%d", duty);
    gDuty = 0;
    return;
  }
  gDuty = duty;
}

void setIntensity(uint8_t v) {
  cfg::get().ledIntensity = v;
  apply();
}

void setEnabled(bool on) {
  gManual = on;
  gManualSince = millis();
  cfg::get().ledEnabled = on;
  apply();
}

void streamStarted() {
  gClients++;
  apply();
}

void streamEnded() {
  int n = gClients.load();
  if (n > 0) gClients = n - 1;
  apply();
}

int  streamClients() { return gClients.load(); }
bool isOn()          { return gDuty > 0; }
int  duty()          { return gDuty; }

void loop() {
  if (gManual.load() && cfg::get().ledIntensity > 0) {
    if (millis() - gManualSince > MANUAL_SAFETY_MS) {
      LOGL("[led] apagado automático tras 5 min");
      setEnabled(false);
      cfg::get().ledEnabled = false;
      cfg::save();
    }
  }
}

}  // namespace led
