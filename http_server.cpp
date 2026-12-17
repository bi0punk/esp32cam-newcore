#include "http_server.h"
#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"
#include "net_wifi.h"
#include "led.h"
#include "frame_hub.h"
#include "mqtt.h"
#include "motion.h"
#include "log.h"
#include "ui_index.h"

#include <ArduinoJson.h>
#include <esp_http_server.h>
#include <esp_system.h>
#include <esp_random.h>
#include <Update.h>
#include <sys/socket.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include <freertos/task.h>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <atomic>

namespace httpd {

static httpd_handle_t gApi = nullptr;
static httpd_handle_t gStream = nullptr;
static char gError[80] = "";
static volatile bool gStopping = false;
static volatile uint32_t gAuthGeneration = 0;
// Tareas asíncronas (stream/OTA) que aún usan su httpd_req_t. stop() espera a
// que lleguen a cero antes de liberar los servidores.
static std::atomic<int> gAsyncTasks{0};
static constexpr uint32_t ASYNC_STOP_TIMEOUT_MS = 8000;

enum class OtaState : uint8_t { Idle, Receiving, Verifying, Success, Error };
static volatile OtaState gOtaState = OtaState::Idle;
static volatile bool gOtaBusy = false;
static volatile uint32_t gOtaWritten = 0;
static volatile uint32_t gOtaTotal = 0;
static char gOtaError[64] = "";
static portMUX_TYPE gOtaMux = portMUX_INITIALIZER_UNLOCKED;

static const char* otaStateName(OtaState s) {
  switch (s) {
    case OtaState::Idle:      return "idle";
    case OtaState::Receiving: return "receiving";
    case OtaState::Verifying: return "verifying";
    case OtaState::Success:   return "success";
    default:                  return "error";
  }
}

static bool otaClaim() {
  portENTER_CRITICAL(&gOtaMux);
  bool ok = !gOtaBusy;
  if (ok) gOtaBusy = true;
  portEXIT_CRITICAL(&gOtaMux);
  return ok;
}

static void otaRelease() {
  portENTER_CRITICAL(&gOtaMux);
  gOtaBusy = false;
  portEXIT_CRITICAL(&gOtaMux);
}
static constexpr int      SESSION_MAX    = 4;
static constexpr uint32_t SESSION_TTL_S  = 12UL * 3600UL;

struct Session {
  char     token[33];
  uint32_t expires;   // millis
  bool     used;
};
static Session gSessions[SESSION_MAX];
static portMUX_TYPE gSessMux = portMUX_INITIALIZER_UNLOCKED;

// Limite de intentos fallidos de login (ventana deslizante simple, sin bloquear
// el servidor).
static portMUX_TYPE gLoginMux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t gLoginFails = 0;
static uint32_t gLoginWindow = 0;
static constexpr uint32_t LOGIN_WINDOW_MS = 60000;
static constexpr uint32_t LOGIN_MAX_FAILS = 10;

static const char* BOUNDARY = "123456789000000000000987654321";
static const char* STREAM_CT = "multipart/x-mixed-replace;boundary=123456789000000000000987654321";
static const char* STREAM_PART = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

// ---------------------------------------------------------------------------
// Utilidades
// ---------------------------------------------------------------------------
static int b64val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

static bool b64decode(const char* in, char* out, size_t outLen) {
  size_t o = 0;
  int val = 0, valb = -8;
  for (const char* p = in; *p; ++p) {
    if (*p == '=') break;
    int d = b64val(*p);
    if (d < 0) continue;
    val = (val << 6) + d;
    valb += 6;
    if (valb >= 0) {
      if (o + 1 >= outLen) return false;
      out[o++] = (char)((val >> valb) & 0xFF);
      valb -= 8;
    }
  }
  out[o] = '\0';
  return o > 0;
}

static bool checkBasic(httpd_req_t* req) {
  char hdr[160];
  if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) != ESP_OK) return false;
  if (strncmp(hdr, "Basic ", 6) != 0) return false;

  char cred[128];
  if (!b64decode(hdr + 6, cred, sizeof(cred))) return false;

  char* colon = strchr(cred, ':');
  if (!colon) return false;
  *colon = '\0';

  return !strcmp(cred, cfg::get().authUser) && !strcmp(colon + 1, cfg::get().authPass);
}

static bool getCookieSid(httpd_req_t* req, char* out, size_t n) {
  char hdr[256];
  if (httpd_req_get_hdr_value_str(req, "Cookie", hdr, sizeof(hdr)) != ESP_OK) return false;
  const char* p = strstr(hdr, "sid=");
  if (!p) return false;
  p += 4;
  size_t i = 0;
  while (*p && *p != ';' && i + 1 < n) out[i++] = *p++;
  out[i] = '\0';
  return i > 0;
}

static void makeToken(char* out, size_t n) {
  snprintf(out, n, "%08x%08x%08x%08x",
           (unsigned)esp_random(), (unsigned)esp_random(),
           (unsigned)esp_random(), (unsigned)esp_random());
}

static bool createSession(char* out, size_t n) {
  uint32_t now = millis() ? millis() : 1;
  portENTER_CRITICAL(&gSessMux);
  int slot = -1, oldestIdx = 0;
  uint32_t oldest = 0xFFFFFFFF;
  for (int i = 0; i < SESSION_MAX; i++) {
    if (gSessions[i].used && (int32_t)(gSessions[i].expires - now) <= 0) {
      gSessions[i].used = false;
    }
    if (!gSessions[i].used) { slot = i; break; }
    if (gSessions[i].expires < oldest) { oldest = gSessions[i].expires; oldestIdx = i; }
  }
  if (slot < 0) slot = oldestIdx;
  makeToken(gSessions[slot].token, sizeof(gSessions[slot].token));
  gSessions[slot].expires = now + SESSION_TTL_S * 1000UL;
  gSessions[slot].used = true;
  snprintf(out, n, "%s", gSessions[slot].token);
  portEXIT_CRITICAL(&gSessMux);
  return true;
}

static bool sessionValid(const char* tok) {
  if (!tok || !*tok) return false;
  uint32_t now = millis() ? millis() : 1;
  bool ok = false;
  portENTER_CRITICAL(&gSessMux);
  for (int i = 0; i < SESSION_MAX; i++) {
    if (gSessions[i].used && !strcmp(gSessions[i].token, tok)) {
      if ((int32_t)(gSessions[i].expires - now) > 0) ok = true;
      else gSessions[i].used = false;
      break;
    }
  }
  portEXIT_CRITICAL(&gSessMux);
  return ok;
}

static void dropSession(const char* tok) {
  if (!tok || !*tok) return;
  portENTER_CRITICAL(&gSessMux);
  for (int i = 0; i < SESSION_MAX; i++) {
    if (gSessions[i].used && !strcmp(gSessions[i].token, tok)) {
      gSessions[i].used = false;
      break;
    }
  }
  portEXIT_CRITICAL(&gSessMux);
}

