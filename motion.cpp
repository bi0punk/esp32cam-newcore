#include "motion.h"
#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"
#include "frame_hub.h"
#include "mqtt.h"
#include "log.h"

#include <img_converters.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstring>

namespace motion {

static constexpr int MAX_W8 = 200;   // 1600 / 8
static constexpr int MAX_H8 = 150;   // 1200 / 8
static constexpr size_t BUF_PX = MAX_W8 * MAX_H8;

static uint16_t* gCur  = nullptr;
static uint16_t* gPrev = nullptr;
static int       gW = 0, gH = 0;
static bool      gReady = false;

static volatile bool     gActive = false;
static volatile uint32_t gEvents = 0;
static volatile uint32_t gLastEvent = 0;
static volatile uint8_t  gRatio = 0;
static int               gAbove = 0;
static int               gSkip = 10;
static bool              gWasEnabled = false;
static TaskHandle_t      gTask = nullptr;

static constexpr int HIST = 10;
static Event gHist[HIST];
static int   gHistCount = 0;
static int   gHistHead = 0;
static portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

// dimensiones JPEG → buffer de comparación a 1/8
static void logThrottled(const char* msg, unsigned a, unsigned b, unsigned c) {
  static uint32_t last = 0;
  if (millis() - last < 10000) return;
  last = millis();
  LOGF(msg, a, b, c);
}

static bool jpegDims(const uint8_t* d, size_t len, uint16_t& w, uint16_t& h) {
  size_t i = 2;
  while (i + 9 < len) {
    if (d[i] != 0xFF) { i++; continue; }
    uint8_t m = d[i + 1];
    if (m == 0xD8 || m == 0xD9 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
    if (m >= 0xC0 && m <= 0xC3) {
      h = ((uint16_t)d[i + 5] << 8) | d[i + 6];
      w = ((uint16_t)d[i + 7] << 8) | d[i + 8];
      return w > 0 && h > 0;
    }
    uint16_t seg = ((uint16_t)d[i + 2] << 8) | d[i + 3];
    if (seg < 2) return false;
    i += 2 + seg;
  }
  return false;
}

static inline int luma(uint16_t p) {
  int r = (p >> 11) & 0x1F;
  int g = (p >> 5)  & 0x3F;
  int b =  p        & 0x1F;
  return ((r << 3) * 299 + (g << 2) * 587 + (b << 3) * 114) / 1000;
}

static void addHistory(uint32_t ms, uint8_t ratio) {
  portENTER_CRITICAL(&gMux);
  gHist[gHistHead] = { ms, ratio };
  gHistHead = (gHistHead + 1) % HIST;
  if (gHistCount < HIST) gHistCount++;
  portEXIT_CRITICAL(&gMux);
}

static void fireEvent(uint8_t ratio) {
  uint32_t now = millis();
  portENTER_CRITICAL(&gMux);
  gEvents++;
  gLastEvent = now;
  gRatio = ratio;
  gHist[gHistHead] = { now, ratio };
  gHistHead = (gHistHead + 1) % HIST;
  if (gHistCount < HIST) gHistCount++;
  portEXIT_CRITICAL(&gMux);
  LOGF("[motion] evento: %u%% de cambio", ratio);
  mqtt::requestEvent(ratio);
  mqtt::requestSnapshot();
}

static void compare() {
  cfg::Data& c = cfg::get();

  if (gW == 0 || gH == 0) return;

  int x0 = (int)c.motionRoiX * gW / 100;
  int y0 = (int)c.motionRoiY * gH / 100;
  int x1 = (int)(c.motionRoiX + c.motionRoiW) * gW / 100;
  int y1 = (int)(c.motionRoiY + c.motionRoiH) * gH / 100;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > gW) x1 = gW;
  if (y1 > gH) y1 = gH;
  if (x1 <= x0 || y1 <= y0) return;

  uint32_t total = 0, changed = 0;
  for (int y = y0; y < y1; y++) {
    const uint16_t* a = gPrev + y * gW;
    const uint16_t* b = gCur  + y * gW;
    for (int x = x0; x < x1; x++) {
      int d = luma(b[x]) - luma(a[x]);
      if (d < 0) d = -d;
      if (d > 20) changed++;
      total++;
    }
  }
  if (!total) return;

  uint8_t ratio = (uint8_t)((changed * 100UL) / total);

  int need = (100 - (int)c.motionSensitivity) / 4;
  if (need < 1) need = 1;

  gRatio = ratio;
  if (gSkip > 0) {
    gSkip--;
    gActive = false;
    gAbove = 0;
    return;
  }

  gActive = ratio >= need;

  if (gActive) {
    gAbove++;
  } else {
    gAbove = 0;
  }

  uint32_t cooldownMs = (uint32_t)c.motionCooldown * 1000UL;
  if (gAbove >= 2 && (!gLastEvent || millis() - gLastEvent >= cooldownMs)) {
    fireEvent(ratio);
    gAbove = 0;
  }
}

// Devuelve true si decodificó correctamente
static bool decode(const uint8_t* jpg, size_t len) {
  uint16_t w = 0, h = 0;
  if (!jpegDims(jpg, len, w, h)) {
    logThrottled("[motion] dims fallo len=%u", (unsigned)len, 0, 0);
    return false;
  }

  int w8 = w / 8, h8 = h / 8;
  if (w8 < 1 || h8 < 1 || w8 > MAX_W8 || h8 > MAX_H8) {
    logThrottled("[motion] dims fuera de rango %ux%u", w, h, 0);
    return false;
  }

  if (!jpg2rgb565(jpg, len, (uint8_t*)gCur, JPG_SCALE_8X)) {
    static uint32_t last = 0;
    if (millis() - last > 10000) {
      last = millis();
      LOGF("[motion] jpg2rgb565 fallo (%ux%u, %u bytes)", w, h, (unsigned)len);
    }
    return false;
  }

  if (w8 != gW || h8 != gH) {
    // resolución cambiada: reinicia referencia y warm-up
    gW = w8;
    gH = h8;
    memcpy(gPrev, gCur, (size_t)gW * gH * 2);
    gSkip = 10;
    return false;
  }
  return true;
}

static void task(void*) {
  for (;;) {
    cfg::Data& c = cfg::get();

    if (!gReady || !c.motionEnabled) {
      gActive = false;
      gAbove = 0;
      gWasEnabled = false;
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    if (!gWasEnabled) {
      gWasEnabled = true;
      gSkip = 10;   // evita falsos positivos por ajuste de exposición al activar
    }

    const uint8_t* jpg = nullptr;
    size_t len = 0;
    bool fromHub = false;
    camera_fb_t* fb = nullptr;

    bool fromHubFrame = hub::activeClients() > 0 && hub::takeLatest(30, 1500);
    if (fromHubFrame) {
      jpg = hub::data(hub::SNAPSHOT_ID);
      len = hub::size(hub::SNAPSHOT_ID);
      fromHub = true;
    } else {
      fb = camera::acquire();
      if (fb) {
        jpg = fb->buf;
        len = fb->len;
      }
    }

    bool ok = (jpg && len) ? decode(jpg, len) : false;

    if (fromHub) hub::release(hub::SNAPSHOT_ID);
    if (fb) camera::release(fb);

    if (ok) {
      uint16_t* tmp = gPrev;
      gPrev = gCur;
      gCur = tmp;
      compare();
    }

    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

void begin() {
  gCur  = (uint16_t*)heap_caps_malloc(BUF_PX * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  gPrev = (uint16_t*)heap_caps_malloc(BUF_PX * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!gCur || !gPrev) {
    if (gCur)  { heap_caps_free(gCur);  gCur = nullptr; }
    if (gPrev) { heap_caps_free(gPrev); gPrev = nullptr; }
    LOGF("[motion] sin memoria PSRAM; detección deshabilitada");
    return;
  }
  memset(gCur, 0, BUF_PX * 2);
  memset(gPrev, 0, BUF_PX * 2);

  if (xTaskCreatePinnedToCore(task, "motion", 6144, nullptr, 3, &gTask, 1) != pdPASS) {
    heap_caps_free(gCur);  gCur = nullptr;
    heap_caps_free(gPrev); gPrev = nullptr;
    gTask = nullptr;
    LOGL("[motion] no se pudo crear la tarea; detección deshabilitada");
    return;
  }

  gReady = true;
  LOGF("[motion] detector iniciado");
}

void loop() {}

State state() {
  cfg::Data c;
  cfg::snapshot(c);
  State s;
  s.enabled     = c.motionEnabled;
  portENTER_CRITICAL(&gMux);
  s.active      = gActive;
  s.events      = gEvents;
  s.lastEventMs = gLastEvent;
  s.ratio       = gRatio;
  portEXIT_CRITICAL(&gMux);
  return s;
}

void triggerTest() {
  fireEvent(100);
}

int eventCount() {
  int c;
  portENTER_CRITICAL(&gMux);
  c = gHistCount;
  portEXIT_CRITICAL(&gMux);
  return c;
}

bool eventAt(int i, Event& out) {
  bool ok = false;
  portENTER_CRITICAL(&gMux);
  if (i >= 0 && i < gHistCount) {
    int idx = (gHistHead - 1 - i + HIST * 2) % HIST;
    out = gHist[idx];
    ok = true;
  }
  portEXIT_CRITICAL(&gMux);
  return ok;
}

uint16_t stackHighWater() {
  return gTask ? (uint16_t)uxTaskGetStackHighWaterMark(gTask) : 0;
}

}  // namespace motion
