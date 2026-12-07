#include "log.h"
#include "app_config.h"
#include <cstdarg>
#include <cstring>

namespace logbuf {

static constexpr int LINE_LEN = 128;

static char      gLines[LOG_LINES][LINE_LEN];
static int       gCount = 0;
static int       gHead  = 0;
static portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

void begin() {
  portENTER_CRITICAL(&gMux);
  gCount = 0;
  gHead = 0;
  memset(gLines, 0, sizeof(gLines));
  portEXIT_CRITICAL(&gMux);
}

void add(const char* line) {
  if (!line) return;

  char buf[LINE_LEN];
  snprintf(buf, sizeof(buf), "%7lus %s", (unsigned long)(millis() / 1000), line);

  portENTER_CRITICAL(&gMux);
  strncpy(gLines[gHead], buf, LINE_LEN - 1);
  gLines[gHead][LINE_LEN - 1] = '\0';
  gHead = (gHead + 1) % LOG_LINES;
  if (gCount < LOG_LINES) gCount++;
  portEXIT_CRITICAL(&gMux);
}

void printf(const char* fmt, ...) {
  char tmp[LINE_LEN];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(tmp, sizeof(tmp), fmt, ap);
  va_end(ap);

  // quita salto de línea final
  size_t n = strlen(tmp);
  while (n > 0 && (tmp[n - 1] == '\n' || tmp[n - 1] == '\r')) tmp[--n] = '\0';
  if (n == 0) return;

  Serial.println(tmp);
  add(tmp);
}

int count() {
  int c;
  portENTER_CRITICAL(&gMux);
  c = gCount;
  portEXIT_CRITICAL(&gMux);
  return c;
}

bool line(int i, char* out, size_t outLen) {
  bool ok = false;
  portENTER_CRITICAL(&gMux);
  if (i >= 0 && i < gCount) {
    int start = (gCount == LOG_LINES) ? gHead : 0;
    int idx = (start + i) % LOG_LINES;
    strncpy(out, gLines[idx], outLen - 1);
    out[outLen - 1] = '\0';
    ok = true;
  }
  portEXIT_CRITICAL(&gMux);
  return ok;
}

void clear() {
  portENTER_CRITICAL(&gMux);
  gCount = 0;
  gHead = 0;
  portEXIT_CRITICAL(&gMux);
}

}  // namespace logbuf