static void dropAllSessions() {
  portENTER_CRITICAL(&gSessMux);
  for (int i = 0; i < SESSION_MAX; i++) gSessions[i].used = false;
  portEXIT_CRITICAL(&gSessMux);
}

static bool checkCookie(httpd_req_t* req) {
  char sid[40];
  return getCookieSid(req, sid, sizeof(sid)) && sessionValid(sid);
}

// httpd_resp_set_hdr no copia el valor: el buffer debe seguir vivo hasta el
// envío. Se usa un buffer estable por slot de sesión.
static char gCookieBufs[SESSION_MAX][160];
static char gCookieClear[96];

static int findSessionSlot(const char* tok) {
  int slot = -1;
  portENTER_CRITICAL(&gSessMux);
  for (int i = 0; i < SESSION_MAX; i++) {
    if (gSessions[i].used && !strcmp(gSessions[i].token, tok)) {
      slot = i;
      break;
    }
  }
  portEXIT_CRITICAL(&gSessMux);
  return slot;
}

static void setSessionCookie(httpd_req_t* req, const char* token, uint32_t maxAge) {
  char* buf;
  size_t cap;
  if (token && *token) {
    int slot = findSessionSlot(token);
    if (slot < 0) slot = 0;
    buf = gCookieBufs[slot];
    cap = sizeof(gCookieBufs[slot]);
  } else {
    buf = gCookieClear;
    cap = sizeof(gCookieClear);
  }
  snprintf(buf, cap,
           "sid=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%u", token, maxAge);
  httpd_resp_set_hdr(req, "Set-Cookie", buf);
}

static bool authorized(httpd_req_t* req) {
  if (checkCookie(req)) return true;
  // Basic se mantiene para scripts; no crea sesión ni cookie.
  return checkBasic(req);
}

static esp_err_t deny(httpd_req_t* req) {
  httpd_resp_set_status(req, "401 Unauthorized");
  httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"ESP32-CAM\"");
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, "{\"error\":\"unauthorized\"}", 24);
}

static esp_err_t sendJson(httpd_req_t* req, JsonDocument& doc, int code = 200) {
  String out;
  serializeJson(doc, out);
  const char* st = "500 Internal Server Error";
  if (code == 200) st = "200 OK";
  else if (code == 400) st = "400 Bad Request";
  else if (code == 401) st = "401 Unauthorized";
  else if (code == 429) st = "429 Too Many Requests";
  else if (code == 503) st = "503 Service Unavailable";
  httpd_resp_set_status(req, st);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, out.c_str(), out.length());
}

static esp_err_t badRequest(httpd_req_t* req, const char* msg) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  return sendJson(req, d, 400);
}

static esp_err_t badField(httpd_req_t* req, const char* field, const char* msg) {
  JsonDocument d;
  d["ok"] = false;
  d["error"] = msg;
  if (field && *field) d["field"] = field;
  return sendJson(req, d, 400);
}

// Lee el cuerpo completo de la petición (máx. MAX_BODY_LEN).
static char* readBody(httpd_req_t* req, int* outLen) {
  int total = req->content_len;
  if (total <= 0 || total > MAX_BODY_LEN) return nullptr;

  char* buf = (char*)malloc(total + 1);
  if (!buf) return nullptr;

  int received = 0;
  while (received < total) {
    int r = httpd_req_recv(req, buf + received, total - received);
    if (r <= 0) {
      free(buf);
      return nullptr;
    }
    received += r;
  }
  buf[received] = '\0';
  *outLen = received;
  return buf;
}

// Acepta solo un entero decimal completo (sin prefijos, sufijos ni espacios).
static bool parseStrictInt(const char* s, int* out) {
  if (!s || !*s || !out) return false;
  const char* p = s;
  if (*p == '-') p++;
  if (!*p) return false;
  for (; *p; p++) {
    if (*p < '0' || *p > '9') return false;
  }

  errno = 0;
  char* end = nullptr;
  long v = strtol(s, &end, 10);
  if (errno != 0 || end == s || *end != '\0') return false;
  if (v < INT_MIN || v > INT_MAX) return false;
  *out = (int)v;
  return true;
}

// ---------------------------------------------------------------------------
// JSON de estado
// ---------------------------------------------------------------------------
static void fillCameraStatus(JsonObject o) {
  cfg::Data c;
  cfg::snapshot(c);
  camera::Status cs = camera::status();

  o["ready"]    = cs.ready;
  o["state"]    = camera::stateName(cs.state);
  o["pid"]      = cs.pid;
  o["frames"]   = cs.frames;
  o["failures"] = cs.failures;
  o["error"]    = cs.error;
  o["generation"]    = cs.generation;
  o["next_retry_ms"] = cs.nextRetryInMs;
  o["psram"]         = cs.psram;
  o["fb_count"]      = cs.fbCount;
  o["framesize_effective"] = cs.framesize;
  o["quality_effective"]   = cs.quality;

  o["framesize"]  = c.framesize;
  o["quality"]    = c.quality;
  o["brightness"] = c.brightness;
  o["contrast"]   = c.contrast;
  o["saturation"] = c.saturation;
  o["hmirror"]    = c.hmirror;
  o["vflip"]      = c.vflip;
  o["led_intensity"] = c.ledIntensity;
  o["led_enabled"]   = c.ledEnabled;
  o["led_on"]        = led::isOn();

  auto& st = cs.sensor;
  o["special_effect"] = st.special_effect;
  o["wb_mode"]        = st.wb_mode;
  o["awb"]            = st.awb;
  o["awb_gain"]       = st.awb_gain;
  o["aec"]            = st.aec;
  o["aec2"]           = st.aec2;
  o["ae_level"]       = st.ae_level;
  o["aec_value"]      = st.aec_value;
  o["agc"]            = st.agc;
  o["agc_gain"]       = st.agc_gain;
  o["gainceiling"]    = st.gainceiling;
  o["bpc"]            = st.bpc;
  o["wpc"]            = st.wpc;
  o["raw_gma"]        = st.raw_gma;
  o["lenc"]           = st.lenc;
  o["dcw"]            = st.dcw;
  o["colorbar"]       = st.colorbar;
}

static const char* resetReasonStr(int r) {
  switch (r) {
    case 0:  return "desconocido";
    case 1:  return "poweron";
    case 2:  return "externo";
    case 3:  return "software";
    case 4:  return "panic";
    case 5:  return "int_wdt";
    case 6:  return "task_wdt";
    case 7:  return "wdt";
    case 8:  return "deepsleep";
    case 9:  return "brownout";
    case 10: return "sdio";
    default: return "otro";
  }
}

