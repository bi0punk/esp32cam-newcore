#pragma once
#include <Arduino.h>

namespace led {

void begin();
void apply();                 // recalcula el duty según el estado en RAM
void sync();                  // recarga enabled/intensity desde cfg y aplica
int  streamClients();         // fuente única: FrameHub
bool isOn();
int  duty();

void loop();                  // seguridad: apaga el LED manual tras 5 min

}  // namespace led
