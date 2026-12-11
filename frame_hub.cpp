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
  bool              used     = false;
  bool              stream   = false;
  bool              teardown = false;
  SemaphoreHandle_t notify   = nullptr;  // solo streams
  SemaphoreHandle_t lock     = nullptr;
  uint8_t*          buf      = nullptr;
  size_t            cap      = 0;
  size_t            len      = 0;
  uint32_t          seq      = 0;
  uint32_t          dropped  = 0;
  uint32_t          captured = 0;
};

static Slot g[1 + MAX_CLIENTS];
static portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t gProducerTask = nullptr;

static volatile bool     gReady      = false;
static volatile uint32_t gPublished  = 0;
static volatile uint32_t gDelivered  = 0;
static volatile uint32_t gDropsTotal = 0;
static volatile uint32_t gLastPublish = 0;
static volatile uint16_t gFps        = 0;

static inline uint32_t nowMs() { return millis(); }

static bool slotUsed(int id) {
  portENTER_CRITICAL(&gMux);
  bool used = g[id].used;
  portEXIT_CRITICAL(&gMux);
  return used;
}

static void addDrop(int id) {
  portENTER_CRITICAL(&gMux);
  g[id].dropped++;
  gDropsTotal++;
  portEXIT_CRITICAL(&gMux);
}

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
    if (!slotUsed(i)) continue;

    Slot& s = g[i];
    // Nunca bloqueamos al productor: si el cliente está enviando, se descarta.
    if (xSemaphoreTake(s.lock, 0) != pdTRUE) {
      addDrop(i);
      continue;
    }

    // Pudo desuscribirse mientras esperábamos el lock.
    if (!slotUsed(i)) {
      xSemaphoreGive(s.lock);
      continue;
    }

    bool ok = allocBuf(s, len);
    if (ok) {
      memcpy(s.buf, data, len);
      s.len = len;
      s.seq++;
      s.captured = t;
    }
    xSemaphoreGive(s.lock);

    if (!ok) {
      addDrop(i);
      continue;
    }

    if (s.stream && s.notify) {
      // Si el frame anterior seguía sin consumirse, este lo sustituye: drop.
      if (xSemaphoreTake(s.notify, 0) == pdTRUE) addDrop(i);
      xSemaphoreGive(s.notify);
    }
  }

  gPublished++;
  gLastPublish = t;
}