static void addSystemStatus(JsonDocument& d) {
  cfg::Data c;
  cfg::snapshot(c);
  d["fw"]      = FW_VERSION;
  d["board"]   = FW_BOARD;
  d["build"]   = __DATE__ " " __TIME__;
  d["uptime"]  = millis() / 1000;
  d["heap"]    = ESP.getFreeHeap();
  d["psram"]   = ESP.getFreePsram();
  d["rssi"]    = net::rssi();
  d["phy"]     = net::phy();
  d["channel"] = net::channel();
  d["ip"]      = net::ip().toString();
  d["hostname"] = c.hostname;
  d["net"]     = net::stateName();
  d["retries"] = net::retries();
  d["clients"] = led::streamClients();
  d["reset"]     = (int)esp_reset_reason();
  d["reset_str"] = resetReasonStr((int)esp_reset_reason());
  d["boots"]     = cfg::boots();
  d["heap_min"]  = ESP.getMinFreeHeap();
  d["heap_max_alloc"] = ESP.getMaxAllocHeap();

  motion::State ms = motion::state();
  JsonObject mo = d["motion"].to<JsonObject>();
  mo["enabled"]     = ms.enabled;
  mo["active"]      = ms.active;
  mo["events"]      = ms.events;
  mo["last_ms"]     = ms.lastEventMs;
  mo["ratio"]       = ms.ratio;
  mo["sensitivity"] = c.motionSensitivity;
  mo["cooldown"]    = c.motionCooldown;
  mo["roi_x"]       = c.motionRoiX;
  mo["roi_y"]       = c.motionRoiY;
  mo["roi_w"]       = c.motionRoiW;
  mo["roi_h"]       = c.motionRoiH;

  mqtt::Stats mq = mqtt::stats();
  JsonObject m = d["mqtt"].to<JsonObject>();
  m["enabled"]   = mq.enabled;
  m["running"]   = mq.running;
  m["connected"] = mq.connected;
  m["host"]      = c.mqttHost;
  m["port"]      = c.mqttPort;
  m["base"]      = c.mqttBase;
  m["client_id"] = mqtt::clientId();
  m["boot_id"]   = mq.bootId;
  m["event_seq"] = mq.eventSeq;
  m["queued"]    = mq.queued;
  m["dropped"]   = mq.dropped;
  m["error"]     = mq.error;

  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  JsonObject ota = d["ota"].to<JsonObject>();
  ota["max"]     = next ? next->size : 0;
  ota["sketch"]  = ESP.getSketchSize();
  ota["free"]    = ESP.getFreeSketchSpace();
  ota["running"] = run ? run->label : "?";
  ota["next"]    = next ? next->label : "?";
  ota["state"]   = otaStateName(gOtaState);
  ota["busy"]    = gOtaBusy;
  ota["written"] = gOtaWritten;
  ota["total"]   = gOtaTotal;
  ota["error"]   = gOtaError;
}

static void addConfigJson(JsonDocument& d) {
  JsonObject o = d["config"].to<JsonObject>();
  cfg::Data c;
  cfg::snapshot(c);
  o["ssid"]     = c.ssid;
  o["hostname"] = c.hostname;
  o["authUser"] = c.authUser;
  o["framesize"] = c.framesize;
  o["quality"]   = c.quality;
  o["fps"]       = c.fps;
  o["brightness"] = c.brightness;
  o["contrast"]   = c.contrast;
  o["saturation"] = c.saturation;
  o["hmirror"]    = c.hmirror;
  o["vflip"]      = c.vflip;
  o["led_intensity"] = c.ledIntensity;
  o["led_enabled"]   = c.ledEnabled;
  o["led_on"]        = led::isOn();
  o["otaArduino"]    = c.otaArduino;
  o["mqttEnabled"]   = c.mqttEnabled;
  o["mqttHost"]      = c.mqttHost;
  o["mqttPort"]      = c.mqttPort;
  o["mqttUser"]      = c.mqttUser;
  o["mqttBase"]      = c.mqttBase;
  o["mqttDisc"]      = c.mqttDisc;
  o["mqttDiscPrefix"] = c.mqttDiscPrefix;
  o["mqttDevName"]   = c.mqttDevName;
  o["mqttSnapInterval"] = c.mqttSnapInterval;
  o["motionEnabled"]    = c.motionEnabled;
  o["motionSensitivity"] = c.motionSensitivity;
  o["motionCooldown"]   = c.motionCooldown;
  o["motionRoiX"]       = c.motionRoiX;
  o["motionRoiY"]       = c.motionRoiY;
  o["motionRoiW"]       = c.motionRoiW;
  o["motionRoiH"]       = c.motionRoiH;
  o["config_revision"]  = cfg::revision();
  o["persisted"]        = !cfg::dirty();
  o["storage_ok"]       = cfg::storageOk();
  o["config_source"]    = cfg::sourceName();
  o["legacy_backup"]    = cfg::legacyBackup();
}

// ---------------------------------------------------------------------------
// Handlers
// ---------------------------------------------------------------------------
static esp_err_t apiLogin(httpd_req_t* req) {
  uint32_t now = millis();
  uint32_t fails = 0;
  portENTER_CRITICAL(&gLoginMux);
  if (now - gLoginWindow > LOGIN_WINDOW_MS) {
    gLoginWindow = now;
    gLoginFails = 0;
  }
  fails = gLoginFails;
  portEXIT_CRITICAL(&gLoginMux);
  if (fails >= LOGIN_MAX_FAILS) {
    httpd_resp_set_hdr(req, "Retry-After", "60");
    JsonDocument r;
    r["ok"] = false;
    r["error"] = "demasiados intentos; espera un minuto";
    return sendJson(req, r, 429);
  }

  int len = 0;
  char* body = readBody(req, &len);
  if (!body) return badRequest(req, "body invalido");

  JsonDocument d;
  DeserializationError err = deserializeJson(d, body);
  free(body);
  if (err) return badRequest(req, "json invalido");

  const char* user = d["user"] | "";
  const char* pass = d["pass"] | "";

  if (strcmp(user, cfg::get().authUser) != 0 || strcmp(pass, cfg::get().authPass) != 0) {
    portENTER_CRITICAL(&gLoginMux);
    gLoginFails++;
    portEXIT_CRITICAL(&gLoginMux);
    JsonDocument r;
    r["ok"] = false;
    r["error"] = "credenciales invalidas";
    return sendJson(req, r, 401);
  }

  portENTER_CRITICAL(&gLoginMux);
  gLoginFails = 0;
  gLoginWindow = now;
  portEXIT_CRITICAL(&gLoginMux);

  char tok[33];
  createSession(tok, sizeof(tok));
  setSessionCookie(req, tok, SESSION_TTL_S);

  JsonDocument r;
  r["ok"] = true;
  r["user"] = cfg::get().authUser;
  r["expires"] = SESSION_TTL_S;
  return sendJson(req, r);
}

static esp_err_t apiLogout(httpd_req_t* req) {
  char sid[40];
  if (getCookieSid(req, sid, sizeof(sid))) dropSession(sid);
  setSessionCookie(req, "", 0);

  JsonDocument r;
  r["ok"] = true;
  return sendJson(req, r);
}

