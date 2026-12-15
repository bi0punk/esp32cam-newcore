#include "config_validate.h"
#include <cstring>

namespace cfg {

// Copia validando longitud mínima/máxima. No escribe nada si falla.
static bool copyChecked(char* dst, size_t dstLen, const char* src,
                        size_t minLen, size_t maxLen) {
  if (!dst || !src) return false;
  size_t n = strlen(src);
  if (n < minLen || n > maxLen || n >= dstLen) return false;
  memcpy(dst, src, n + 1);
  return true;
}

// hostname mDNS: letras, digitos y guion.
static bool validHostname(const char* s) {
  size_t n = strlen(s);
  if (n < 1 || n > 31) return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-';
    if (!ok) return false;
  }
  return s[0] != '-' && s[n - 1] != '-';
}

// Prefijo/base de topics MQTT: letras, digitos, '-', '_' y '/' sin vacios.
static bool validTopicPath(const char* s) {
  size_t n = strlen(s);
  if (n < 1 || n > 31) return false;
  if (s[0] == '/' || s[n - 1] == '/') return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '/';
    if (!ok) return false;
    if (c == '/' && s[i + 1] == '/') return false;
  }
  return true;
}

bool setString(Data& d, const char* key, const char* value) {
  if (!key || !value) return false;

  if (!strcmp(key, "ssid"))           return copyChecked(d.ssid,     sizeof(d.ssid),     value, 1, 32);
  if (!strcmp(key, "pass"))           return copyChecked(d.pass,     sizeof(d.pass),     value, 0, 63);
  if (!strcmp(key, "hostname"))       return validHostname(value) && copyChecked(d.hostname, sizeof(d.hostname), value, 1, 31);
  if (!strcmp(key, "apPass"))         return copyChecked(d.apPass, sizeof(d.apPass), value, 8, 63);
  if (!strcmp(key, "authUser"))       return copyChecked(d.authUser, sizeof(d.authUser), value, 3, 31);
  if (!strcmp(key, "authPass"))       return copyChecked(d.authPass, sizeof(d.authPass), value, 4, 63);
  if (!strcmp(key, "mqttHost"))       return copyChecked(d.mqttHost, sizeof(d.mqttHost), value, 0, 63);
  if (!strcmp(key, "mqttUser"))       return copyChecked(d.mqttUser, sizeof(d.mqttUser), value, 0, 31);
  if (!strcmp(key, "mqttPass"))       return copyChecked(d.mqttPass, sizeof(d.mqttPass), value, 0, 63);
  if (!strcmp(key, "mqttBase"))       return validTopicPath(value) && copyChecked(d.mqttBase, sizeof(d.mqttBase), value, 1, 31);
  if (!strcmp(key, "mqttDiscPrefix")) return validTopicPath(value) && copyChecked(d.mqttDiscPrefix, sizeof(d.mqttDiscPrefix), value, 1, 31);
  if (!strcmp(key, "mqttDevName"))    return copyChecked(d.mqttDevName, sizeof(d.mqttDevName), value, 1, 31);
  return false;
}

bool setRoi(Data& d, int x, int y, int w, int h) {
  if (x < 0 || x > 95 || y < 0 || y > 95) return false;
  if (w < 5 || w > 100 || h < 5 || h > 100) return false;
  if (x + w > 100 || y + h > 100) return false;
  d.motionRoiX = (uint8_t)x;
  d.motionRoiY = (uint8_t)y;
  d.motionRoiW = (uint8_t)w;
  d.motionRoiH = (uint8_t)h;
  return true;
}

bool applyVar(Data& d, const char* var, int value) {
  if (!var) return false;

  if (!strcmp(var, "framesize")) {
    if (value < 0 || value > FRAMESIZE_MAX) return false;
    d.framesize = (uint8_t)value;
  } else if (!strcmp(var, "quality")) {
    if (value < 0 || value > QUALITY_MAX) return false;
    d.quality = (uint8_t)value;
  } else if (!strcmp(var, "fps")) {
    if (value < FPS_MIN || value > FPS_MAX) return false;
    d.fps = (uint8_t)value;
  } else if (!strcmp(var, "brightness")) {
    if (value < -2 || value > 2) return false;
    d.brightness = (int8_t)value;
  } else if (!strcmp(var, "contrast")) {
    if (value < -2 || value > 2) return false;
    d.contrast = (int8_t)value;
  } else if (!strcmp(var, "saturation")) {
    if (value < -2 || value > 2) return false;
    d.saturation = (int8_t)value;
  } else if (!strcmp(var, "hmirror")) {
    if (value != 0 && value != 1) return false;
    d.hmirror = value;
  } else if (!strcmp(var, "vflip")) {
    if (value != 0 && value != 1) return false;
    d.vflip = value;
  } else if (!strcmp(var, "led_intensity")) {
    if (value < 0 || value > LED_INTENSITY_MAX) return false;
    d.ledIntensity = (uint8_t)value;
  } else if (!strcmp(var, "led_enabled")) {
    if (value != 0 && value != 1) return false;
    d.ledEnabled = value;
  } else if (!strcmp(var, "otaArduino")) {
    if (value != 0 && value != 1) return false;
    d.otaArduino = value;
  } else if (!strcmp(var, "mqttEnabled")) {
    if (value != 0 && value != 1) return false;
    d.mqttEnabled = value;
  } else if (!strcmp(var, "mqttPort")) {
    if (value < 1 || value > 65535) return false;
    d.mqttPort = (uint16_t)value;
  } else if (!strcmp(var, "mqttDisc")) {
    if (value != 0 && value != 1) return false;
    d.mqttDisc = value;
  } else if (!strcmp(var, "mqttSnapInterval")) {
    if (value < 0 || value > 3600) return false;
    d.mqttSnapInterval = (uint16_t)value;
  } else if (!strcmp(var, "motionEnabled")) {
    if (value != 0 && value != 1) return false;
    d.motionEnabled = value;
  } else if (!strcmp(var, "motionSensitivity")) {
    if (value < MOTION_SENS_MIN || value > MOTION_SENS_MAX) return false;
    d.motionSensitivity = (uint8_t)value;
  } else if (!strcmp(var, "motionCooldown")) {
    if (value < MOTION_COOL_MIN || value > MOTION_COOL_MAX) return false;
    d.motionCooldown = (uint16_t)value;
  } else if (!strcmp(var, "motionRoiX")) {
    if (value < 0 || value > 95) return false;
    if (value + d.motionRoiW > 100) return false;
    d.motionRoiX = (uint8_t)value;
  } else if (!strcmp(var, "motionRoiY")) {
    if (value < 0 || value > 95) return false;
    if (value + d.motionRoiH > 100) return false;
    d.motionRoiY = (uint8_t)value;
  } else if (!strcmp(var, "motionRoiW")) {
    if (value < 5 || value > 100) return false;
    if (d.motionRoiX + value > 100) return false;
    d.motionRoiW = (uint8_t)value;
  } else if (!strcmp(var, "motionRoiH")) {
    if (value < 5 || value > 100) return false;
    if (d.motionRoiY + value > 100) return false;
    d.motionRoiH = (uint8_t)value;
  } else {
    return false;
  }

  return true;
}

}  // namespace cfg
