#include "net_wifi.h"
#include "app_config.h"
#include "config_store.h"
#include "http_server.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <esp_wifi.h>
#include "log.h"

namespace net {

static State    gState = State::Idle;
static uint32_t gSince = 0;
static uint32_t gPortalSince = 0;
static int      gRetries = 0;
static DNSServer gDns;
static WebServer gPortal(80);
static bool     gPortalRunning = false;
static bool     gPortalConfigured = false;

static const char PORTAL_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-CAM - Configurar WiFi</title>
<style>
:root{--bg:#0b0d10;--sf:#14171d;--bd:#262b35;--tx:#e7eaf0;--mu:#98a2b3;--ac:#ff7a18}
*{box-sizing:border-box}body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;
background:radial-gradient(1200px 600px at 50% -10%,#20140a 0%,var(--bg) 55%);color:var(--tx);
font:16px/1.5 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;padding:24px}
.card{width:100%;max-width:420px;background:var(--sf);border:1px solid var(--bd);border-radius:20px;padding:28px}
h1{margin:0 0 4px;font-size:22px}p.sub{margin:0 0 22px;color:var(--mu);font-size:14px}
label{display:block;font-size:13px;color:var(--mu);margin:14px 0 6px}
input{width:100%;padding:12px 14px;border-radius:12px;border:1px solid var(--bd);background:#0f1218;color:var(--tx);font-size:15px}
input:focus{outline:2px solid var(--ac);border-color:transparent}
button{width:100%;margin-top:22px;padding:13px;border:0;border-radius:12px;background:var(--ac);color:#1a0e05;font-weight:700;font-size:15px;cursor:pointer}
button:hover{background:#ff8f3d}
small{display:block;margin-top:16px;color:var(--mu);font-size:12px}
</style></head><body>
<div class="card">
  <h1>ESP32-CAM</h1>
  <p class="sub">No se pudo conectar a la red guardada. Configura el WiFi:</p>
  <form method="POST" action="/save">
    <label>Red (SSID)</label>
    <input name="ssid" value="%SSID%" required maxlength="32">
    <label>Contraseña</label>
    <input name="pass" type="password" maxlength="63" placeholder="(sin cambios si se deja vacía)">
    <label>Nombre del equipo</label>
    <input name="host" value="%HOST%" required maxlength="31">
    <button type="submit">Guardar y reiniciar</button>
  </form>
  <small>Red de rescate: %AP% - IP %IP%</small>
</div></body></html>)HTML";

static String apName() {
  uint32_t mac = (uint32_t)ESP.getEfuseMac();
  char buf[24];
  snprintf(buf, sizeof(buf), "ESP32CAM-%04X", (unsigned)(mac & 0xFFFF));
  return String(buf);
}

static String htmlEscape(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    switch (c) {
      case '&':  out += "&amp;"; break;
      case '<':  out += "&lt;"; break;
      case '>':  out += "&gt;"; break;
      case '"':  out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default:   out += c; break;
    }
  }
  return out;
}

static void stopPortal() {
  if (!gPortalRunning) return;
  gPortal.stop();
  gDns.stop();
  gPortalRunning = false;
  LOGL("[net] portal detenido");
}

static void startPortal() {
  if (gPortalRunning) return;

  LOGL("[net] activando portal cautivo");
  if (!httpd::stop()) {  // libera el puerto 80 antes de WebServer
    LOGL("[net] portal pospuesto: el API sigue ocupado");
    gSince = millis();   // se reintenta al vencer el timeout de conexión
    return;
  }
  stopPortal();

  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  delay(50);

  String ap = apName();
  bool ok = WiFi.softAP(ap.c_str(), cfg::get().apPass);
  if (!ok) {
    LOGL("[net] no se pudo levantar el AP de rescate");
    gState = State::Failed;
    gSince = millis();
    return;
  }
  LOGF("[net] AP '%s' IP=%s\n", ap.c_str(), WiFi.softAPIP().toString().c_str());

  if (!gDns.start(53, "*", WiFi.softAPIP())) {
    LOGL("[net] DNS del portal no arrancó");
  }

  if (!gPortalConfigured) {
    gPortal.on("/", HTTP_GET, []() {
      String html = FPSTR(PORTAL_HTML);
      html.replace("%SSID%", htmlEscape(cfg::get().ssid));
      html.replace("%HOST%", htmlEscape(cfg::get().hostname));
      html.replace("%AP%", htmlEscape(apName()));
      html.replace("%IP%", WiFi.softAPIP().toString());
      gPortal.sendHeader("X-Content-Type-Options", "nosniff");
      gPortal.sendHeader("X-Frame-Options", "DENY");
      gPortal.sendHeader("Referrer-Policy", "no-referrer");
      gPortal.send(200, "text/html; charset=utf-8", html);
    });

    gPortal.on("/save", HTTP_POST, []() {
      String ssid = gPortal.arg("ssid");
      String pass = gPortal.arg("pass");
      String host = gPortal.arg("host");

      if (ssid.length() == 0 || ssid.length() > 32 ||
          pass.length() > 63 || host.length() > 31) {
        gPortal.send(400, "text/plain; charset=utf-8", "Datos fuera de rango");
        return;
      }

      cfg::Data candidate = cfg::get();
      if (!cfg::setString(candidate, "ssid", ssid.c_str())) {
        gPortal.send(400, "text/plain; charset=utf-8", "SSID invalido");
        return;
      }
      if (pass.length() > 0 && !cfg::setString(candidate, "pass", pass.c_str())) {
        gPortal.send(400, "text/plain; charset=utf-8", "Clave invalida");
        return;
      }
      if (host.length() > 0 && !cfg::setString(candidate, "hostname", host.c_str())) {
        gPortal.send(400, "text/plain; charset=utf-8", "Hostname invalido");
        return;
      }
      if (!cfg::replace(candidate)) {
        gPortal.send(500, "text/plain; charset=utf-8", "No se pudo guardar la configuracion");
        return;
      }

      gPortal.send(200, "text/html; charset=utf-8",
        "<!doctype html><meta charset=utf-8><body style='font:16px system-ui;background:#0b0d10;color:#e7eaf0;padding:40px'>"
        "<h2>Guardado</h2><p>Reiniciando y conectando a la nueva red...</p></body>");
      delay(800);
      ESP.restart();
    });

    gPortal.onNotFound([]() {
      gPortal.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
      gPortal.send(302, "text/plain", "");
    });
    gPortalConfigured = true;
  }

  gPortal.begin();
  gPortalRunning = true;
  gPortalSince = millis();
  gState = State::Portal;
}

static void onConnected() {
  if (gPortalRunning) {
    stopPortal();
    WiFi.softAPdisconnect(true);
  }
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(cfg::get().hostname);
  gState = State::Connected;
  gRetries = 0;
  WiFi.setSleep(false);   // el driver puede reactivarlo al reconectar
  LOGF("[net] conectado IP=%s RSSI=%d dBm\n",
                WiFi.localIP().toString().c_str(), WiFi.RSSI());

  MDNS.end();
  if (MDNS.begin(cfg::get().hostname)) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    LOGF("[net] mDNS http://%s.local\n", cfg::get().hostname);
  }
}

void begin() {
  cfg::Data c;
  cfg::snapshot(c);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(c.hostname);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);

  gState  = State::Connecting;
  gSince  = millis();
  gRetries = 0;
  if (c.ssid[0] == '\0') {
    LOGL("[net] sin red configurada; abriendo portal cautivo");
    startPortal();
    return;
  }

  LOGF("[net] conectando a '%s'\n", c.ssid);
  WiFi.begin(c.ssid, c.pass);
}

void loop() {
  uint32_t now = millis();

  switch (gState) {
    case State::Connecting:
      if (WiFi.status() == WL_CONNECTED) {
        onConnected();
      } else if (now - gSince > WIFI_CONNECT_TIMEOUT_MS ||
                 (cfg::get().ssid[0] == '\0' && now - gSince > 1000)) {
        gRetries++;
        if (gRetries >= 3) {
          startPortal();
        } else {
          LOGF("[net] reintento %d\n", gRetries);
          WiFi.disconnect();
          WiFi.begin(cfg::get().ssid, cfg::get().pass);
          gSince = now;
        }
      }
      break;

    case State::Connected:
      if (WiFi.status() != WL_CONNECTED) {
        LOGL("[net] conexión perdida, reconectando");
        gState = State::Connecting;
        gSince = now;
        gRetries = 0;
        WiFi.reconnect();
      }
      break;

    case State::Portal:
      gDns.processNextRequest();
      gPortal.handleClient();
      if (now - gPortalSince > PORTAL_TIMEOUT_MS) {
        LOGL("[net] timeout del portal; reintentando STA");
        stopPortal();
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        WiFi.setHostname(cfg::get().hostname);
        WiFi.begin(cfg::get().ssid, cfg::get().pass);
        gState = State::Connecting;
        gSince = now;
        gRetries = 0;
      }
      break;

    case State::Failed:
      if (now - gSince > 5000) {
        LOGL("[net] reintentando STA tras fallo de AP");
        WiFi.mode(WIFI_STA);
        WiFi.setHostname(cfg::get().hostname);
        WiFi.begin(cfg::get().ssid, cfg::get().pass);
        gState = State::Connecting;
        gSince = now;
        gRetries = 0;
      }
      break;

    default:
      break;
  }
}

bool connected() { return gState == State::Connected && WiFi.status() == WL_CONNECTED; }
State state() { return gState; }

const char* stateName() {
  switch (gState) {
    case State::Idle:       return "idle";
    case State::Connecting: return "connecting";
    case State::Connected:  return "connected";
    case State::Portal:     return "portal";
    default:                return "failed";
  }
}

IPAddress ip() { return connected() ? WiFi.localIP() : WiFi.softAPIP(); }
int rssi() { return connected() ? WiFi.RSSI() : 0; }
int channel() { return connected() ? WiFi.channel() : 0; }

const char* phy() {
  wifi_ap_record_t ap;
  if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return "?";
  if (ap.phy_11n) return "11n";
  if (ap.phy_11g) return "11g";
  if (ap.phy_11b) return "11b";
  return "?";
}
String apSsid() { return apName(); }
int retries() { return gRetries; }

}  // namespace net
