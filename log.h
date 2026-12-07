#pragma once
#include <Arduino.h>

namespace logbuf {

void begin();
void add(const char* line);
void printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

int  count();
// Copia la línea i (0 = más antigua) en out. Devuelve false si no existe.
bool line(int i, char* out, size_t outLen);
void clear();

}  // namespace logbuf

#define LOGF(...) logbuf::printf(__VA_ARGS__)
#define LOGLN(s)  logbuf::printf("%s\n", (s))
#define LOGL(x)   logbuf::printf("%s\n", String(x).c_str())