static esp_err_t indexHandler(httpd_req_t* req) {
  // Público: la propia página muestra el formulario de login si hace falta.
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
  httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
  httpd_resp_set_hdr(req, "Content-Security-Policy",
    "default-src 'self'; img-src 'self' http: data:; style-src 'unsafe-inline'; "
    "script-src 'unsafe-inline'; connect-src 'self'");
  return httpd_resp_send(req, UI_INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t statusHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  JsonDocument d;
  JsonObject o = d.to<JsonObject>();
  fillCameraStatus(o);
  addSystemStatus(d);
  return sendJson(req, d);
}

static esp_err_t apiStatusHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  JsonDocument d;
  d["ok"] = true;
  addSystemStatus(d);
  fillCameraStatus(d["camera"].to<JsonObject>());
  addConfigJson(d);

  hub::Stats st = hub::stats();
  JsonObject h = d["hub"].to<JsonObject>();
  h["fps"]       = st.fps;
  h["published"] = st.published;
  h["delivered"] = st.delivered;
  h["drops"]     = st.drops;
  h["age_ms"]    = st.snapshotAgeMs;
  h["clients"]   = st.clients;
  h["target"]    = cfg::get().fps;
  return sendJson(req, d);
}

static esp_err_t apiConfigGet(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  JsonDocument d;
  d["ok"] = true;
  addConfigJson(d);
  return sendJson(req, d);
}

// Si el sensor rechazo la resolucion y applyConfig restauro el perfil anterior,
// persiste el valor efectivo para que config y hardware coincidan.
static bool reconcileFramesize() {
  camera::Status cs = camera::status();
  if (!cs.ready) return true;
  bool changed = false;
  bool ok = cfg::update([&](cfg::Data& live) {
    if ((int)live.framesize == cs.framesize) return false;
    live.framesize = (uint8_t)cs.framesize;
    changed = true;
    return true;
  });
  if (changed) LOGF("[cfg] resolucion rechazada; persistida la efectiva %d", cs.framesize);
  return !changed && ok;
}

static esp_err_t apiConfigPost(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  int len = 0;
  char* body = readBody(req, &len);
  if (!body) return badRequest(req, "body invalido o demasiado grande");

  JsonDocument d;
  DeserializationError err = deserializeJson(d, body);
  free(body);
  if (err) return badRequest(req, "json invalido");

  if (!d.is<JsonObject>()) return badRequest(req, "se esperaba un objeto");

  // 1+2) Validar y publicar de forma atomica bajo el lock de configuracion:
  // si algo falla no cambian ni la RAM ni la NVS.
  bool valid = true;
  const char* errField = nullptr;
  const char* errMsg = nullptr;
  bool configTouched = false;
  bool reboot = false;
  bool mqttTouched = false;
  bool authTouched = false;

  bool persisted = cfg::update([&](cfg::Data& live) {
    cfg::Data candidate = live;
    bool touched = false;
    bool roiTouched = false;
    bool rb = false, mqtt = false, auth = false;
    int rx = candidate.motionRoiX, ry = candidate.motionRoiY;
    int rw = candidate.motionRoiW, rh = candidate.motionRoiH;

    for (JsonPair kv : d.as<JsonObject>()) {
      const char* key = kv.key().c_str();
      JsonVariant v = kv.value();

      if (strncmp(key, "motionRoi", 9) == 0) {
        if (!v.is<int>()) { valid = false; errField = key; errMsg = "se esperaba un entero"; return false; }
        int n = v.as<int>();
        if (!strcmp(key, "motionRoiX")) rx = n;
        else if (!strcmp(key, "motionRoiY")) ry = n;
        else if (!strcmp(key, "motionRoiW")) rw = n;
        else if (!strcmp(key, "motionRoiH")) rh = n;
        else { valid = false; errField = key; errMsg = "campo desconocido"; return false; }
        roiTouched = true;
        touched = true;
        continue;
      }

      if (v.is<const char*>()) {
        if (!cfg::setString(candidate, key, v.as<const char*>())) {
          valid = false; errField = key; errMsg = "valor fuera de rango"; return false;
        }
        if (!strcmp(key, "ssid") || !strcmp(key, "pass") || !strcmp(key, "hostname")) rb = true;
        if (!strcmp(key, "authUser") || !strcmp(key, "authPass")) auth = true;
        if (strncmp(key, "mqtt", 4) == 0) mqtt = true;
        touched = true;
        continue;
      }

      if (!v.is<int>()) { valid = false; errField = key; errMsg = "se esperaba un entero"; return false; }
      int n = v.as<int>();
      if (cfg::applyVar(candidate, key, n)) {
        if (strncmp(key, "mqtt", 4) == 0) mqtt = true;
        touched = true;
      } else if (!camera::isLiveVar(key)) {
        valid = false; errField = key; errMsg = "variable o valor no valido"; return false;
      }
    }

    if (roiTouched && !cfg::setRoi(candidate, rx, ry, rw, rh)) {
      valid = false; errField = "motionRoi"; errMsg = "ROI fuera de rango"; return false;
    }
    if (!touched) return false;

    live = candidate;
    configTouched = true;
    reboot = rb;
    mqttTouched = mqtt;
    authTouched = auth;
    return true;
  });

  if (!valid) return badField(req, errField, errMsg);

  if (configTouched && !persisted) {
    JsonDocument r;
    r["ok"] = false;
    r["error"] = "no se pudo persistir la configuracion";
    r["config_revision"] = cfg::revision();
    return sendJson(req, r, 500);
  }

  // 3) Aplicar efectos. Los ajustes "live" del sensor no se persisten.
  bool liveOk = true;
  for (JsonPair kv : d.as<JsonObject>()) {
    const char* key = kv.key().c_str();
    JsonVariant v = kv.value();
    if (v.is<int>() && camera::isLiveVar(key)) {
      if (!camera::applyLiveVar(key, v.as<int>())) liveOk = false;
    }
  }

  bool applied = true;
  if (configTouched) {
    applied = camera::applyConfig();
    hub::invalidateSnapshot();
    if (!reconcileFramesize()) applied = false;
    led::sync();
  }
  if (mqttTouched) mqtt::restart();
  if (authTouched) invalidateSessions();

  camera::Status cs = camera::status();
  JsonDocument r;
  r["ok"] = true;
  r["reboot_required"] = reboot;
  r["config_revision"] = cfg::revision();
  r["persisted"] = persisted;
  r["apply_status"] = (persisted && applied && liveOk) ? "applied" : "degraded";
  r["framesize_effective"] = cs.framesize;
  return sendJson(req, r);
}

