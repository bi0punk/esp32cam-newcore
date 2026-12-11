#pragma once
#include <Arduino.h>

namespace cfg {

struct Data {
  // Red
  char ssid[33];
  char pass[64];
  char hostname[32];
  char apPass[64];

  // Autenticación HTTP
  char authUser[32];
  char authPass[64];

  // Cámara
  uint8_t framesize;    // framesize_t
  uint8_t quality;      // 0..63
  uint8_t fps;          // 1..25 (stream)
  int8_t  brightness;   // -2..2
  int8_t  contrast;     // -2..2
  int8_t  saturation;   // -2..2
  bool    hmirror;
  bool    vflip;

  // LED flash
  bool    ledEnabled;
  uint8_t ledIntensity; // 0..255

  // OTA por ArduinoOTA (experimental, desactivado por defecto)
  bool    otaArduino;

  // MQTT / Home Assistant
  bool     mqttEnabled;
  char     mqttHost[64];
  uint16_t mqttPort;
  char     mqttUser[32];
  char     mqttPass[64];
  char     mqttBase[32];
  bool     mqttDisc;
  char     mqttDiscPrefix[32];
  char     mqttDevName[32];
  uint16_t mqttSnapInterval;   // segundos (0 = solo bajo demanda)

  // Detección de movimiento
  bool     motionEnabled;
  uint8_t  motionSensitivity;  // 1..100
  uint16_t motionCooldown;     // segundos
  uint8_t  motionRoiX, motionRoiY, motionRoiW, motionRoiH;  // porcentaje
};

void      begin();
Data&     get();
bool      save();
void      markDirty();       // guarda de forma diferida (evita desgaste de NVS)
void      loop();            // persiste si hay cambios y pasó el debounce
void      factoryReset();
const char* versionTag();   // etiqueta de la versión de configuración
uint16_t    boots();        // contador de arranques

// Validación pura sobre una copia: no tocan la configuración global ni NVS.
bool setString(Data& d, const char* key, const char* value);
bool applyVar(Data& d, const char* var, int value);
bool setRoi(Data& d, int x, int y, int w, int h);  // valida la combinación completa

// Publica una copia ya validada y la marca para persistir.
void replace(const Data& d);

// Equivalentes sobre la configuración global (consola, MQTT).
bool applyVar(const char* var, int value);
bool setRoi(int x, int y, int w, int h);   // valida la combinación completa

}  // namespace cfg
