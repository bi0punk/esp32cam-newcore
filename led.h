#pragma once
#include <Arduino.h>

namespace led {

void begin();
void apply();                 // recalcula el duty según config + clientes
void setIntensity(uint8_t v); // 0..255 (no enciende por sí solo)
void setEnabled(bool on);     // encendido manual
void streamStarted();
void streamEnded();
int  streamClients();
bool isOn();
int  duty();

void loop();                  // seguridad: apaga el LED manual tras 5 min

}  // namespace led