static esp_err_t captureHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  // 1) Instantáneo del hub solo si el frame retenido es fresco.
  if (hub::activeClients() > 0 && hub::takeLatest(100, 1500)) {
    size_t len = hub::size(hub::SNAPSHOT_ID);
    const uint8_t* d = hub::data(hub::SNAPSHOT_ID);
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t res = httpd_resp_send(req, (const char*)d, len);
    if (res == ESP_OK) hub::markDelivered(hub::SNAPSHOT_ID);
    hub::release(hub::SNAPSHOT_ID);
    return res;
  }

  // 2) Sin frame fresco: captura directa con plazo del driver.
  camera_fb_t* fb = camera::acquire();
  if (!fb) {
    camera::Status cs = camera::status();
    JsonDocument d;
    d["ok"] = false;
    d["error"] = "camera no disponible";
    d["state"] = camera::stateName(cs.state);
    d["next_retry_ms"] = cs.nextRetryInMs;
    httpd_resp_set_hdr(req, "Retry-After", "2");
    return sendJson(req, d, 503);
  }

  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t res = httpd_resp_send(req, (const char*)fb->buf, fb->len);
  camera::release(fb);
  return res;
}

static esp_err_t controlHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  size_t qlen = httpd_req_get_url_query_len(req) + 1;
  if (qlen <= 1 || qlen > 128) return badRequest(req, "query invalida");

  char query[128];
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
    return badRequest(req, "query invalida");
  }

  char var[24], val[16];
  if (httpd_query_key_value(query, "var", var, sizeof(var)) != ESP_OK ||
      httpd_query_key_value(query, "val", val, sizeof(val)) != ESP_OK) {
    return badRequest(req, "faltan var o val");
  }

  int value = 0;
  if (!parseStrictInt(val, &value))
    return badRequest(req, "val no es un entero");

  bool applied = true;
  if (!cfg::applyVar(var, value)) {
    if (!camera::applyLiveVar(var, value)) {
      return badRequest(req, "variable o valor no valido");
    }
  } else {
    applied = camera::applyConfig();
    hub::invalidateSnapshot();
    if (!reconcileFramesize()) applied = false;
    led::sync();
    cfg::markDirty();
  }

  JsonDocument d;
  d["ok"] = true;
  d["var"] = var;
  d["val"] = value;
  d["apply_status"] = applied ? "applied" : "degraded";
  return sendJson(req, d);
}

static esp_err_t apiSnapshot(httpd_req_t* req) {
  return captureHandler(req);
}

static esp_err_t apiReboot(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  JsonDocument d;
  d["ok"] = true;
  d["msg"] = "reiniciando";
  esp_err_t res = sendJson(req, d);
  delay(200);
  ESP.restart();
  return res;
}

static esp_err_t apiFactoryReset(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  JsonDocument d;
  d["ok"] = true;
  d["msg"] = "reset de fabrica";
  esp_err_t res = sendJson(req, d);
  delay(200);
  cfg::factoryReset();
  return res;
}

struct OtaCtx {
  httpd_req_t* req;
  int total;
  const esp_partition_t* part;
  char expected[65];
};

static void otaFinish(OtaCtx* ctx, JsonDocument& d, int code, bool reboot) {
  sendJson(ctx->req, d, code);
  httpd_req_async_handler_complete(ctx->req);
  gAsyncTasks--;
  free(ctx);
  otaRelease();
  if (reboot) {
    delay(500);
    ESP.restart();
  }
  vTaskDelete(nullptr);
}

static void otaTask(void* arg) {
  OtaCtx* ctx = (OtaCtx*)arg;
  gOtaState = OtaState::Receiving;
  gOtaError[0] = '\0';
  gOtaWritten = 0;
  gOtaTotal = ctx->total;

  LOGF("[ota] recibiendo %d bytes en %s\n", ctx->total, ctx->part->label);
  if (!Update.begin(ctx->total)) {
    snprintf(gOtaError, sizeof(gOtaError), "%s", Update.errorString());
    gOtaState = OtaState::Error;
    JsonDocument d;
    d["ok"] = false;
    d["error"] = Update.errorString();
    otaFinish(ctx, d, 500, false);
    return;
  }

  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);

  uint8_t buf[1024];
  int written = 0;
  bool failed = false;

  while (written < ctx->total) {
    size_t want = (size_t)(ctx->total - written);
    if (want > sizeof(buf)) want = sizeof(buf);
    int r = httpd_req_recv(ctx->req, (char*)buf, want);
    if (r <= 0) { failed = true; break; }
    if (written == 0 && buf[0] != 0xE9) {
      snprintf(gOtaError, sizeof(gOtaError), "imagen no ESP32 (magic 0x%02x)", buf[0]);
      failed = true;
      break;
    }
    if (Update.write(buf, r) != (size_t)r) {
      snprintf(gOtaError, sizeof(gOtaError), "%s", Update.errorString());
      failed = true;
      break;
    }
    mbedtls_sha256_update(&sha, buf, r);
    written += r;
    gOtaWritten = written;
  }

  if (failed || written != ctx->total) {
    Update.abort();
    mbedtls_sha256_free(&sha);
    gOtaState = OtaState::Error;
    if (gOtaError[0] == '\0') snprintf(gOtaError, sizeof(gOtaError), "transferencia incompleta");
    JsonDocument d;
    d["ok"] = false;
    d["error"] = gOtaError;
    d["written"] = written;
    otaFinish(ctx, d, 500, false);
    return;
  }

  gOtaState = OtaState::Verifying;
  unsigned char digest[32];
  mbedtls_sha256_finish(&sha, digest);
  mbedtls_sha256_free(&sha);

  char hex[65];
  for (int i = 0; i < 32; i++) {
    snprintf(hex + i * 2, 3, "%02x", digest[i]);
  }

  if (ctx->expected[0] && strcasecmp(ctx->expected, hex) != 0) {
    Update.abort();
    snprintf(gOtaError, sizeof(gOtaError), "sha256 no coincide");
    gOtaState = OtaState::Error;
    JsonDocument d;
    d["ok"] = false;
    d["error"] = "sha256 no coincide";
    d["sha256"] = hex;
    otaFinish(ctx, d, 400, false);
    return;
  }

  if (!Update.end(true)) {
    snprintf(gOtaError, sizeof(gOtaError), "%s", Update.errorString());
    gOtaState = OtaState::Error;
    JsonDocument d;
    d["ok"] = false;
    d["error"] = Update.errorString();
    otaFinish(ctx, d, 500, false);
    return;
  }

  gOtaState = OtaState::Success;
  LOGF("[ota] firmware escrito (%d bytes) sha256=%s; reiniciando\n", written, hex);
  JsonDocument d;
  d["ok"] = true;
  d["written"] = written;
  d["sha256"] = hex;
  d["partition"] = ctx->part->label;
  d["msg"] = "actualizado, reiniciando";
  otaFinish(ctx, d, 200, true);
}

