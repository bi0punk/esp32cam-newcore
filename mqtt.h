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

}  // namespace mqtt
