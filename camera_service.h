#pragma once
#include <Arduino.h>
#include <esp_camera.h>

namespace camera {

bool  begin();                 // inicializa y prueba captura (con fallback a DRAM)
bool  ready();
sensor_t* sensor();

camera_fb_t* acquire();
void  release(camera_fb_t* fb);

bool  testCapture();           // captura y devuelve el frame
bool  isLiveVar(const char* var);                // nombre válido sin aplicar nada
bool  applyLiveVar(const char* var, int value);  // ajustes de sensor no persistidos
void  applyConfig();           // reaplica cfg (framesize, calidad, imagen, flip)
void  loop();                  // health-check periódico y auto-recuperación

const char* lastError();
int   failures();
uint32_t totalFrames();

}  // namespace camera