static esp_err_t apiOtaPost(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  const esp_partition_t* next = esp_ota_get_next_update_partition(nullptr);
  if (!next) {
    JsonDocument d;
    d["ok"] = false;
    d["error"] = "sin ranura OTA disponible";
    httpd_resp_set_hdr(req, "Retry-After", "5");
    return sendJson(req, d, 503);
  }

  int total = req->content_len;
  if (total <= 0) return badRequest(req, "content-length requerido");
  if ((size_t)total > next->size) {
    JsonDocument d;
    d["ok"] = false;
    d["error"] = "firmware supera la ranura OTA";
    d["max"] = next->size;
    return sendJson(req, d, 400);
  }

  if (!otaClaim()) {
    JsonDocument d;
    d["ok"] = false;
    d["error"] = "actualizacion en curso";
    httpd_resp_set_hdr(req, "Retry-After", "2");
    return sendJson(req, d, 503);
  }

  OtaCtx* ctx = (OtaCtx*)malloc(sizeof(OtaCtx));
  if (!ctx) {
    otaRelease();
    JsonDocument d;
    d["ok"] = false;
    d["error"] = "sin memoria para OTA";
    return sendJson(req, d, 500);
  }

  ctx->total = total;
  ctx->part = next;
  ctx->expected[0] = '\0';
  httpd_req_get_hdr_value_str(req, "X-Firmware-SHA256", ctx->expected, sizeof(ctx->expected));

  httpd_req_t* copy = nullptr;
  if (httpd_req_async_handler_begin(req, &copy) != ESP_OK || copy == nullptr) {
    free(ctx);
    otaRelease();
    return ESP_FAIL;
  }
  ctx->req = copy;

  gAsyncTasks++;
  if (xTaskCreatePinnedToCore(otaTask, "ota", 8192, ctx, 3, nullptr, 1) != pdPASS) {
    gAsyncTasks--;
    httpd_req_async_handler_complete(copy);
    free(ctx);
    otaRelease();
    return ESP_FAIL;
  }

  return ESP_OK;
}

static esp_err_t apiEvents(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  JsonDocument d;
  int total = motion::eventCount();
  d["count"] = total;
  JsonArray arr = d["events"].to<JsonArray>();
  motion::Event ev;
  for (int i = 0; i < total; i++) {
    if (motion::eventAt(i, ev)) {
      JsonObject o = arr.add<JsonObject>();
      o["ms"] = ev.ms;
      o["ratio"] = ev.ratio;
    }
  }
  return sendJson(req, d);
}

static esp_err_t apiMotionTest(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);
  motion::triggerTest();
  JsonDocument d;
  d["ok"] = true;
  d["msg"] = "evento de prueba";
  return sendJson(req, d);
}

static esp_err_t metricsHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  hub::Stats h = hub::stats();
  camera::Status cs = camera::status();
  mqtt::Stats mq = mqtt::stats();
  char buf[2304];
  int n = snprintf(buf, sizeof(buf),
    "# HELP esp32cam_uptime_seconds Tiempo desde el arranque\n"
    "# TYPE esp32cam_uptime_seconds gauge\n"
    "esp32cam_uptime_seconds %lu\n"
    "esp32cam_boot_count %u\n"
    "# HELP esp32cam_heap_free_bytes Heap libre\n"
    "# TYPE esp32cam_heap_free_bytes gauge\n"
    "esp32cam_heap_free_bytes %u\n"
    "esp32cam_heap_min_free_bytes %u\n"
    "esp32cam_psram_free_bytes %u\n"
    "esp32cam_rssi_dbm %d\n"
    "esp32cam_camera_ready %d\n"
    "esp32cam_camera_state_info{state=\"%s\"} 1\n"
    "esp32cam_camera_generation %lu\n"
    "esp32cam_camera_next_retry_ms %lu\n"
    "esp32cam_camera_frames_total %lu\n"
    "esp32cam_camera_failures %d\n"
    "esp32cam_ready %d\n"
    "esp32cam_heap_max_alloc_bytes %u\n"
    "esp32cam_stack_loop_free_words %u\n"
    "esp32cam_stack_hub_free_words %u\n"
    "esp32cam_stack_motion_free_words %u\n"
    "esp32cam_hub_fps %u\n"
    "esp32cam_hub_published_total %lu\n"
    "esp32cam_hub_delivered_total %lu\n"
    "esp32cam_hub_drops_total %lu\n"
    "esp32cam_hub_snapshot_age_ms %lu\n"
    "esp32cam_hub_clients %u\n"
    "esp32cam_stream_clients %d\n"
    "esp32cam_mqtt_running %d\n"
    "esp32cam_mqtt_connected %d\n"
    "esp32cam_mqtt_event_seq %lu\n"
    "esp32cam_mqtt_event_queued %lu\n"
    "esp32cam_mqtt_event_dropped_total %lu\n"
    "esp32cam_reset_reason %d\n",
    (unsigned long)(millis() / 1000), cfg::boots(),
    (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
    (unsigned)ESP.getFreePsram(), net::rssi(),
    cs.ready ? 1 : 0, camera::stateName(cs.state),
    (unsigned long)cs.generation, (unsigned long)cs.nextRetryInMs,
    (unsigned long)cs.frames, cs.failures,
    (cs.ready && hub::ready()) ? 1 : 0, (unsigned)ESP.getMaxAllocHeap(),
    (unsigned)uxTaskGetStackHighWaterMark(nullptr), (unsigned)h.stackHighWater,
    (unsigned)motion::stackHighWater(), h.fps, (unsigned long)h.published,
    (unsigned long)h.delivered, (unsigned long)h.drops,
    (unsigned long)h.snapshotAgeMs, h.clients,
    led::streamClients(), mq.running ? 1 : 0, mq.connected ? 1 : 0,
    (unsigned long)mq.eventSeq, (unsigned long)mq.queued,
    (unsigned long)mq.dropped, (int)esp_reset_reason());
  if (n < 0) n = 0;
  if (n >= (int)sizeof(buf)) {
    n = (int)sizeof(buf) - 1;
    buf[n] = '\0';
  }

  httpd_resp_set_type(req, "text/plain; version=0.0.4");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, buf, n);
}

static esp_err_t logsHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  int want = 50;
  size_t qlen = httpd_req_get_url_query_len(req) + 1;
  if (qlen > 1 && qlen < 64) {
    char q[64], v[8];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "lines", v, sizeof(v)) == ESP_OK) {
      int n = atoi(v);
      if (n > 0 && n <= LOG_LINES) want = n;
    }
  }

  int total = logbuf::count();
  int start = total > want ? total - want : 0;

  JsonDocument d;
  d["count"] = total;
  JsonArray arr = d["lines"].to<JsonArray>();
  char line[128];
  for (int i = start; i < total; i++) {
    if (logbuf::line(i, line, sizeof(line))) arr.add(line);
  }
  return sendJson(req, d);
}

