#include "frame_hub.h"
#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <cstring>
#include "log.h"

namespace hub {

struct Slot {
  bool              used    = false;
  bool              stream  = false;
  SemaphoreHandle_t notify  = nullptr;  // solo streams
  SemaphoreHandle_t lock    = nullptr;
  uint8_t*          buf     = nullptr;
  size_t            cap     = 0;
  size_t            len     = 0;
  uint32_t          seq     = 0;
  uint32_t          dropped = 0;
};

static Slot g[1 + MAX_CLIENTS];
static portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

static volatile uint32_t gPublished   = 0;
static volatile uint32_t gLastPublish = 0;
static volatile uint16_t gFps         = 0;

static inline uint32_t nowMs() { return millis(); }

static Slot& slot(int id) { return g[id]; }

static bool allocBuf(Slot& s, size_t len) {
  if (len <= s.cap) return true;

  size_t ncap = len + (len / 4) + 1024;
  // Preferimos PSRAM; si no hay, DRAM.
  uint8_t* nb = (uint8_t*)heap_caps_realloc(s.buf, ncap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!nb) nb = (uint8_t*)heap_caps_realloc(s.buf, ncap, MALLOC_CAP_8BIT);
  if (!nb) return false;

  s.buf = nb;
  s.cap = ncap;
  return true;
}

static void publish(const uint8_t* data, size_t len) {
  uint32_t t = nowMs();

  static uint32_t winStart = 0, winCount = 0;
  winCount++;
  if (!winStart) winStart = t;
  if (t - winStart >= 1000) {
    gFps = (uint16_t)(winCount * 1000 / (t - winStart));
    winStart = t;
    winCount = 0;
  }

  for (int i = 0; i <= MAX_CLIENTS; i++) {
    Slot& s = g[i];
    if (!s.used) continue;

    // Nunca bloqueamos al productor: si el cliente está enviando, se descarta.
    if (xSemaphoreTake(s.lock, 0) != pdTRUE) {
      s.dropped++;
      continue;
    }

    bool ok = allocBuf(s, len);
    if (ok) {
      memcpy(s.buf, data, len);
      s.len = len;
      s.seq++;
    }
    xSemaphoreGive(s.lock);

    if (!ok) { s.dropped++; continue; }

    if (s.stream && s.notify) {
      // Si el frame anterior seguía sin consumirse, este lo sustituye: drop.
      if (xSemaphoreTake(s.notify, 0) == pdTRUE) s.dropped++;
      xSemaphoreGive(s.notify);
    }
  }

  gPublished++;
  gLastPublish = t;
}

static void producerTask(void*) {
  uint32_t last = 0;
  esp_task_wdt_add(nullptr);

  for (;;) {
    esp_task_wdt_reset();
    if (activeClients() == 0) {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    uint8_t fps = cfg::get().fps ? cfg::get().fps : 20;
    if (fps > 25) fps = 25;

    camera_fb_t* fb = camera::acquire();
    if (!fb) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }

    if (fb->format == PIXFORMAT_JPEG && fb->len > 0) {
      publish(fb->buf, fb->len);
    }
    camera::release(fb);

    uint32_t period = 1000 / fps;
    uint32_t t = nowMs();
    if (last && (t - last) < period) {
      vTaskDelay(pdMS_TO_TICKS(period - (t - last)));
    }
    last = nowMs();
  }
}

void begin() {
  portENTER_CRITICAL(&gMux);
  for (int i = 0; i <= MAX_CLIENTS; i++) {
    if (!g[i].lock) g[i].lock = xSemaphoreCreateMutex();
  }
  g[SNAPSHOT_ID].used = true;
  g[SNAPSHOT_ID].stream = false;
  portEXIT_CRITICAL(&gMux);

  xTaskCreatePinnedToCore(producerTask, "framehub", 6000, nullptr, 4, nullptr, 1);
  LOGF("[hub] productor iniciado a %u fps\n", cfg::get().fps);
}

int subscribe() {
  int id = -1;
  portENTER_CRITICAL(&gMux);
  for (int i = 1; i <= MAX_CLIENTS; i++) {
    if (!g[i].used) {
      g[i].used   = true;
      g[i].stream = true;
      g[i].seq    = 0;
      g[i].len    = 0;
      g[i].dropped = 0;
      id = i;
      break;
    }
  }
  portEXIT_CRITICAL(&gMux);

  if (id < 0) return -1;

  Slot& s = g[id];
  if (!s.lock)   s.lock   = xSemaphoreCreateMutex();
  if (!s.notify) s.notify = xSemaphoreCreateBinary();
  if (!s.lock || !s.notify) {
    s.used = false;
    return -1;
  }
  xSemaphoreTake(s.notify, 0);  // limpia estado previo

  LOGF("[hub] cliente %d suscrito (%d activos)\n", id, activeClients());
  return id;
}

void unsubscribe(int id) {
  if (id < 1 || id > MAX_CLIENTS) return;

  Slot& s = g[id];
  if (!s.used) return;

  if (s.lock) xSemaphoreTake(s.lock, portMAX_DELAY);
  s.used = false;
  if (s.buf) { free(s.buf); s.buf = nullptr; }
  s.cap = 0;
  s.len = 0;
  if (s.lock) xSemaphoreGive(s.lock);

  if (s.lock)   { vSemaphoreDelete(s.lock);   s.lock = nullptr; }
  if (s.notify) { vSemaphoreDelete(s.notify); s.notify = nullptr; }

  LOGF("[hub] cliente %d desconectado (%d activos)\n", id, activeClients());
}

bool take(int id, uint32_t timeoutMs) {
  if (id < 1 || id > MAX_CLIENTS) return false;
  Slot& s = g[id];
  if (!s.used || !s.notify) return false;

  if (xSemaphoreTake(s.notify, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  xSemaphoreTake(s.lock, portMAX_DELAY);
  return true;
}

void release(int id) {
  if (id < 0 || id > MAX_CLIENTS) return;
  if (g[id].lock) xSemaphoreGive(g[id].lock);
}

bool takeLatest(uint32_t timeoutMs) {
  Slot& s = g[SNAPSHOT_ID];
  if (!s.lock) return false;
  if (xSemaphoreTake(s.lock, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  if (s.seq == 0 || s.len == 0) {
    xSemaphoreGive(s.lock);
    return false;
  }
  return true;
}

void invalidateSnapshot() {
  Slot& s = g[SNAPSHOT_ID];
  if (!s.lock) return;
  if (xSemaphoreTake(s.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
    s.seq = 0;
    s.len = 0;
    xSemaphoreGive(s.lock);
  }
}

const uint8_t* data(int id) {
  if (id < 0 || id > MAX_CLIENTS) return nullptr;
  return g[id].buf;
}

size_t size(int id) {
  if (id < 0 || id > MAX_CLIENTS) return 0;
  return g[id].len;
}

uint32_t seq(int id) {
  if (id < 0 || id > MAX_CLIENTS) return 0;
  return g[id].seq;
}

uint32_t published() { return gPublished; }
uint32_t lastPublishMs() { return gLastPublish; }

int activeClients() {
  int n = 0;
  for (int i = 1; i <= MAX_CLIENTS; i++) if (g[i].used) n++;
  return n;
}

Stats stats() {
  Stats st;
  st.published = gPublished;
  st.fps       = gFps;
  st.clients   = (uint16_t)activeClients();
  uint32_t drops = 0;
  for (int i = 0; i <= MAX_CLIENTS; i++) drops += g[i].dropped;
  st.drops = drops;
  return st;
}

}  // namespace hub
