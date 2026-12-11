#pragma once
#include <Arduino.h>

namespace mqtt {

void begin();
void loop();
void restart();          // fuerza reconexión con la configuración actual
bool connected();
bool enabled();
const char* lastError();
const char* clientId();
void publishState();
void publishSnapshot();
void requestEvent(uint8_t ratio);   // publica evento de movimiento (desde otra tarea)
void requestSnapshot();

struct Stats {
  bool     running;
  bool     connected;
  bool     enabled;
  uint32_t bootId;
  uint32_t eventSeq;
  uint32_t queued;
  uint32_t dropped;
  char     error[64];
};
Stats stats();

}  // namespace mqtt
