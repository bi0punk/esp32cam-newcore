#include "camera_service.h"
#include "app_config.h"
#include "config_store.h"
#include "led.h"
#include "frame_hub.h"
#include <cstring>

namespace camera {

static bool     gReady = false;
static char     gError[64] = "no inicializada";
static int      gFailures = 0;
static uint32_t gFrames = 0;
static uint32_t gLastCheck = 0;

static camera_config_t buildConfig() {
  cfg::Data& c = cfg::get();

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
  config.frame_size   = (framesize_t)c.framesize;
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

static void applySensorSettings() {
  sensor_t* s = esp_camera_sensor_get();
  if (!s) return;
  cfg::Data& c = cfg::get();

  s->set_framesize(s, (framesize_t)c.framesize);
  s->set_quality(s, c.quality);
  s->set_brightness(s, c.brightness);
  s->set_contrast(s, c.contrast);
  s->set_saturation(s, c.saturation);
  s->set_hmirror(s, c.hmirror ? 1 : 0);
  s->set_vflip(s, c.vflip ? 1 : 0);
}

bool begin() {
  gReady = false;

  camera_config_t config = buildConfig();
  esp_err_t err = esp_camera_init(&config);
  if (err == ESP_OK) {
    if (!testCapture()) {
      snprintf(gError, sizeof(gError), "captura falló en PSRAM (0x%x)", err);
      Serial.printf("[cam] %s, reintentando en DRAM\n", gError);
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
      Serial.printf("[cam] init falló: %s\n", gError);
      return false;
    }
    if (!testCapture()) {
      snprintf(gError, sizeof(gError), "sin captura tras reinit");
      Serial.printf("[cam] %s\n", gError);
      return false;
    }
  }

  applySensorSettings();

  sensor_t* s = esp_camera_sensor_get();
  if (s) {
    Serial.printf("[cam] OK PID=0x%02x PSRAM=%u KB fb=%d\n",
                  s->id.PID, ESP.getPsramSize() / 1024, config.fb_count);
  }

  gReady = true;
  gFailures = 0;
  gError[0] = '\0';
  gLastCheck = millis();
  return true;
}

bool ready() { return gReady; }
sensor_t* sensor() { return gReady ? esp_camera_sensor_get() : nullptr; }
int failures() { return gFailures; }
uint32_t totalFrames() { return gFrames; }
const char* lastError() { return gError; }

camera_fb_t* acquire() {
  if (!gReady) return nullptr;
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    gFailures++;
  } else {
    gFailures = 0;
    gFrames++;
  }
  return fb;
}

void release(camera_fb_t* fb) {
  if (fb) esp_camera_fb_return(fb);
}

bool testCapture() {
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    gFailures++;
    return false;
  }
  esp_camera_fb_return(fb);
  gFrames++;
  return true;
}

void applyConfig() {
  if (!gReady) return;
  sensor_t* s = esp_camera_sensor_get();
  if (!s) return;
  applySensorSettings();
  (void)s;
}

bool applyLiveVar(const char* var, int value) {
  sensor_t* s = sensor();
  if (!s || !var) return false;

  if (!strcmp(var, "special_effect")) return s->set_special_effect(s, value) == 0;
  if (!strcmp(var, "wb_mode"))        return s->set_wb_mode(s, value) == 0;
  if (!strcmp(var, "awb"))            return s->set_whitebal(s, value) == 0;
  if (!strcmp(var, "awb_gain"))       return s->set_awb_gain(s, value) == 0;
  if (!strcmp(var, "aec"))            return s->set_exposure_ctrl(s, value) == 0;
  if (!strcmp(var, "aec2"))           return s->set_aec2(s, value) == 0;
  if (!strcmp(var, "ae_level"))       return s->set_ae_level(s, value) == 0;
  if (!strcmp(var, "aec_value"))      return s->set_aec_value(s, value) == 0;
  if (!strcmp(var, "agc"))            return s->set_gain_ctrl(s, value) == 0;
  if (!strcmp(var, "agc_gain"))       return s->set_agc_gain(s, value) == 0;
  if (!strcmp(var, "gainceiling"))    return s->set_gainceiling(s, (gainceiling_t)value) == 0;
  if (!strcmp(var, "bpc"))            return s->set_bpc(s, value) == 0;
  if (!strcmp(var, "wpc"))            return s->set_wpc(s, value) == 0;
  if (!strcmp(var, "raw_gma"))        return s->set_raw_gma(s, value) == 0;
  if (!strcmp(var, "lenc"))           return s->set_lenc(s, value) == 0;
  if (!strcmp(var, "dcw"))            return s->set_dcw(s, value) == 0;
  if (!strcmp(var, "colorbar"))       return s->set_colorbar(s, value) == 0;
  return false;
}

void loop() {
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
        Serial.println("[cam] sin frames del productor, reinicializando");
        gReady = false;
        esp_camera_deinit();
        delay(100);
        begin();
      }
    }
    return;
  }

  if (millis() - gLastCheck < 30000) return;
  gLastCheck = millis();

  if (testCapture()) return;

  Serial.printf("[cam] health-check falló (%d)\n", gFailures);
  if (gFailures >= 3) {
    Serial.println("[cam] reinicializando cámara");
    gReady = false;
    esp_camera_deinit();
    delay(100);
    begin();
  }
}

}  // namespace camera
