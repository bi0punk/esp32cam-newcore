#pragma once
#include "config_data.h"

namespace cfg {

// Límites únicos compartidos por defaults/clamp/API/consola.
static constexpr int FRAMESIZE_MAX     = 13;
static constexpr int QUALITY_MAX       = 63;
static constexpr int FPS_MIN           = 1;
static constexpr int FPS_MAX           = 25;
static constexpr int LED_INTENSITY_MAX = 255;
static constexpr int MOTION_SENS_MIN   = 1;
static constexpr int MOTION_SENS_MAX   = 100;
static constexpr int MOTION_COOL_MIN   = 1;
static constexpr int MOTION_COOL_MAX   = 300;

// Validación pura: no tocan la configuración global ni NVS.
bool setString(Data& d, const char* key, const char* value);
bool applyVar(Data& d, const char* var, int value);
bool setRoi(Data& d, int x, int y, int w, int h);  // valida la combinación completa

}  // namespace cfg