static void producerTask(void*) {
  uint32_t last = 0;
  if (esp_task_wdt_add(nullptr) != ESP_OK) {
    LOGL("[hub] no se pudo suscribir el productor al watchdog");
  }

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

static void destroyResources() {
  for (int i = 0; i <= MAX_CLIENTS; i++) {
    if (g[i].notify) { vSemaphoreDelete(g[i].notify); g[i].notify = nullptr; }
    if (g[i].lock)   { vSemaphoreDelete(g[i].lock);   g[i].lock = nullptr; }
    g[i].used = false;
    g[i].teardown = false;
    g[i].buf = nullptr;
    g[i].cap = 0;
    g[i].len = 0;
    g[i].seq = 0;
    g[i].captured = 0;
  }
  gProducerTask = nullptr;
  gReady = false;
}

bool begin() {
  if (gReady) return true;
  destroyResources();  // limpia restos de un intento fallido anterior

  // Recursos de vida fija: se crean antes de cualquier tarea y nunca se
  // destruyen en unsubscribe(); así ningún contexto usa un semáforo liberado.
  for (int i = 0; i <= MAX_CLIENTS; i++) {
    g[i].lock = xSemaphoreCreateMutex();
    if (!g[i].lock) {
      LOGL("[hub] sin memoria para el lock del slot");
      destroyResources();
      return false;
    }
    if (i > 0) {
      g[i].notify = xSemaphoreCreateBinary();
      if (!g[i].notify) {
        LOGL("[hub] sin memoria para la notificación del slot");
        destroyResources();
        return false;
      }
    }
  }
  g[SNAPSHOT_ID].used = true;
  g[SNAPSHOT_ID].stream = false;

  BaseType_t ok = xTaskCreatePinnedToCore(producerTask, "framehub", 6000,
                                          nullptr, 4, &gProducerTask, 1);
  if (ok != pdPASS) {
    LOGL("[hub] no se pudo crear el productor");
    destroyResources();
    return false;
  }

  gReady = true;
  LOGF("[hub] productor iniciado a %u fps\n", cfg::get().fps);
  return true;
}

bool ready() { return gReady; }

int subscribe() {
  if (!gReady) return -1;

  int id = -1;
  portENTER_CRITICAL(&gMux);
  for (int i = 1; i <= MAX_CLIENTS; i++) {
    if (!g[i].used && !g[i].teardown) {
      g[i].used     = true;
      g[i].stream   = true;
      g[i].seq      = 0;
      g[i].len      = 0;
      g[i].captured = 0;
      id = i;
      break;
    }
  }
  portEXIT_CRITICAL(&gMux);

  if (id < 0) return -1;
  if (!g[id].notify || !g[id].lock) {
    portENTER_CRITICAL(&gMux);
    g[id].used = false;
    portEXIT_CRITICAL(&gMux);
    return -1;
  }

  xSemaphoreTake(g[id].notify, 0);  // limpia estado previo
  LOGF("[hub] cliente %d suscrito (%d activos)\n", id, activeClients());
  return id;
}

void unsubscribe(int id) {
  if (id < 1 || id > MAX_CLIENTS) return;
  if (!gReady) return;

  portENTER_CRITICAL(&gMux);
  if (!g[id].used || g[id].teardown) {
    portEXIT_CRITICAL(&gMux);
    return;
  }
  g[id].used     = false;
  g[id].teardown = true;
  portEXIT_CRITICAL(&gMux);

  // Despierta a un consumidor que espera frame; al volver verá used=false.
  if (g[id].notify) xSemaphoreGive(g[id].notify);
  if (g[id].lock) xSemaphoreTake(g[id].lock, portMAX_DELAY);

  if (g[id].buf) {
    free(g[id].buf);
    g[id].buf = nullptr;
  }
  g[id].cap = 0;
  g[id].len = 0;
  g[id].seq = 0;
  g[id].captured = 0;

  if (g[id].lock) xSemaphoreGive(g[id].lock);

  portENTER_CRITICAL(&gMux);
  g[id].teardown = false;
  portEXIT_CRITICAL(&gMux);

  LOGF("[hub] cliente %d desconectado (%d activos)\n", id, activeClients());
}

bool take(int id, uint32_t timeoutMs) {
  if (id < 1 || id > MAX_CLIENTS) return false;
  Slot& s = g[id];
  if (!s.notify || !s.lock) return false;
  if (!slotUsed(id)) return false;

  if (xSemaphoreTake(s.notify, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  if (xSemaphoreTake(s.lock, portMAX_DELAY) != pdTRUE) return false;

  if (!slotUsed(id) || s.len == 0) {
    xSemaphoreGive(s.lock);
    return false;
  }
  return true;
}

void release(int id) {
  if (id < 0 || id > MAX_CLIENTS) return;
  if (g[id].lock) xSemaphoreGive(g[id].lock);
}

bool takeLatest(uint32_t timeoutMs, uint32_t maxAgeMs) {
  Slot& s = g[SNAPSHOT_ID];
  if (!s.lock) return false;
  if (xSemaphoreTake(s.lock, pdMS_TO_TICKS(timeoutMs)) != pdTRUE) return false;
  bool stale = maxAgeMs && (!s.captured || (millis() - s.captured) > maxAgeMs);
  if (s.seq == 0 || s.len == 0 || stale) {
    xSemaphoreGive(s.lock);
    return false;
  }
  return true;
}

uint32_t ageMs(int id) {
  if (id < 0 || id > MAX_CLIENTS) return 0xFFFFFFFFu;
  uint32_t captured = g[id].captured;
  return captured ? (millis() - captured) : 0xFFFFFFFFu;
}

void invalidateSnapshot() {
  Slot& s = g[SNAPSHOT_ID];
  if (!s.lock) return;
  if (xSemaphoreTake(s.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
    s.seq = 0;
    s.len = 0;
    s.captured = 0;
    xSemaphoreGive(s.lock);
  }
}

void invalidateAll() {
  for (int i = 0; i <= MAX_CLIENTS; i++) {
    Slot& s = g[i];
    if (!s.lock) continue;
    if (xSemaphoreTake(s.lock, pdMS_TO_TICKS(50)) == pdTRUE) {
      s.seq = 0;
      s.len = 0;
      s.captured = 0;
      xSemaphoreGive(s.lock);
    }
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
  portENTER_CRITICAL(&gMux);
  for (int i = 1; i <= MAX_CLIENTS; i++) {
    if (g[i].used) n++;
  }
  portEXIT_CRITICAL(&gMux);
  return n;
}

void markDelivered(int id) {
  if (id < 0 || id > MAX_CLIENTS) return;
  gDelivered++;
}

Stats stats() {
  Stats st;
  st.published = gPublished;
  st.delivered = gDelivered;
  st.drops     = gDropsTotal;
  st.snapshotAgeMs = ageMs(SNAPSHOT_ID);
  st.clients   = (uint16_t)activeClients();
  st.fps       = (gLastPublish && millis() - gLastPublish > 2000) ? 0 : gFps;
  st.stackHighWater = gProducerTask
    ? (uint16_t)uxTaskGetStackHighWaterMark(gProducerTask) : 0;
  return st;
}

}  // namespace hub
