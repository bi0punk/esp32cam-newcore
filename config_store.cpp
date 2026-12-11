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
  if (g.framesize > FRAMESIZE_MAX) g.framesize = 10;
  if (g.quality   > QUALITY_MAX)   g.quality   = 14;
  if (g.fps < FPS_MIN || g.fps > FPS_MAX) g.fps = 15;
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
  if (g.motionSensitivity < MOTION_SENS_MIN || g.motionSensitivity > MOTION_SENS_MAX)
    g.motionSensitivity = 60;
  if (g.motionCooldown < MOTION_COOL_MIN || g.motionCooldown > MOTION_COOL_MAX)
    g.motionCooldown = 10;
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

void replace(const Data& d) {
  g = d;
  markDirty();
}

bool setRoi(int x, int y, int w, int h) {
  if (!setRoi(g, x, y, w, h)) return false;
  markDirty();
  return true;
}

bool applyVar(const char* var, int value) {
  if (!applyVar(g, var, value)) return false;
  markDirty();
  return true;
}

}  // namespace cfg
