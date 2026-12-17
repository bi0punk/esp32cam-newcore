#include "config_store.h"
#include "config_record.h"
#include "app_config.h"
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_random.h>
#include <cstring>
#include "log.h"

namespace cfg {

static constexpr uint16_t LEGACY_VERSION = 1;
static constexpr const char* NVS_NS      = "cam";

static Data   g;
static Preferences prefs;
static bool   gDirty = false;
static uint32_t gDirtySince = 0;
static uint16_t gBoots = 0;
static uint32_t gRevision = 0;
static int      gActiveSlot = -1;      // 0 = cfgA, 1 = cfgB, -1 = sin registro
static SemaphoreHandle_t gMux = nullptr;
static bool     gStorageOk = true;
static uint32_t gSavedCrc = 0;
static bool     gSavedValid = false;

enum class Source : uint8_t { Record, Legacy, Defaults, Unknown };
static Source gSource = Source::Defaults;
static bool   gLegacyBackup = false;

static char* copyStr(char* dst, size_t dstLen, const String& src) {
  strncpy(dst, src.c_str(), dstLen - 1);
  dst[dstLen - 1] = '\0';
  return dst;
}

// Identidad MQTT única para equipos nuevos. Las configuraciones migradas
// conservan su base personalizada (por ejemplo, "esp32cam").
static String uniqueMqttBase() {
  char buf[32];
  uint32_t mac = (uint32_t)ESP.getEfuseMac();
  snprintf(buf, sizeof(buf), "esp32cam-%06X", (unsigned)(mac & 0xFFFFFF));
  return String(buf);
}

static String uniqueMqttName() {
  char buf[32];
  uint32_t mac = (uint32_t)ESP.getEfuseMac();
  snprintf(buf, sizeof(buf), "ESP32-CAM-%04X", (unsigned)(mac & 0xFFFF));
  return String(buf);
}

// Contraseña aleatoria sin caracteres ambiguos. Solo se muestra por serie en
// el primer arranque o tras un reset de fábrica; nunca va al log en RAM.
static void randomToken(char* out, size_t len) {
  static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
  if (!out || len < 2) return;
  for (size_t i = 0; i + 1 < len; i++) {
    out[i] = alphabet[esp_random() % (sizeof(alphabet) - 1)];
  }
  out[len - 1] = '\0';
}

static void printProvisioning() {
  uint32_t mac = (uint32_t)ESP.getEfuseMac();
  Serial.printf("\n[setup] Credenciales iniciales (canal local serie):\n");
  Serial.printf("  HTTP: %s / %s\n", g.authUser, g.authPass);
  Serial.printf("  AP:   ESP32CAM-%04X / %s\n", (unsigned)(mac & 0xFFFF), g.apPass);
  Serial.printf("  Cambia la clave HTTP al primer uso.\n\n");
}

static void defaults() {
  memset(&g, 0, sizeof(g));
  copyStr(g.ssid,     sizeof(g.ssid),     DEF_WIFI_SSID);
  copyStr(g.pass,     sizeof(g.pass),     DEF_WIFI_PASS);
  copyStr(g.hostname, sizeof(g.hostname), DEF_HOSTNAME);
  randomToken(g.apPass, 11);
  copyStr(g.authUser, sizeof(g.authUser), DEF_AUTH_USER);
  randomToken(g.authPass, 13);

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
  g.mqttHost[0] = '\0';
  g.mqttPort     = 1883;
  g.mqttUser[0]  = '\0';
  g.mqttPass[0]  = '\0';
  copyStr(g.mqttBase, sizeof(g.mqttBase), uniqueMqttBase());
  g.mqttDisc     = true;
  copyStr(g.mqttDiscPrefix, sizeof(g.mqttDiscPrefix), "homeassistant");
  copyStr(g.mqttDevName, sizeof(g.mqttDevName), uniqueMqttName());
  g.mqttSnapInterval = 0;
  g.motionEnabled    = false;
  g.motionSensitivity = 60;
  g.motionCooldown   = 10;
  g.motionRoiX = 0; g.motionRoiY = 0; g.motionRoiW = 100; g.motionRoiH = 100;
}

static void clampValues(Data& d) {
  if (d.framesize > FRAMESIZE_MAX) d.framesize = 10;
  if (d.quality   > QUALITY_MAX)   d.quality   = 14;
  if (d.fps < FPS_MIN || d.fps > FPS_MAX) d.fps = 15;
  if (d.brightness < -2) d.brightness = -2;
  if (d.brightness >  2) d.brightness =  2;
  if (d.contrast   < -2) d.contrast   = -2;
  if (d.contrast   >  2) d.contrast   =  2;
  if (d.saturation < -2) d.saturation = -2;
  if (d.saturation >  2) d.saturation =  2;
  if (d.hostname[0] == '\0') copyStr(d.hostname, sizeof(d.hostname), DEF_HOSTNAME);
  if (d.ssid[0]     == '\0') copyStr(d.ssid,     sizeof(d.ssid),     DEF_WIFI_SSID);
  if (d.authUser[0] == '\0') copyStr(d.authUser, sizeof(d.authUser), DEF_AUTH_USER);
  if (d.apPass[0]   == '\0') copyStr(d.apPass,   sizeof(d.apPass),   DEF_AP_PASS);
  if (d.mqttBase[0] == '\0') copyStr(d.mqttBase, sizeof(d.mqttBase), uniqueMqttBase());
  if (d.mqttDiscPrefix[0] == '\0') copyStr(d.mqttDiscPrefix, sizeof(d.mqttDiscPrefix), "homeassistant");
  if (d.mqttDevName[0] == '\0') copyStr(d.mqttDevName, sizeof(d.mqttDevName), uniqueMqttName());
  if (d.mqttPort == 0) d.mqttPort = 1883;
  if (d.motionSensitivity < MOTION_SENS_MIN || d.motionSensitivity > MOTION_SENS_MAX)
    d.motionSensitivity = 60;
  if (d.motionCooldown < MOTION_COOL_MIN || d.motionCooldown > MOTION_COOL_MAX)
    d.motionCooldown = 10;
  if (d.motionRoiW < 5 || d.motionRoiW > 100) d.motionRoiW = 100;
  if (d.motionRoiH < 5 || d.motionRoiH > 100) d.motionRoiH = 100;
  if (d.motionRoiX > 100 - d.motionRoiW) d.motionRoiX = 100 - d.motionRoiW;
  if (d.motionRoiY > 100 - d.motionRoiH) d.motionRoiY = 100 - d.motionRoiH;
}

static void lock() {
  if (!gMux) gMux = xSemaphoreCreateMutex();
  if (gMux) xSemaphoreTake(gMux, portMAX_DELAY);
}

static void unlock() {
  if (gMux) xSemaphoreGive(gMux);
}

static bool loadSlot(const char* key, Data& out, uint32_t& revision) {
  size_t len = prefs.getBytesLength(key);
  if (len != RECORD_MAX_SIZE) return false;

  uint8_t buf[RECORD_MAX_SIZE];
  size_t got = prefs.getBytes(key, buf, sizeof(buf));
  if (got != len) return false;
  return decodeRecord(buf, got, out, revision);
}

// Lee el esquema v1 de claves individuales. No escribe nada.
static bool readLegacy(Data& d, bool& found) {
  uint16_t v = prefs.getUShort("cfgv", 0);
  if (v == 0) {
    found = false;
    return true;
  }
  if (v != LEGACY_VERSION) {
    LOGF("[cfg] esquema legacy desconocido: %u", (unsigned)v);
    found = false;
    return false;
  }

  copyStr(d.ssid,     sizeof(d.ssid),     prefs.getString("ssid", DEF_WIFI_SSID));
  copyStr(d.pass,     sizeof(d.pass),     prefs.getString("pass", DEF_WIFI_PASS));
  copyStr(d.hostname, sizeof(d.hostname), prefs.getString("host", DEF_HOSTNAME));
  copyStr(d.apPass,   sizeof(d.apPass),   prefs.getString("appass", DEF_AP_PASS));
  copyStr(d.authUser, sizeof(d.authUser), prefs.getString("auser", DEF_AUTH_USER));
  copyStr(d.authPass, sizeof(d.authPass), prefs.getString("apass", DEF_AUTH_PASS));

  d.framesize    = prefs.getUChar("fs", 10);
  d.quality      = prefs.getUChar("q", 14);
  d.fps          = prefs.getUChar("fps", 15);
  d.brightness   = prefs.getChar("br", 0);
  d.contrast     = prefs.getChar("co", 0);
  d.saturation   = prefs.getChar("sa", 0);
  d.hmirror      = prefs.getBool("hm", false);
  d.vflip        = prefs.getBool("vf", false);
  d.ledEnabled   = prefs.getBool("led", false);
  d.ledIntensity = prefs.getUChar("ledi", 0);
  d.otaArduino   = prefs.getBool("otaa", false);
  d.mqttEnabled  = prefs.getBool("mqen", false);
  copyStr(d.mqttHost, sizeof(d.mqttHost), prefs.getString("mqhost", ""));
  d.mqttPort     = prefs.getUShort("mqport", 1883);
  copyStr(d.mqttUser, sizeof(d.mqttUser), prefs.getString("mquser", ""));
  copyStr(d.mqttPass, sizeof(d.mqttPass), prefs.getString("mqpass", ""));
  copyStr(d.mqttBase, sizeof(d.mqttBase), prefs.getString("mqbase", "esp32cam"));
  d.mqttDisc     = prefs.getBool("mqdisc", true);
  copyStr(d.mqttDiscPrefix, sizeof(d.mqttDiscPrefix), prefs.getString("mqpref", "homeassistant"));
  copyStr(d.mqttDevName, sizeof(d.mqttDevName), prefs.getString("mqname", "ESP32-CAM"));
  d.mqttSnapInterval = prefs.getUShort("mqsnap", 0);
  d.motionEnabled    = prefs.getBool("moen", false);
  d.motionSensitivity = prefs.getUChar("mosens", 60);
  d.motionCooldown   = prefs.getUShort("mocool", 10);
  d.motionRoiX = prefs.getUChar("mox", 0);
  d.motionRoiY = prefs.getUChar("moy", 0);
  d.motionRoiW = prefs.getUChar("mow", 100);
  d.motionRoiH = prefs.getUChar("moh", 100);

  found = true;
  return true;
}

// Escribe en la ranura inactiva, verifica y recién entonces la activa.
static bool saveLocked() {
  const uint32_t nextRev = gRevision + 1;
  const int slot = (gActiveSlot == 0) ? 1 : 0;
  const char* key = (slot == 0) ? "cfgA" : "cfgB";
  const uint32_t crc = recordCrc(g);

  // Sin cambios efectivos no se crea una revisión nueva.
  if (gSavedValid && crc == gSavedCrc) {
    gDirty = false;
    return true;
  }

  uint8_t buf[RECORD_MAX_SIZE];
  size_t len = encodeRecord(g, nextRev, buf, sizeof(buf));
  if (len == 0) {
    gStorageOk = false;
    return false;
  }

  size_t written = prefs.putBytes(key, buf, len);
  if (written != len) {
    LOGF("[cfg] escritura NVS fallo (%u/%u)", (unsigned)written, (unsigned)len);
    gStorageOk = false;
    return false;
  }

  Data check;
  uint32_t rev = 0;
  if (!loadSlot(key, check, rev) || rev != nextRev ||
      memcmp(&check, &g, sizeof(Data)) != 0) {
    LOGL("[cfg] verificacion de escritura fallo");
    prefs.remove(key);
    gStorageOk = false;
    return false;
  }

  gRevision   = nextRev;
  gActiveSlot = slot;
  gDirty      = false;
  gStorageOk  = true;
  gSource     = Source::Record;
  gSavedCrc   = crc;
  gSavedValid = true;
  return true;
}

void begin() {
  if (!prefs.begin(NVS_NS, false)) {
    LOGL("[cfg] no se pudo abrir la NVS");
    gStorageOk = false;
  }
  lock();

  gBoots = prefs.getUShort("boots", 0) + 1;
  if (gBoots == 0) gBoots = 1;
  if (prefs.putUShort("boots", gBoots) != sizeof(uint16_t)) {
    LOGL("[cfg] no se pudo guardar el contador de arranques");
    gStorageOk = false;
  }

  Data a, b;
  uint32_t ra = 0, rb = 0;
  bool oka = loadSlot("cfgA", a, ra);
  bool okb = loadSlot("cfgB", b, rb);

  if (oka || okb) {
    if (oka && (!okb || ra >= rb)) {
      g = a; gRevision = ra; gActiveSlot = 0;
    } else {
      g = b; gRevision = rb; gActiveSlot = 1;
    }
    clampValues(g);
    gSource = Source::Record;
    gSavedCrc = recordCrc(g);
    gSavedValid = true;
    gLegacyBackup = (prefs.getUShort("cfgv", 0) == LEGACY_VERSION);
    LOGF("[cfg] registro rev %u (%c)\n", (unsigned)gRevision, gActiveSlot == 0 ? 'A' : 'B');
    unlock();
    return;
  }

  bool found = false;
  bool known = readLegacy(g, found);
  if (!known) {
    defaults();
    gSource = Source::Unknown;
    gLegacyBackup = (prefs.getUShort("cfgv", 0) != 0);
    LOGL("[cfg] configuracion desconocida: defaults en RAM, NVS intacta");
    unlock();
    return;
  }

  if (!found) defaults();
  clampValues(g);
  gRevision   = 0;
  gActiveSlot = -1;
  bool ok = saveLocked();
  gSource = found ? Source::Legacy : Source::Defaults;
  gLegacyBackup = found;
  if (!found) printProvisioning();
  LOGF("[cfg] %s rev %u: %s\n", found ? "migracion" : "inicializacion",
       (unsigned)gRevision, ok ? "OK" : "FALLIDA");
  unlock();
}

Data& get() { return g; }

bool save() {
  lock();
  bool ok = saveLocked();
  unlock();
  return ok;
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
  lock();
  if (!prefs.clear()) {
    LOGL("[cfg] no se pudo borrar la NVS");
  }
  defaults();
  gRevision   = 0;
  gActiveSlot = -1;
  gSavedValid = false;
  gLegacyBackup = false;
  saveLocked();
  printProvisioning();
  unlock();
  delay(100);
  ESP.restart();
}

const char* versionTag() { return "v2"; }
uint16_t boots() { return gBoots; }
uint32_t revision() { return gRevision; }
bool dirty() { return gDirty; }
bool storageOk() { return gStorageOk; }

const char* sourceName() {
  switch (gSource) {
    case Source::Record:  return "record";
    case Source::Legacy:  return "legacy";
    case Source::Defaults: return "defaults";
    default:              return "unknown";
  }
}

bool legacyBackup() { return gLegacyBackup; }

bool replace(const Data& d) {
  lock();
  if (memcmp(&g, &d, sizeof(Data)) == 0) {
    unlock();
    return true;
  }

  Data prev = g;
  uint32_t prevRev = gRevision;
  int prevSlot = gActiveSlot;

  g = d;
  bool ok = saveLocked();
  if (!ok) {
    g = prev;
    gRevision = prevRev;
    gActiveSlot = prevSlot;
  }
  unlock();
  return ok;
}

bool update(const std::function<bool(Data&)>& fn) {
  lock();
  Data prev = g;
  uint32_t prevRev = gRevision;
  int prevSlot = gActiveSlot;
  bool changed = fn(g);
  if (!changed) {
    unlock();
    return true;
  }
  bool ok = saveLocked();
  if (!ok) {
    g = prev;
    gRevision = prevRev;
    gActiveSlot = prevSlot;
  }
  unlock();
  return ok;
}

bool snapshot(Data& out) {
  lock();
  out = g;
  unlock();
  return true;
}

bool setString(const char* key, const char* value) {
  lock();
  bool ok = setString(g, key, value);
  if (ok) markDirty();
  unlock();
  return ok;
}

bool setRoi(int x, int y, int w, int h) {
  lock();
  bool ok = setRoi(g, x, y, w, h);
  if (ok) markDirty();
  unlock();
  return ok;
}

bool applyVar(const char* var, int value) {
  lock();
  bool ok = applyVar(g, var, value);
  if (ok) markDirty();
  unlock();
  return ok;
}

}  // namespace cfg
