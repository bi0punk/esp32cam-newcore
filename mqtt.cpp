#include "mqtt.h"
#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"
#include "frame_hub.h"
#include "motion.h"
#include "led.h"
#include "net_wifi.h"
#include "log.h"

#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>

namespace mqtt {

static WiFiClient   gNet;
static PubSubClient gClient(gNet);

static char     gClientId[32];
static char     gTopicAvail[64];
static char     gTopicState[64];
static char     gTopicCmd[64];
static char     gTopicSnap[64];
static char     gTopicEvent[64];
static char     gTopicMotion[64];
static char     gError[64] = "";
static uint32_t gLastTry = 0;
static uint32_t gLastState = 0;
static uint32_t gLastSnap = 0;
static uint32_t gRebootAt = 0;
static bool     gWasEnabled = false;
static volatile bool    gPendingEvent = false;
static volatile bool    gPendingSnap  = false;
static volatile uint8_t gEventRatio   = 0;

static constexpr uint16_t MQTT_BUF = 32768;
static constexpr uint32_t RECONNECT_MS = 5000;
static constexpr uint32_t STATE_MS = 10000;

static void buildTopics() {
  cfg::Data& c = cfg::get();
  snprintf(gTopicAvail, sizeof(gTopicAvail), "%s/availability", c.mqttBase);
  snprintf(gTopicState, sizeof(gTopicState), "%s/state", c.mqttBase);
  snprintf(gTopicCmd,   sizeof(gTopicCmd),   "%s/cmd", c.mqttBase);
  snprintf(gTopicSnap,  sizeof(gTopicSnap),  "%s/snapshot", c.mqttBase);
  snprintf(gTopicEvent, sizeof(gTopicEvent), "%s/event", c.mqttBase);
  snprintf(gTopicMotion,sizeof(gTopicMotion),"%s/motion", c.mqttBase);
}

static void addDevice(JsonDocument& d) {
  cfg::Data& c = cfg::get();
  JsonObject dev = d["device"].to<JsonObject>();
  JsonArray ids = dev["identifiers"].to<JsonArray>();
  ids.add(gClientId);
  dev["name"] = c.mqttDevName;
  dev["manufacturer"] = "DIY";
  dev["model"] = FW_BOARD;
  dev["sw_version"] = FW_VERSION;
  dev["configuration_url"] = String("http://") + net::ip().toString() + "/";

  d["availability_topic"] = gTopicAvail;
  d["payload_available"] = "online";
  d["payload_not_available"] = "offline";

  JsonObject origin = d["origin"].to<JsonObject>();
  origin["name"] = "esp32cam-newcore";
  origin["sw_version"] = FW_VERSION;
}

static void publishEntity(const char* component, const char* object, JsonDocument& d) {
  cfg::Data& c = cfg::get();
  char topic[128];
  snprintf(topic, sizeof(topic), "%s/%s/%s/%s/config",
           c.mqttDiscPrefix, component, c.mqttBase, object);
  String payload;
  serializeJson(d, payload);
  gClient.publish(topic, payload.c_str(), true);
}

static void publishDiscovery() {
  cfg::Data& c = cfg::get();
  if (!c.mqttDisc) return;

  // Limpieza de topics retenidos de versiones de desarrollo.
  char legacy[128];
  snprintf(legacy, sizeof(legacy), "%s/number/%s/fps/config", c.mqttDiscPrefix, c.mqttBase);
  gClient.publish(legacy, "", true);

  // --- sensores ---
  struct SensorDef { const char* obj; const char* name; const char* tpl; const char* unit;
                     const char* devClass; const char* icon; };
  SensorDef sensors[] = {
    {"rssi",    "RSSI",    "rssi",    "dBm", "signal_strength", nullptr},
    {"fps",     "FPS real","fps",     "fps", nullptr,           "mdi:speedometer"},
    {"heap",    "Heap",    "heap",    "B",   nullptr,           "mdi:memory"},
    {"uptime",  "Uptime",  "uptime",  "s",   "duration",        nullptr},
    {"clients", "Clientes","clients", nullptr, nullptr,         "mdi:account-group"},
    {"drops",   "Drops",   "drops",   nullptr, nullptr,         "mdi:call-missed"},
  };
  for (auto& s : sensors) {
    JsonDocument d;
    d["name"] = s.name;
    char uid[64];
    snprintf(uid, sizeof(uid), "%s_%s", c.mqttBase, s.obj);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicState;
    char tpl[64];
    snprintf(tpl, sizeof(tpl), "{{value_json.%s}}", s.tpl);
    d["value_template"] = tpl;
    if (s.unit) d["unit_of_measurement"] = s.unit;
    if (s.devClass) d["device_class"] = s.devClass;
    if (s.icon) d["icon"] = s.icon;
    if (strcmp(s.obj, "rssi") == 0 || strcmp(s.obj, "heap") == 0 ||
        strcmp(s.obj, "fps") == 0) {
      d["state_class"] = "measurement";
    }
    if (!strcmp(s.obj, "uptime") || !strcmp(s.obj, "heap")) {
      d["entity_category"] = "diagnostic";
    }
    addDevice(d);
    publishEntity("sensor", s.obj, d);
  }

  // --- binario: cámara ok ---
  {
    JsonDocument d;
    d["name"] = "Cámara";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_camera", c.mqttBase);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicState;
    d["value_template"] = "{{value_json.camera}}";
    d["device_class"] = "connectivity";
    d["entity_category"] = "diagnostic";
    addDevice(d);
    publishEntity("binary_sensor", "camera", d);
  }

  // --- binario: movimiento ---
  {
    JsonDocument d;
    d["name"] = "Movimiento";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_motion", c.mqttBase);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicMotion;
    d["payload_on"] = "ON";
    d["payload_off"] = "OFF";
    d["off_delay"] = 10;
    d["device_class"] = "motion";
    d["icon"] = "mdi:motion-sensor";
    addDevice(d);
    publishEntity("binary_sensor", "motion", d);
  }

  // --- sensor: eventos de movimiento ---
  {
    JsonDocument d;
    d["name"] = "Eventos";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_events", c.mqttBase);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicState;
    d["value_template"] = "{{value_json.motion_events}}";
    d["icon"] = "mdi:counter";
    d["entity_category"] = "diagnostic";
    addDevice(d);
    publishEntity("sensor", "events", d);
  }

  // --- switch LED ---
  {
    JsonDocument d;
    d["name"] = "LED";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_led", c.mqttBase);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicState;
    d["value_template"] = "{{value_json.led}}";
    d["command_topic"] = gTopicCmd;
    d["payload_on"] = "{\"led\":true}";
    d["payload_off"] = "{\"led\":false}";
    d["icon"] = "mdi:flash";
    addDevice(d);
    publishEntity("switch", "led", d);
  }

  // --- select resolución ---
  {
    JsonDocument d;
    d["name"] = "Resolución";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_resolution", c.mqttBase);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicState;
    d["value_template"] = "{{value_json.framesize}}";
    d["command_topic"] = gTopicCmd;
    d["command_template"] = "{\"resolution\": {{value}}}";
    d["icon"] = "mdi:image-size-select-large";
    JsonArray o = d["options"].to<JsonArray>();
    for (int i = 0; i <= 13; i++) o.add(String(i));
    addDevice(d);
    publishEntity("select", "resolution", d);
  }

  // --- number calidad y fps ---
  {
    JsonDocument d;
    d["name"] = "Calidad JPEG";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_quality", c.mqttBase);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicState;
    d["value_template"] = "{{value_json.quality}}";
    d["command_topic"] = gTopicCmd;
    d["command_template"] = "{\"quality\": {{value}}}";
    d["min"] = 4; d["max"] = 40; d["step"] = 1;
    d["icon"] = "mdi:image-filter-hdr";
    addDevice(d);
    publishEntity("number", "quality", d);
  }
  {
    JsonDocument d;
    d["name"] = "FPS objetivo";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_fps_target", c.mqttBase);
    d["unique_id"] = uid;
    d["state_topic"] = gTopicState;
    d["value_template"] = "{{value_json.fps_target}}";
    d["command_topic"] = gTopicCmd;
    d["command_template"] = "{\"fps\": {{value}}}";
    d["min"] = 1; d["max"] = 25; d["step"] = 1;
    d["icon"] = "mdi:speedometer";
    addDevice(d);
    publishEntity("number", "fps_target", d);
  }

  // --- botones ---
  {
    JsonDocument d;
    d["name"] = "Captura";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_snapshot", c.mqttBase);
    d["unique_id"] = uid;
    d["command_topic"] = gTopicCmd;
    d["payload_press"] = "{\"snapshot\":true}";
    d["icon"] = "mdi:camera";
    addDevice(d);
    publishEntity("button", "snapshot", d);
  }
  {
    JsonDocument d;
    d["name"] = "Reiniciar";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_reboot", c.mqttBase);
    d["unique_id"] = uid;
    d["command_topic"] = gTopicCmd;
    d["payload_press"] = "{\"reboot\":true}";
    d["icon"] = "mdi:restart";
    d["entity_category"] = "config";
    addDevice(d);
    publishEntity("button", "reboot", d);
  }

  // --- cámara (snapshot) ---
  {
    JsonDocument d;
    d["name"] = "Cámara";
    char uid[64]; snprintf(uid, sizeof(uid), "%s_snapshot_cam", c.mqttBase);
    d["unique_id"] = uid;
    d["topic"] = gTopicSnap;
    d["icon"] = "mdi:cctv";
    addDevice(d);
    publishEntity("camera", "snapshot", d);
  }

  LOGF("[mqtt] descubrimiento publicado");
}

static void onMessage(char* topic, uint8_t* payload, unsigned int len) {
  if (strcmp(topic, gTopicCmd) != 0) return;

  JsonDocument d;
  DeserializationError err = deserializeJson(d, payload, len);
  if (err) {
    LOGF("[mqtt] comando invalido");
    return;
  }

  cfg::Data& c = cfg::get();

  if (d["led"].is<bool>()) {
    bool on = d["led"].as<bool>();
    if (on && c.ledIntensity == 0) {
      c.ledIntensity = 200;
    }
    cfg::applyVar("led_enabled", on ? 1 : 0);
    led::setIntensity(c.ledIntensity);
    led::setEnabled(on);
    cfg::markDirty();
    LOGF("[mqtt] led=%d", on);
  }

  int res = d["resolution"] | -999;
  if (res != -999) {
    if (cfg::applyVar("framesize", res)) {
      camera::applyConfig();
      hub::invalidateSnapshot();
      cfg::markDirty();
      LOGF("[mqtt] resolucion=%d", res);
    }
  }

  int q = d["quality"] | -999;
  if (q != -999 && cfg::applyVar("quality", q)) {
    camera::applyConfig();
    hub::invalidateSnapshot();
    cfg::markDirty();
    LOGF("[mqtt] calidad=%d", q);
  }

  int f = d["fps"] | -999;
  if (f != -999 && cfg::applyVar("fps", f)) {
    cfg::markDirty();
    LOGF("[mqtt] fps=%d", f);
  }

  if (d["snapshot"].is<bool>() && d["snapshot"].as<bool>()) {
    publishSnapshot();
  }

  if (d["reboot"].is<bool>() && d["reboot"].as<bool>()) {
    gRebootAt = millis() + 500;
  }

  if (d["state"].is<bool>() && d["state"].as<bool>()) {
    publishState();
  }
}

void publishState() {
  if (!gClient.connected()) return;

  cfg::Data& c = cfg::get();
  hub::Stats h = hub::stats();

  JsonDocument d;
  d["ip"]         = net::ip().toString();
  d["rssi"]       = net::rssi();
  d["heap"]       = ESP.getFreeHeap();
  d["psram"]      = ESP.getFreePsram();
  d["uptime"]     = millis() / 1000;
  d["fps"]        = h.fps;
  d["clients"]    = h.clients;
  d["drops"]      = h.drops;
  d["framesize"]  = c.framesize;
  d["quality"]    = c.quality;
  d["fps_target"] = c.fps;
  d["led"]        = led::isOn() ? "ON" : "OFF";
  d["camera"]     = camera::ready() ? "ON" : "OFF";
  d["motion_events"] = motion::state().events;
  d["fw"]         = FW_VERSION;

  String out;
  serializeJson(d, out);
  gClient.publish(gTopicState, out.c_str(), true);
  gLastState = millis();
}

void publishSnapshot() {
  if (!gClient.connected()) return;

  const uint8_t* data = nullptr;
  size_t len = 0;
  bool fromHub = false;

  if (hub::takeLatest(50, 1500)) {
    data = hub::data(hub::SNAPSHOT_ID);
    len  = hub::size(hub::SNAPSHOT_ID);
    fromHub = true;
  } else {
    camera_fb_t* fb = camera::acquire();
    if (!fb) return;
    data = fb->buf;
    len  = fb->len;
    if (len > MQTT_BUF - 128) {
      LOGF("[mqtt] snapshot demasiado grande (%u)", (unsigned)len);
      camera::release(fb);
      return;
    }
    bool ok = gClient.publish(gTopicSnap, data, len, false);
    camera::release(fb);
    if (!ok) LOGF("[mqtt] fallo publicando snapshot");
    return;
  }

  if (len <= MQTT_BUF - 128) {
    if (!gClient.publish(gTopicSnap, data, len, false)) {
      LOGF("[mqtt] fallo publicando snapshot");
    }
  } else {
    LOGF("[mqtt] snapshot demasiado grande (%u)", (unsigned)len);
  }
  if (fromHub) hub::release(hub::SNAPSHOT_ID);
}

static bool tryConnect() {
  cfg::Data& c = cfg::get();
  gClient.setServer(c.mqttHost, c.mqttPort);
  gClient.setKeepAlive(30);

  const char* user = c.mqttUser[0] ? c.mqttUser : nullptr;
  const char* pass = c.mqttPass[0] ? c.mqttPass : nullptr;

  bool ok = gClient.connect(gClientId, user, pass,
                            gTopicAvail, 0, true, "offline");
  if (!ok) {
    snprintf(gError, sizeof(gError), "connect fallo (estado %d)", gClient.state());
    return false;
  }

  gClient.publish(gTopicAvail, "online", true);
  gClient.subscribe(gTopicCmd, 0);
  gError[0] = '\0';
  LOGF("[mqtt] conectado a %s:%u", c.mqttHost, c.mqttPort);

  publishDiscovery();
  publishState();
  gLastSnap = millis();
  return true;
}

void begin() {
  uint32_t mac = (uint32_t)ESP.getEfuseMac();
  snprintf(gClientId, sizeof(gClientId), "esp32cam-%06X", (unsigned)(mac & 0xFFFFFF));

  buildTopics();
  if (!gClient.setBufferSize(MQTT_BUF)) {
    LOGF("[mqtt] no se pudo reservar el buffer de %u bytes", (unsigned)MQTT_BUF);
  }
  gClient.setCallback(onMessage);
  LOGF("[mqtt] cliente %s, buffer %u", gClientId, (unsigned)MQTT_BUF);
  gWasEnabled = cfg::get().mqttEnabled;
}

void restart() {
  if (gClient.connected()) {
    gClient.publish(gTopicAvail, "offline", true);
    gClient.disconnect();
  }
  gLastTry = 0;
  gLastState = 0;
  gLastSnap = 0;
  buildTopics();
  gError[0] = '\0';
  LOGF("[mqtt] reiniciado por cambio de configuración");
}

void loop() {
  cfg::Data& c = cfg::get();

  if (!c.mqttEnabled) {
    if (gWasEnabled && gClient.connected()) {
      gClient.publish(gTopicAvail, "offline", true);
      gClient.disconnect();
    }
    gWasEnabled = false;
    return;
  }
  gWasEnabled = true;

  if (!net::connected()) return;

  if (!gClient.connected()) {
    if (millis() - gLastTry < RECONNECT_MS) return;
    gLastTry = millis();
    buildTopics();
    tryConnect();
    return;
  }

  gClient.loop();

  if (gPendingEvent) {
    gPendingEvent = false;
    JsonDocument ev;
    ev["motion"] = true;
    ev["ratio"]  = gEventRatio;
    ev["ts"]     = millis() / 1000;
    String out;
    serializeJson(ev, out);
    gClient.publish(gTopicEvent, out.c_str(), false);
    gClient.publish(gTopicMotion, "ON", false);
    LOGF("[mqtt] evento publicado (%u%%)", gEventRatio);
  }

  if (gPendingSnap) {
    gPendingSnap = false;
    publishSnapshot();
  }

  if (millis() - gLastState >= STATE_MS) {
    publishState();
  }

  if (c.mqttSnapInterval > 0 &&
      millis() - gLastSnap >= (uint32_t)c.mqttSnapInterval * 1000UL) {
    gLastSnap = millis();
    publishSnapshot();
  }

  if (gRebootAt && (int32_t)(millis() - gRebootAt) >= 0) {
    gRebootAt = 0;
    LOGF("[mqtt] reinicio solicitado");
    delay(100);
    ESP.restart();
  }
}

void requestEvent(uint8_t ratio) {
  gEventRatio = ratio;
  gPendingEvent = true;
}

void requestSnapshot() {
  gPendingSnap = true;
}

bool connected() { return gClient.connected(); }
bool enabled() { return cfg::get().mqttEnabled; }
const char* lastError() { return gError; }

}  // namespace mqtt
