#pragma once
#include <Arduino.h>
#include <esp_camera.h>

namespace camera {

enum class State : uint8_t {
  Initializing,
  Ready,
  Recovering,
  Degraded,
};

struct Status {
  State    state;
  bool     ready;
  bool     psram;
  int      pid;
  int      failures;
  uint32_t frames;
  uint32_t generation;
  uint32_t nextRetryInMs;   // 0 = sin reintento programado
  int      fbCount;
  int      framesize;       // aplicado en el sensor
  int      quality;         // aplicado en el sensor
  camera_status_t sensor;   // últimos valores publicados por el sensor
  char     error[64];
};

Status status();
const char* stateName(State s);
bool  ready();                 // conveniencia: estado Ready y captura operativa

bool  begin();                 // inicializa y prueba captura (con fallback a DRAM)

camera_fb_t* acquire();
void  release(camera_fb_t* fb);

bool  testCapture();           // captura y devuelve el frame
bool  isLiveVar(const char* var);                // nombre válido sin aplicar nada
bool  applyLiveVar(const char* var, int value);  // ajustes de sensor no persistidos
bool  applyConfig();           // reaplica cfg; false si el hardware no lo aceptó
void  loop();                  // health-check periódico y auto-recuperación

}  // namespace camera
