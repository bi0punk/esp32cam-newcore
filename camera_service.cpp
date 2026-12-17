#include "camera_service.h"
#include "app_config.h"
#include "config_store.h"
#include "led.h"
#include "frame_hub.h"
#include <cstring>
#include "log.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace camera {

static constexpr uint32_t RETRY_MIN_MS = 2000;
static constexpr uint32_t RETRY_MAX_MS = 60000;

static volatile bool    gReady = false;
static volatile State   gState = State::Initializing;
static char             gError[64] = "no inicializada";
static volatile int     gFailures = 0;
static volatile uint32_t gFrames = 0;
static uint32_t         gLastCheck = 0;
static uint32_t         gGeneration = 0;
static uint32_t         gNextRetry = 0;
static uint32_t         gRetryDelay = RETRY_MIN_MS;

static int              gPid = -1;
static int              gFbCount = 0;
static bool             gPsram = false;
static volatile int     gEffectiveFramesize = 10;
static volatile int     gEffectiveQuality = 14;
static camera_status_t  gSensor;

// Concurrencia: las capturas en curso se cuentan y la reinicialización
// espera a que no haya ninguna antes de tocar el driver.
static SemaphoreHandle_t gInitMux = nullptr;
static portMUX_TYPE      gCntMux = portMUX_INITIALIZER_UNLOCKED;
static volatile int      gActive = 0;

static inline void incActive() {
  portENTER_CRITICAL(&gCntMux);
  gActive++;
  portEXIT_CRITICAL(&gCntMux);
}
static inline void decActive() {
  portENTER_CRITICAL(&gCntMux);
  if (gActive > 0) gActive--;
  portEXIT_CRITICAL(&gCntMux);
}
static inline int activeCaptures() {
  portENTER_CRITICAL(&gCntMux);
  int n = gActive;
  portEXIT_CRITICAL(&gCntMux);
  return n;
}

static void setError(const char* msg) {
  strncpy(gError, msg ? msg : "", sizeof(gError) - 1);
  gError[sizeof(gError) - 1] = '\0';
}

static void scheduleRetry(State state) {
  gState = state;
  gReady = false;
  gNextRetry = millis() + gRetryDelay;
  if (gRetryDelay < RETRY_MAX_MS) {
    gRetryDelay *= 2;
    if (gRetryDelay > RETRY_MAX_MS) gRetryDelay = RETRY_MAX_MS;
  }
}

static camera_config_t buildConfig(int fsOverride = -1) {
  cfg::Data c;
  cfg::snapshot(c);
  int framesize = (fsOverride >= 0) ? fsOverride : (int)c.framesize;

  camera_config_t config;
  memset(&config, 0, sizeof(config));

  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size   = (framesize_t)framesize;
  config.jpeg_quality = c.quality;
  config.fb_count     = 1;
  config.fb_location  = CAMERA_FB_IN_DRAM;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;

  if (psramFound()) {
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.fb_count    = 2;
    config.grab_mode   = CAMERA_GRAB_LATEST;
  }
  return config;
}

static bool applySensorSettings(int fsOverride = -1) {
  sensor_t* s = esp_camera_sensor_get();
  if (!s) return false;
  cfg::Data c;
  cfg::snapshot(c);
  int framesize = (fsOverride >= 0) ? fsOverride : (int)c.framesize;

  bool ok = true;
  if (s->set_framesize(s, (framesize_t)framesize) != 0) ok = false;
  if (s->set_quality(s, c.quality) != 0) ok = false;
  if (s->set_brightness(s, c.brightness) != 0) ok = false;
  if (s->set_contrast(s, c.contrast) != 0) ok = false;
  if (s->set_saturation(s, c.saturation) != 0) ok = false;
  if (s->set_hmirror(s, c.hmirror ? 1 : 0) != 0) ok = false;
  if (s->set_vflip(s, c.vflip ? 1 : 0) != 0) ok = false;

  if (ok) {
    gEffectiveFramesize = framesize;
    gEffectiveQuality   = c.quality;
  }
  return ok;
}

