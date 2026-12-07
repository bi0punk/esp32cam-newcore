#include "config_store.h"
#include "app_config.h"
#include <Preferences.h>
#include <cstring>

namespace cfg {

static constexpr uint16_t CONFIG_VERSION = 1;

static Data   g;
static Preferences prefs;
static bool   gDirty = false;
static uint32_t gDirtySince = 0;
static uint16_t gBoots = 0;

static char* copyStr(char* dst, size_t dstLen, const String& src) {
  strncpy(dst, src.c_str(), dstLen - 1);
  dst[dstLen - 1] = '\0';
  return dst;
}

static void defaults() {
  memset(&g, 0, sizeof(g));
  copyStr(g.ssid,     sizeof(g.ssid),     DEF_WIFI_SSID);
  copyStr(g.pass,     sizeof(g.pass),     DEF_WIFI_PASS);
  copyStr(g.hostname, sizeof(g.hostname), DEF_HOSTNAME);
  copyStr(g.apPass,   sizeof(g.apPass),   DEF_AP_PASS);
  copyStr(g.authUser, sizeof(g.authUser), DEF_AUTH_USER);
  copyStr(g.authPass, sizeof(g.authPass), DEF_AUTH_PASS);

  g.framesize    = 10;   // FRAMESIZE_VGA
  g.quality      = 14;
  g.fps          = 15;
  g.brightness   = 0;
  g.contrast     = 0;
  g.saturation   = 0;
  g.hmirror      = false;
  g.vflip        = false;
  g.ledEnabled   = false;
  g.ledIntensity = 0;
  g.otaArduino   = false;
  g.mqttEnabled  = false;
  copyStr(g.mqttHost, sizeof(g.mqttHost), "192.168.1.33");
  g.mqttPort     = 1883;
  g.mqttUser[0]  = '\0';
  g.mqttPass[0]  = '\0';
  copyStr(g.mqttBase, sizeof(g.mqttBase), "esp32cam");
  g.mqttDisc     = true;
  copyStr(g.mqttDiscPrefix, sizeof(g.mqttDiscPrefix), "homeassistant");
  copyStr(g.mqttDevName, sizeof(g.mqttDevName), "ESP32-CAM");
  g.mqttSnapInterval = 0;
  g.motionEnabled    = false;
  g.motionSensitivity = 60;
  g.motionCooldown   = 10;
  g.motionRoiX = 0; g.motionRoiY = 0; g.motionRoiW = 100; g.motionRoiH = 100;
}

static void clampValues() {
  if (g.framesize > 15) g.framesize = 10;
  if (g.quality   > 63) g.quality   = 14;
  if (g.fps < 1 || g.fps > 25) g.fps = 15;
  if (g.brightness < -2) g.brightness = -2;
  if (g.brightness >  2) g.brightness =  2;
  if (g.contrast   < -2) g.contrast   = -2;
  if (g.contrast   >  2) g.contrast   =  2;
  if (g.saturation < -2) g.saturation = -2;
  if (g.saturation >  2) g.saturation =  2;
  if (g.hostname[0] == '\0') copyStr(g.hostname, sizeof(g.hostname), DEF_HOSTNAME);
  if (g.ssid[0]     == '\0') copyStr(g.ssid,     sizeof(g.ssid),     DEF_WIFI_SSID);
  if (g.authUser[0] == '\0') copyStr(g.authUser, sizeof(g.authUser), DEF_AUTH_USER);
  if (g.apPass[0]   == '\0') copyStr(g.apPass,   sizeof(g.apPass),   DEF_AP_PASS);
  if (g.mqttHost[0] == '\0') copyStr(g.mqttHost, sizeof(g.mqttHost), "192.168.1.33");
  if (g.mqttBase[0] == '\0') copyStr(g.mqttBase, sizeof(g.mqttBase), "esp32cam");
  if (g.mqttDiscPrefix[0] == '\0') copyStr(g.mqttDiscPrefix, sizeof(g.mqttDiscPrefix), "homeassistant");
  if (g.mqttDevName[0] == '\0') copyStr(g.mqttDevName, sizeof(g.mqttDevName), "ESP32-CAM");
  if (g.mqttPort == 0) g.mqttPort = 1883;
  if (g.motionSensitivity < 1 || g.motionSensitivity > 100) g.motionSensitivity = 60;
  if (g.motionCooldown < 1 || g.motionCooldown > 300) g.motionCooldown = 10;
  if (g.motionRoiW < 5 || g.motionRoiW > 100) g.motionRoiW = 100;
  if (g.motionRoiH < 5 || g.motionRoiH > 100) g.motionRoiH = 100;
  if (g.motionRoiX > 100 - g.motionRoiW) g.motionRoiX = 100 - g.motionRoiW;
  if (g.motionRoiY > 100 - g.motionRoiH) g.motionRoiY = 100 - g.motionRoiH;
}

void begin() {
  prefs.begin("cam", false);

  gBoots = prefs.getUShort("boots", 0) + 1;
  if (gBoots == 0) gBoots = 1;
  prefs.putUShort("boots", gBoots);

  uint16_t v = prefs.getUShort("cfgv", 0);

  if (v != CONFIG_VERSION) {
    defaults();
    save();
    return;
  }

  copyStr(g.ssid,     sizeof(g.ssid),     prefs.getString("ssid", DEF_WIFI_SSID));
  copyStr(g.pass,     sizeof(g.pass),     prefs.getString("pass", DEF_WIFI_PASS));
  copyStr(g.hostname, sizeof(g.hostname), prefs.getString("host", DEF_HOSTNAME));
  copyStr(g.apPass,   sizeof(g.apPass),   prefs.getString("appass", DEF_AP_PASS));
  copyStr(g.authUser, sizeof(g.authUser), prefs.getString("auser", DEF_AUTH_USER));
  copyStr(g.authPass, sizeof(g.authPass), prefs.getString("apass", DEF_AUTH_PASS));

  g.framesize    = prefs.getUChar("fs", 10);
  g.quality      = prefs.getUChar("q", 14);
  g.fps          = prefs.getUChar("fps", 15);
  g.brightness   = prefs.getChar("br", 0);
  g.contrast     = prefs.getChar("co", 0);
  g.saturation   = prefs.getChar("sa", 0);
  g.hmirror      = prefs.getBool("hm", false);
  g.vflip        = prefs.getBool("vf", false);
  g.ledEnabled   = prefs.getBool("led", false);
  g.ledIntensity = prefs.getUChar("ledi", 0);
  g.otaArduino   = prefs.getBool("otaa", false);
  g.mqttEnabled  = prefs.getBool("mqen", false);
  copyStr(g.mqttHost, sizeof(g.mqttHost), prefs.getString("mqhost", "192.168.1.33"));
  g.mqttPort     = prefs.getUShort("mqport", 1883);
  copyStr(g.mqttUser, sizeof(g.mqttUser), prefs.getString("mquser", ""));
  copyStr(g.mqttPass, sizeof(g.mqttPass), prefs.getString("mqpass", ""));
  copyStr(g.mqttBase, sizeof(g.mqttBase), prefs.getString("mqbase", "esp32cam"));
  g.mqttDisc     = prefs.getBool("mqdisc", true);
  copyStr(g.mqttDiscPrefix, sizeof(g.mqttDiscPrefix), prefs.getString("mqpref", "homeassistant"));
  copyStr(g.mqttDevName, sizeof(g.mqttDevName), prefs.getString("mqname", "ESP32-CAM"));
  g.mqttSnapInterval = prefs.getUShort("mqsnap", 0);
  g.motionEnabled    = prefs.getBool("moen", false);
  g.motionSensitivity = prefs.getUChar("mosens", 60);
  g.motionCooldown   = prefs.getUShort("mocool", 10);
  g.motionRoiX = prefs.getUChar("mox", 0);
  g.motionRoiY = prefs.getUChar("moy", 0);
  g.motionRoiW = prefs.getUChar("mow", 100);
  g.motionRoiH = prefs.getUChar("moh", 100);

  clampValues();
}

Data& get() { return g; }

bool save() {
  prefs.putUShort("cfgv", CONFIG_VERSION);
  prefs.putString("ssid", g.ssid);
  prefs.putString("pass", g.pass);
  prefs.putString("host", g.hostname);
  prefs.putString("appass", g.apPass);
  prefs.putString("auser", g.authUser);
  prefs.putString("apass", g.authPass);
  prefs.putUChar("fs", g.framesize);
  prefs.putUChar("q", g.quality);
  prefs.putUChar("fps", g.fps);
  prefs.putChar("br", g.brightness);
  prefs.putChar("co", g.contrast);
  prefs.putChar("sa", g.saturation);
  prefs.putBool("hm", g.hmirror);
  prefs.putBool("vf", g.vflip);
  prefs.putBool("led", g.ledEnabled);
  prefs.putUChar("ledi", g.ledIntensity);
  prefs.putBool("otaa", g.otaArduino);
  prefs.putBool("mqen", g.mqttEnabled);
  prefs.putString("mqhost", g.mqttHost);
  prefs.putUShort("mqport", g.mqttPort);
  prefs.putString("mquser", g.mqttUser);
  prefs.putString("mqpass", g.mqttPass);
  prefs.putString("mqbase", g.mqttBase);
  prefs.putBool("mqdisc", g.mqttDisc);
  prefs.putString("mqpref", g.mqttDiscPrefix);
  prefs.putString("mqname", g.mqttDevName);
  prefs.putUShort("mqsnap", g.mqttSnapInterval);
  prefs.putBool("moen", g.motionEnabled);
  prefs.putUChar("mosens", g.motionSensitivity);
  prefs.putUShort("mocool", g.motionCooldown);
  prefs.putUChar("mox", g.motionRoiX);
  prefs.putUChar("moy", g.motionRoiY);
  prefs.putUChar("mow", g.motionRoiW);
  prefs.putUChar("moh", g.motionRoiH);
  gDirty = false;
  return true;
}

void markDirty() {
  gDirty = true;
  gDirtySince = millis();
}

void loop() {
  if (!gDirty) return;
  if (millis() - gDirtySince < 3000) return;
  save();
}

void factoryReset() {
  prefs.clear();
  defaults();
  save();
  delay(100);
  ESP.restart();
}

const char* versionTag() { return "v1"; }
uint16_t boots() { return gBoots; }

bool setRoi(int x, int y, int w, int h) {
  if (x < 0 || x > 95 || y < 0 || y > 95) return false;
  if (w < 5 || w > 100 || h < 5 || h > 100) return false;
  if (x + w > 100 || y + h > 100) return false;
  g.motionRoiX = (uint8_t)x;
  g.motionRoiY = (uint8_t)y;
  g.motionRoiW = (uint8_t)w;
  g.motionRoiH = (uint8_t)h;
  gDirty = true;
  gDirtySince = millis();
  return true;
}

bool applyVar(const char* var, int value) {
  if (!var) return false;

  if (!strcmp(var, "framesize")) {
    if (value < 0 || value > 13) return false;
    g.framesize = (uint8_t)value;
  } else if (!strcmp(var, "quality")) {
    if (value < 0 || value > 63) return false;
    g.quality = (uint8_t)value;
  } else if (!strcmp(var, "fps")) {
    if (value < 1 || value > 25) return false;
    g.fps = (uint8_t)value;
  } else if (!strcmp(var, "brightness")) {
    if (value < -2 || value > 2) return false;
    g.brightness = (int8_t)value;
  } else if (!strcmp(var, "contrast")) {
    if (value < -2 || value > 2) return false;
    g.contrast = (int8_t)value;
  } else if (!strcmp(var, "saturation")) {
    if (value < -2 || value > 2) return false;
    g.saturation = (int8_t)value;
  } else if (!strcmp(var, "hmirror")) {
    if (value != 0 && value != 1) return false;
    g.hmirror = value;
  } else if (!strcmp(var, "vflip")) {
    if (value != 0 && value != 1) return false;
    g.vflip = value;
  } else if (!strcmp(var, "led_intensity")) {
    if (value < 0 || value > 255) return false;
    g.ledIntensity = (uint8_t)value;
  } else if (!strcmp(var, "led_enabled")) {
    if (value != 0 && value != 1) return false;
    g.ledEnabled = value;
  } else if (!strcmp(var, "otaArduino")) {
    if (value != 0 && value != 1) return false;
    g.otaArduino = value;
  } else if (!strcmp(var, "mqttEnabled")) {
    if (value != 0 && value != 1) return false;
    g.mqttEnabled = value;
  } else if (!strcmp(var, "mqttPort")) {
    if (value < 1 || value > 65535) return false;
    g.mqttPort = (uint16_t)value;
  } else if (!strcmp(var, "mqttDisc")) {
    if (value != 0 && value != 1) return false;
    g.mqttDisc = value;
  } else if (!strcmp(var, "mqttSnapInterval")) {
    if (value < 0 || value > 3600) return false;
    g.mqttSnapInterval = (uint16_t)value;
  } else if (!strcmp(var, "motionEnabled")) {
    if (value != 0 && value != 1) return false;
    g.motionEnabled = value;
  } else if (!strcmp(var, "motionSensitivity")) {
    if (value < 1 || value > 100) return false;
    g.motionSensitivity = (uint8_t)value;
  } else if (!strcmp(var, "motionCooldown")) {
    if (value < 1 || value > 300) return false;
    g.motionCooldown = (uint16_t)value;
  } else if (!strcmp(var, "motionRoiX")) {
    if (value < 0 || value > 95) return false;
    if (value + g.motionRoiW > 100) return false;
    g.motionRoiX = (uint8_t)value;
  } else if (!strcmp(var, "motionRoiY")) {
    if (value < 0 || value > 95) return false;
    if (value + g.motionRoiH > 100) return false;
    g.motionRoiY = (uint8_t)value;
  } else if (!strcmp(var, "motionRoiW")) {
    if (value < 5 || value > 100) return false;
    if (g.motionRoiX + value > 100) return false;
    g.motionRoiW = (uint8_t)value;
  } else if (!strcmp(var, "motionRoiH")) {
    if (value < 5 || value > 100) return false;
    if (g.motionRoiY + value > 100) return false;
    g.motionRoiH = (uint8_t)value;
  } else {
    return false;
  }

  gDirty = true;
  gDirtySince = millis();
  return true;
}

}  // namespace cfg