static esp_err_t healthzHandler(httpd_req_t* req) {
  // Liveness: si el loop responde, el sistema está vivo. La capacidad de
  // captura se publica aparte y /readyz es el indicador de readiness.
  camera::Status cs = camera::status();
  JsonDocument d;
  d["status"] = "ok";
  d["uptime"] = millis() / 1000;
  d["camera"] = cs.ready;
  d["camera_state"] = camera::stateName(cs.state);
  d["next_retry_ms"] = cs.nextRetryInMs;
  return sendJson(req, d);
}

static esp_err_t readyzHandler(httpd_req_t* req) {
  camera::Status cs = camera::status();
  bool ok = cs.ready && hub::ready();
  JsonDocument d;
  d["ready"] = ok;
  d["camera"] = cs.ready;
  d["camera_state"] = camera::stateName(cs.state);
  d["hub"] = hub::ready();
  d["next_retry_ms"] = cs.nextRetryInMs;
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  if (!ok) {
    d["error"] = "no listo";
    httpd_resp_set_hdr(req, "Retry-After", "2");
  }
  return sendJson(req, d, ok ? 200 : 503);
}

static esp_err_t apiHealthHandler(httpd_req_t* req) {
  if (!authorized(req)) return deny(req);

  camera::Status cs = camera::status();
  hub::Stats h = hub::stats();

  JsonDocument d;
  d["ok"] = true;
  d["ready"] = cs.ready && hub::ready();
  fillCameraStatus(d["camera"].to<JsonObject>());

  JsonObject ho = d["hub"].to<JsonObject>();
  ho["ready"] = hub::ready();
  ho["fps"] = h.fps;
  ho["published"] = h.published;
  ho["delivered"] = h.delivered;
  ho["drops"] = h.drops;
  ho["clients"] = h.clients;
  ho["snapshot_age_ms"] = h.snapshotAgeMs;
  ho["stack_free_words"] = h.stackHighWater;

  JsonObject t = d["tasks"].to<JsonObject>();
  t["loop_stack_free_words"] = uxTaskGetStackHighWaterMark(nullptr);
  t["hub_stack_free_words"] = h.stackHighWater;
  t["motion_stack_free_words"] = motion::stackHighWater();

  JsonObject st = d["storage"].to<JsonObject>();
  st["ok"] = cfg::storageOk();
  st["revision"] = cfg::revision();
  st["source"] = cfg::sourceName();
  st["legacy_backup"] = cfg::legacyBackup();

  mqtt::Stats mq = mqtt::stats();
  JsonObject m = d["mqtt"].to<JsonObject>();
  m["enabled"] = mq.enabled;
  m["running"] = mq.running;
  m["connected"] = mq.connected;
  m["client_id"] = mqtt::clientId();
  m["base"] = cfg::get().mqttBase;
  m["queued"] = mq.queued;
  m["dropped"] = mq.dropped;
  m["optional"] = true;

  JsonObject n = d["net"].to<JsonObject>();
  n["connected"] = net::connected();
  n["state"] = net::stateName();
  n["ip"] = net::ip().toString();
  n["rssi"] = net::rssi();

  d["heap"]["free"] = ESP.getFreeHeap();
  d["heap"]["min"] = ESP.getMinFreeHeap();
  d["heap"]["max_alloc"] = ESP.getMaxAllocHeap();
  d["heap"]["psram"] = ESP.getFreePsram();

  return sendJson(req, d);
}

struct StreamCtx {
  httpd_req_t* req;
  int          id;
  uint32_t     authGen;
  char         sid[40];
  bool         viaCookie;
};

static void streamTask(void* arg) {
  StreamCtx* ctx = (StreamCtx*)arg;
  httpd_req_t* req = ctx->req;
  int id = ctx->id;

  char part[96];
  esp_err_t res = ESP_OK;
  uint32_t lastFrame = millis();

  while (true) {
    if (gStopping) break;
    if (ctx->authGen != gAuthGeneration) {
      LOGF("[http] stream %d: auth cambiada\n", id);
      break;
    }
    if (ctx->viaCookie && !sessionValid(ctx->sid)) {
      LOGF("[http] stream %d: sesión revocada\n", id);
      break;
    }
    if (!hub::take(id, 1000)) {
      if (gStopping || !net::connected()) break;
      if (millis() - lastFrame > 10000) {
        LOGF("[hub] cliente %d sin frames durante 10 s\n", id);
        break;
      }
      continue;
    }

    const uint8_t* d = hub::data(id);
    size_t len = hub::size(id);

    int hlen = snprintf(part, sizeof(part),
      "\r\n--%s\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
      BOUNDARY, (unsigned)len);
    res = httpd_resp_send_chunk(req, part, hlen);
    if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char*)d, len);

    hub::release(id);
    if (res != ESP_OK) break;
    hub::markDelivered(id);
    lastFrame = millis();

    // Detección temprana de cliente desconectado.
    int fd = httpd_req_to_sockfd(req);
    if (fd >= 0) {
      char tmp;
      int r = recv(fd, &tmp, 1, MSG_DONTWAIT);
      if (r == 0) break;
    }
  }

  if (res == ESP_OK) {
    // Termina el chunked para que el cliente cierre de inmediato
    // (revocación de sesión, cambio de red o timeout de frames).
    httpd_resp_send_chunk(req, nullptr, 0);
  }
  hub::unsubscribe(id);
  httpd_req_async_handler_complete(req);
  gAsyncTasks--;
  free(ctx);
  vTaskDelete(nullptr);
}

static esp_err_t streamHandler(httpd_req_t* req) {
  bool cookieAuth = checkCookie(req);
  if (!cookieAuth && !checkBasic(req)) return deny(req);

  if (gStopping) {
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Retry-After", "2");
    return httpd_resp_send(req, "{\"error\":\"restarting\"}", HTTPD_RESP_USE_STRLEN);
  }

  if (hub::activeClients() >= hub::MAX_CLIENTS) {
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, "{\"error\":\"too many clients\"}", HTTPD_RESP_USE_STRLEN);
  }

  int id = hub::subscribe();
  if (id < 0) {
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, "{\"error\":\"no slots\"}", HTTPD_RESP_USE_STRLEN);
  }

  esp_err_t res = httpd_resp_set_type(req, STREAM_CT);
  if (res != ESP_OK) {
    hub::unsubscribe(id);
    return res;
  }
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Framerate", "25");

  // Handler asíncrono: libera el hilo del servidor para admitir más clientes.
  httpd_req_t* copy = nullptr;
  if (httpd_req_async_handler_begin(req, &copy) != ESP_OK || copy == nullptr) {
    hub::unsubscribe(id);
    return ESP_FAIL;
  }

  StreamCtx* ctx = (StreamCtx*)malloc(sizeof(StreamCtx));
  if (!ctx) {
    httpd_req_async_handler_complete(copy);
    hub::unsubscribe(id);
    return ESP_FAIL;
  }
  ctx->req = copy;
  ctx->id  = id;
  ctx->authGen = gAuthGeneration;
  ctx->viaCookie = cookieAuth;
  ctx->sid[0] = '\0';
  if (cookieAuth) getCookieSid(req, ctx->sid, sizeof(ctx->sid));
  LOGF("[http] stream id=%d cookie=%d\n", id, (int)cookieAuth);

  gAsyncTasks++;
  if (xTaskCreatePinnedToCore(streamTask, "mjpeg", 8192, ctx, 5, nullptr, 1) != pdPASS) {
    gAsyncTasks--;
    hub::unsubscribe(id);
    httpd_req_async_handler_complete(copy);
    free(ctx);
    return ESP_FAIL;
  }

  return ESP_OK;
}