// Captura de prueba sin tocar gReady (se usa durante la inicialización).
static bool probe() {
  incActive();
  camera_fb_t* fb = esp_camera_fb_get();
  bool ok = fb != nullptr;
  if (fb) {
    esp_camera_fb_return(fb);
    gFrames++;
  } else {
    gFailures++;
  }
  decActive();
  return ok;
}

static bool beginInternal(int fsOverride = -1) {
  gReady = false;

  camera_config_t config = buildConfig(fsOverride);
  esp_err_t err = esp_camera_init(&config);
  if (err == ESP_OK) {
    if (!probe()) {
      snprintf(gError, sizeof(gError), "captura falló en PSRAM (0x%x)", err);
      LOGF("[cam] %s, reintentando en DRAM", gError);
      esp_camera_deinit();
      err = ESP_FAIL;
    }
  }

  if (err != ESP_OK) {
    config.fb_location = CAMERA_FB_IN_DRAM;
    config.fb_count    = 1;
    config.grab_mode   = CAMERA_GRAB_WHEN_EMPTY;
    err = esp_camera_init(&config);
    if (err != ESP_OK) {
      snprintf(gError, sizeof(gError), "init 0x%x", err);
      LOGF("[cam] init falló: %s", gError);
      esp_camera_deinit();
      scheduleRetry(State::Degraded);
      return false;
    }
    if (!probe()) {
      setError("sin captura tras reinit");
      LOGF("[cam] %s", gError);
      esp_camera_deinit();
      scheduleRetry(State::Degraded);
      return false;
    }
  }

  bool settingsOk = applySensorSettings(fsOverride);
  if (settingsOk) gError[0] = '\0';
  else setError("ajuste de sensor rechazado");

  sensor_t* s = esp_camera_sensor_get();
  if (s) gSensor = s->status;
  gPid     = s ? (int)s->id.PID : -1;
  gFbCount = config.fb_count;
  gPsram   = psramFound();
  gFailures = 0;
  gLastCheck = millis();
  gGeneration++;
  gRetryDelay = RETRY_MIN_MS;
  gNextRetry = 0;
  gState = State::Ready;
  gReady = true;

  LOGF("[cam] OK PID=0x%02x PSRAM=%u KB fb=%d gen=%lu%s",
       gPid, ESP.getPsramSize() / 1024, config.fb_count,
       (unsigned long)gGeneration, settingsOk ? "" : " (ajustes parciales)");
  return true;
}

bool begin() {
  if (!gInitMux) gInitMux = xSemaphoreCreateMutex();
  if (!gInitMux) {
    setError("sin mutex de inicialización");
    scheduleRetry(State::Degraded);
    return false;
  }
  if (xSemaphoreTake(gInitMux, pdMS_TO_TICKS(5000)) != pdTRUE) {
    setError("timeout del mutex de inicialización");
    return false;
  }

  gState = State::Initializing;
  gReady = false;
  gRetryDelay = RETRY_MIN_MS;
  bool ok = beginInternal();
  xSemaphoreGive(gInitMux);
  return ok;
}

static bool reinit() {
  if (!gInitMux) return false;
  if (xSemaphoreTake(gInitMux, pdMS_TO_TICKS(2000)) != pdTRUE) return false;

  bool wasReady = gReady;
  gState = State::Recovering;
  gReady = false;

  uint32_t t0 = millis();
  while (activeCaptures() > 0 && millis() - t0 < 3000) {
    delay(10);
  }
  if (activeCaptures() > 0) {
    snprintf(gError, sizeof(gError), "reinit abortado: %d capturas activas", activeCaptures());
    LOGF("[cam] %s", gError);
    gState = wasReady ? State::Ready : State::Degraded;
    gReady = wasReady;
    if (!wasReady) scheduleRetry(State::Degraded);
    xSemaphoreGive(gInitMux);
    return false;
  }

  esp_camera_deinit();
  delay(100);
  bool ok = beginInternal();
  xSemaphoreGive(gInitMux);
  return ok;
}

bool ready() { return gReady; }

bool testCapture() {
  if (!gReady) return false;
  return probe();
}

const char* stateName(State s) {
  switch (s) {
    case State::Initializing: return "initializing";
    case State::Ready:        return "ready";
    case State::Recovering:   return "recovering";
    case State::Degraded:     return "degraded";
  }
  return "unknown";
}

