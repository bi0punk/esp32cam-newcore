#pragma once
#include <Arduino.h>

namespace motion {

void begin();
void loop();          // no-op (tarea propia)

struct State {
  bool     enabled;
  bool     active;
  uint32_t events;
  uint32_t lastEventMs;   // millis del último evento (0 = ninguno)
  uint8_t  ratio;         // % de píxeles cambiados en el último frame
};

State state();
void triggerTest();     // fuerza un evento (pruebas / integración)

struct Event { uint32_t ms; uint8_t ratio; };
int  eventCount();
bool eventAt(int i, Event& out);   // 0 = más reciente
uint16_t stackHighWater();         // palabras libres mínimas de la tarea

}  // namespace motion
