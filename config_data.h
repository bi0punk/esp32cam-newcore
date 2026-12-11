#pragma once
#include <stdint.h>

namespace cfg {

// Datos de configuración sin dependencias de Arduino: se pueden validar y
// probar en host (CI) además de en el firmware.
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

}  // namespace cfg