Status status() {
  Status s;
  memset(&s, 0, sizeof(s));
  s.state   = gState;
  s.ready   = gReady;
  s.psram   = gPsram;
  s.pid     = gPid;
  s.failures = gFailures;
  s.frames  = gFrames;
  s.generation = gGeneration;
  uint32_t now = millis();
  s.nextRetryInMs = (gNextRetry && (int32_t)(gNextRetry - now) > 0) ? (gNextRetry - now) : 0;
  s.fbCount = gFbCount;
  s.framesize = gEffectiveFramesize;
  s.quality = gEffectiveQuality;
  s.sensor = gSensor;
  strncpy(s.error, gError, sizeof(s.error) - 1);
  return s;
}

camera_fb_t* acquire() {
  incActive();
  if (!gReady) {
    decActive();
    return nullptr;
  }
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    gFailures++;
    decActive();
    if (gFailures >= 3 && gState == State::Ready) {
      setError("capturas fallidas consecutivas");
      gState = State::Degraded;
      gReady = false;
      gNextRetry = millis();
    }
    return nullptr;
  }
  gFailures = 0;
  gFrames++;
  return fb;
}

void release(camera_fb_t* fb) {
  if (fb) esp_camera_fb_return(fb);
  decActive();
}

bool applyConfig() {
  if (!gInitMux) return false;
  if (xSemaphoreTake(gInitMux, pdMS_TO_TICKS(1500)) != pdTRUE) return false;

  if (!gReady) {
    xSemaphoreGive(gInitMux);
    return false;
  }

  int requested = (int)cfg::get().framesize;
  if (requested == gEffectiveFramesize) {
    bool ok = applySensorSettings();
    if (ok) {
      sensor_t* s = esp_camera_sensor_get();
      if (s) gSensor = s->status;
    } else {
      setError("aplicación de ajustes de sensor falló");
      gFailures++;
    }
    xSemaphoreGive(gInitMux);
    return ok;
  }

  int previous = gEffectiveFramesize;
  bool wasReady = gReady;
  gState = State::Recovering;
  gReady = false;

  uint32_t t0 = millis();
  while (activeCaptures() > 0 && millis() - t0 < 3000) {
    delay(10);
  }
  if (activeCaptures() > 0) {
    setError("cambio de resolución abortado: capturas activas");
    gState = wasReady ? State::Ready : State::Degraded;
    gReady = wasReady;
    xSemaphoreGive(gInitMux);
    return false;
  }

  LOGF("[cam] cambiando resolución %d -> %d", previous, requested);
  esp_camera_deinit();
  delay(100);
  bool ok = beginInternal(requested);
  if (!ok || gEffectiveFramesize != requested) {
    LOGF("[cam] resolución %d rechazada; restaurando %d", requested, previous);
    bool recovered = beginInternal(previous);
    if (!recovered) {
      xSemaphoreGive(gInitMux);
      return false;
    }
    setError("resolución solicitada rechazada; perfil anterior restaurado");
    hub::invalidateAll();
    xSemaphoreGive(gInitMux);
    return false;
  }

  hub::invalidateAll();
  xSemaphoreGive(gInitMux);
  return true;
}

enum LiveVarId : uint8_t {
  LV_SPECIAL_EFFECT, LV_WB_MODE, LV_AWB, LV_AWB_GAIN, LV_AEC, LV_AEC2,
  LV_AE_LEVEL, LV_AEC_VALUE, LV_AGC, LV_AGC_GAIN, LV_GAINCEILING,
  LV_BPC, LV_WPC, LV_RAW_GMA, LV_LENC, LV_DCW, LV_COLORBAR,
};

struct LiveVarDef {
  const char* name;
  LiveVarId   id;
};

