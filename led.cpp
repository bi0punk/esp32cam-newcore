#include "led.h"
#include "app_config.h"
#include "config_store.h"
#include "frame_hub.h"
#include <atomic>
#include "log.h"

namespace led {

static std::atomic<bool>     gManual{false};
static std::atomic<int>      gIntensity{0};
static std::atomic<int>      gDuty{0};
static std::atomic<uint32_t> gManualSince{0};
static bool                  gReady = false;

static constexpr uint32_t MANUAL_SAFETY_MS = 5UL * 60UL * 1000UL;

static void applyDuty() {
  if (!gReady) return;
  int duty = gManual.load() ? gIntensity.load() : 0;
  if (!ledcWrite(LED_GPIO_NUM, duty)) {
    LOGF("[led] escritura PWM falló para duty=%d", duty);
    gDuty = 0;
    return;
  }
  gDuty = duty;
}

void apply() { applyDuty(); }

void begin() {
  if (!ledcAttach(LED_GPIO_NUM, 5000, 8)) {
    LOGL("[led] no se pudo configurar PWM; LED deshabilitado");
    gReady = false;
    return;
  }
  gReady = true;
  // Arranque con el flash apagado; se conserva la intensidad preferida.
  cfg::applyVar("led_enabled", 0);
  sync();
}

void sync() {
  cfg::Data c;
  cfg::snapshot(c);
  bool was = gManual.load();
  gIntensity = c.ledIntensity;
  gManual = c.ledEnabled;
  if (!was && c.ledEnabled) gManualSince = millis();
  applyDuty();
}

void setIntensity(uint8_t v) {
  cfg::applyVar("led_intensity", (int)v);
  sync();
}

void setEnabled(bool on) {
  cfg::applyVar("led_enabled", on ? 1 : 0);
  sync();
}

int  streamClients() { return hub::activeClients(); }
bool isOn()          { return gDuty.load() > 0; }
int  duty()          { return gDuty.load(); }

void loop() {
  if (gManual.load() && gIntensity.load() > 0) {
    if (millis() - gManualSince.load() > MANUAL_SAFETY_MS) {
      LOGL("[led] apagado automático tras 5 min");
      cfg::applyVar("led_enabled", 0);
      sync();
    }
  }
}

}  // namespace led