// ---------------------------------------------------------------------------
// Registro
// ---------------------------------------------------------------------------
struct Route {
  const char* uri;
  httpd_method_t method;
  esp_err_t (*handler)(httpd_req_t*);
};

static constexpr Route API_ROUTES[] = {
  {"/",                     HTTP_GET,  indexHandler},
  {"/status",               HTTP_GET,  statusHandler},
  {"/capture",              HTTP_GET,  captureHandler},
  {"/control",              HTTP_GET,  controlHandler},
  {"/healthz",              HTTP_GET,  healthzHandler},
  {"/readyz",               HTTP_GET,  readyzHandler},
  {"/api/v1/login",         HTTP_POST, apiLogin},
  {"/api/v1/logout",        HTTP_POST, apiLogout},
  {"/api/v1/status",        HTTP_GET,  apiStatusHandler},
  {"/api/v1/health",        HTTP_GET,  apiHealthHandler},
  {"/api/v1/config",        HTTP_GET,  apiConfigGet},
  {"/api/v1/config",        HTTP_POST, apiConfigPost},
  {"/api/v1/snapshot",      HTTP_GET,  apiSnapshot},
  {"/api/v1/ota",           HTTP_POST, apiOtaPost},
  {"/api/v1/events",        HTTP_GET,  apiEvents},
  {"/api/v1/motion/test",   HTTP_POST, apiMotionTest},
  {"/api/v1/metrics",       HTTP_GET,  metricsHandler},
  {"/api/v1/logs",          HTTP_GET,  logsHandler},
  {"/api/v1/reboot",        HTTP_POST, apiReboot},
  {"/api/v1/factory-reset", HTTP_POST, apiFactoryReset},
};

static constexpr Route STREAM_ROUTES[] = {
  {"/stream", HTTP_GET, streamHandler},
};

static constexpr size_t API_ROUTE_COUNT    = sizeof(API_ROUTES) / sizeof(API_ROUTES[0]);
static constexpr size_t STREAM_ROUTE_COUNT = sizeof(STREAM_ROUTES) / sizeof(STREAM_ROUTES[0]);

static esp_err_t addRoute(httpd_handle_t h, const Route& r) {
  httpd_uri_t u;
  memset(&u, 0, sizeof(u));
  u.uri = r.uri;
  u.method = r.method;
  u.handler = r.handler;
  u.user_ctx = nullptr;
  return httpd_register_uri_handler(h, &u);
}

// Registra la tabla completa y comprueba cada alta. Si una ruta requerida
// falla, el llamador cierra el servidor para no dejarlo a medias.
static bool registerRoutes(httpd_handle_t h, const Route* routes, size_t n,
                           const char* server) {
  for (size_t i = 0; i < n; i++) {
    esp_err_t err = addRoute(h, routes[i]);
    if (err != ESP_OK) {
      snprintf(gError, sizeof(gError), "%s: ruta %s fallo (0x%x)",
               server, routes[i].uri, err);
      LOGF("[http] %s\n", gError);
      return false;
    }
  }
  return true;
}

bool begin() {
  if (gApi && gStream) return true;

  if (!gApi) {
    httpd_config_t cfgApi = HTTPD_DEFAULT_CONFIG();
    cfgApi.server_port        = HTTP_PORT;
    cfgApi.max_uri_handlers   = (uint16_t)API_ROUTE_COUNT;
    cfgApi.max_open_sockets   = 5;
    cfgApi.lru_purge_enable   = true;
    cfgApi.stack_size         = 8192;

    if (httpd_start(&gApi, &cfgApi) != ESP_OK) {
      snprintf(gError, sizeof(gError), "httpd API no arranca");
      LOGF("[http] %s\n", gError);
      gApi = nullptr;
      return false;
    }

    if (!registerRoutes(gApi, API_ROUTES, API_ROUTE_COUNT, "API")) {
      httpd_stop(gApi);
      gApi = nullptr;
      return false;
    }
  }

  if (!gStream) {
    httpd_config_t cfgStream = HTTPD_DEFAULT_CONFIG();
    cfgStream.server_port      = STREAM_PORT;
    cfgStream.ctrl_port        = HTTP_PORT + 1000;
    cfgStream.max_uri_handlers = (uint16_t)STREAM_ROUTE_COUNT;
    cfgStream.max_open_sockets = 4;
    cfgStream.lru_purge_enable = true;
    cfgStream.stack_size       = 8192;

    if (httpd_start(&gStream, &cfgStream) != ESP_OK) {
      snprintf(gError, sizeof(gError), "httpd stream no arranca");
      LOGF("[http] %s\n", gError);
      gStream = nullptr;
      return false;
    }

    if (!registerRoutes(gStream, STREAM_ROUTES, STREAM_ROUTE_COUNT, "stream")) {
      httpd_stop(gStream);
      gStream = nullptr;
      return false;
    }
  }

  LOGF("[http] API :%d (%u rutas)  stream :%d (%u rutas)\n",
       HTTP_PORT, (unsigned)API_ROUTE_COUNT,
       STREAM_PORT, (unsigned)STREAM_ROUTE_COUNT);
  gStopping = false;
  return true;
}

bool stop() {
  if (!gApi && !gStream) return true;
  gStopping = true;
  dropAllSessions();

  // Las tareas async (stream/OTA) deben terminar y completar su petición antes
  // de destruir los servidores; si no, usarían handles ya liberados.
  uint32_t t0 = millis();
  while (gAsyncTasks.load() > 0 && (millis() - t0) < ASYNC_STOP_TIMEOUT_MS) {
    delay(20);
  }
  if (gAsyncTasks.load() > 0) {
    LOGF("[http] parada pospuesta: %d tareas async activas", gAsyncTasks.load());
    return false;
  }

  if (gStream) {
    httpd_stop(gStream);
    gStream = nullptr;
  }
  if (gApi) {
    httpd_stop(gApi);
    gApi = nullptr;
  }
  LOGL("[http] servidores detenidos para transición de red");
  return true;
}

void invalidateSessions() {
  dropAllSessions();
  gAuthGeneration++;
  LOGL("[http] sesiones y streams invalidados por cambio de credenciales");
}

bool started() { return gApi != nullptr && gStream != nullptr; }
void loop() {}
const char* lastError() { return gError; }

}  // namespace httpd