static constexpr LiveVarDef LIVE_VARS[] = {
  {"special_effect", LV_SPECIAL_EFFECT},
  {"wb_mode",        LV_WB_MODE},
  {"awb",            LV_AWB},
  {"awb_gain",       LV_AWB_GAIN},
  {"aec",            LV_AEC},
  {"aec2",           LV_AEC2},
  {"ae_level",       LV_AE_LEVEL},
  {"aec_value",      LV_AEC_VALUE},
  {"agc",            LV_AGC},
  {"agc_gain",       LV_AGC_GAIN},
  {"gainceiling",    LV_GAINCEILING},
  {"bpc",            LV_BPC},
  {"wpc",            LV_WPC},
  {"raw_gma",        LV_RAW_GMA},
  {"lenc",           LV_LENC},
  {"dcw",            LV_DCW},
  {"colorbar",       LV_COLORBAR},
};

static const LiveVarDef* findLiveVar(const char* var) {
  if (!var) return nullptr;
  for (const LiveVarDef& d : LIVE_VARS) {
    if (!strcmp(d.name, var)) return &d;
  }
  return nullptr;
}

bool isLiveVar(const char* var) { return findLiveVar(var) != nullptr; }

bool applyLiveVar(const char* var, int value) {
  const LiveVarDef* def = findLiveVar(var);
  if (!def || !gReady || !gInitMux) return false;
  if (xSemaphoreTake(gInitMux, pdMS_TO_TICKS(300)) != pdTRUE) return false;

  sensor_t* s = esp_camera_sensor_get();
  bool ok = false;
  if (s) {
    switch (def->id) {
      case LV_SPECIAL_EFFECT: ok = s->set_special_effect(s, value) == 0; break;
      case LV_WB_MODE:        ok = s->set_wb_mode(s, value) == 0; break;
      case LV_AWB:            ok = s->set_whitebal(s, value) == 0; break;
      case LV_AWB_GAIN:       ok = s->set_awb_gain(s, value) == 0; break;
      case LV_AEC:            ok = s->set_exposure_ctrl(s, value) == 0; break;
      case LV_AEC2:           ok = s->set_aec2(s, value) == 0; break;
      case LV_AE_LEVEL:       ok = s->set_ae_level(s, value) == 0; break;
      case LV_AEC_VALUE:      ok = s->set_aec_value(s, value) == 0; break;
      case LV_AGC:            ok = s->set_gain_ctrl(s, value) == 0; break;
      case LV_AGC_GAIN:       ok = s->set_agc_gain(s, value) == 0; break;
      case LV_GAINCEILING:    ok = s->set_gainceiling(s, (gainceiling_t)value) == 0; break;
      case LV_BPC:            ok = s->set_bpc(s, value) == 0; break;
      case LV_WPC:            ok = s->set_wpc(s, value) == 0; break;
      case LV_RAW_GMA:        ok = s->set_raw_gma(s, value) == 0; break;
      case LV_LENC:           ok = s->set_lenc(s, value) == 0; break;
      case LV_DCW:            ok = s->set_dcw(s, value) == 0; break;
      case LV_COLORBAR:       ok = s->set_colorbar(s, value) == 0; break;
    }
    if (ok) gSensor = s->status;
  }

  xSemaphoreGive(gInitMux);
  return ok;
}

void loop() {
  if (gState == State::Degraded) {
    if (gNextRetry && (int32_t)(millis() - gNextRetry) >= 0) {
      LOGL("[cam] reintentando inicialización");
      reinit();
    }
    return;
  }
  if (!gReady) return;

  // Con streams activos, el productor del hub ya está capturando:
  // usamos sus publicaciones como prueba de vida.
  if (hub::activeClients() > 0) {
    static uint32_t seen = 0;
    uint32_t p = hub::published();
    if (p != seen) {
      seen = p;
      gFailures = 0;
      gLastCheck = millis();
      return;
    }
    if (millis() - gLastCheck > 10000) {
      gLastCheck = millis();
      gFailures++;
      if (gFailures >= 3) {
        LOGL("[cam] sin frames del productor, reinicializando");
        gFailures = 0;
        reinit();
      }
    }
    return;
  }

  if (millis() - gLastCheck < 30000) return;
  gLastCheck = millis();

  if (testCapture()) return;

  LOGF("[cam] health-check falló (%d)", gFailures);
  if (gFailures >= 3) {
    LOGL("[cam] reinicializando cámara");
    gFailures = 0;
    reinit();
  }
}

}  // namespace camera
