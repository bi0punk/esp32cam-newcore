#pragma once
#include <Arduino.h>

namespace mqtt {

void begin();
void loop();
void restart();          // fuerza reconexión con la configuración actual
bool connected();
bool enabled();
const char* lastError();
void publishState();
void publishSnapshot();
void requestEvent(uint8_t ratio);   // publica evento de movimiento (desde otra tarea)
void requestSnapshot();

}  // namespace mqtt
