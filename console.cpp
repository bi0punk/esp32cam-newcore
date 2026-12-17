#include "console.h"
#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"
#include "net_wifi.h"
#include "http_server.h"
#include "led.h"
#include <Arduino.h>
#include <cstring>
#include "log.h"

namespace console {

static char   gLine[128];
static size_t gLen = 0;

static void help() {
  LOGL("Comandos:");
  LOGL("  status                      estado general");
  LOGL("  wifi <ssid> <pass>          guardar red y reiniciar");
  LOGL("  host <nombre>               cambiar hostname (mDNS)");
  LOGL("  auth <usuario> <clave>      cambiar credenciales HTTP");
  LOGL("  reboot                      reiniciar");
  LOGL("  reset si                    reset de fábrica");
}

static void printStatus() {
  cfg::Data c;
  cfg::snapshot(c);
  camera::Status cs = camera::status();
  LOGF("fw=%s  uptime=%lus  heap=%uKB  psram=%uKB\n",
                FW_VERSION, millis() / 1000, ESP.getFreeHeap() / 1024,
                ESP.getFreePsram() / 1024);
  LOGF("net=%s  ip=%s  rssi=%d  host=%s\n",
                net::stateName(), net::ip().toString().c_str(), net::rssi(), c.hostname);
  LOGF("camera=%s/%s  pid=0x%02x  fs=%u->%d  q=%u->%d  frames=%lu  fallos=%d  gen=%lu  retry=%lums  clientes=%d\n",
                cs.ready ? "ok" : "degraded", camera::stateName(cs.state), cs.pid,
                c.framesize, cs.framesize, c.quality, cs.quality,
                (unsigned long)cs.frames, cs.failures, (unsigned long)cs.generation,
                (unsigned long)cs.nextRetryInMs, led::streamClients());
  LOGF("cfg=%s rev=%u legacy=%d dirty=%d\n", cfg::sourceName(),
                (unsigned)cfg::revision(), (int)cfg::legacyBackup(), (int)cfg::dirty());
  if (c.ledIntensity > 0) LOGF("led=%u (manual=%d)\n", c.ledIntensity, c.ledEnabled);
}

static void process(char* line) {
  // tokenizar en sitio
  char* argv[4] = {nullptr, nullptr, nullptr, nullptr};
  int argc = 0;
  char* p = line;
  while (*p && argc < 4) {
    while (*p == ' ') p++;
    if (!*p) break;
    argv[argc++] = p;
    while (*p && *p != ' ') p++;
    if (*p) *p++ = '\0';
  }
  if (argc == 0) return;

  const char* cmd = argv[0];

  if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) {
    help();
  } else if (!strcmp(cmd, "status")) {
    printStatus();
  } else if (!strcmp(cmd, "wifi")) {
    if (argc < 3) { LOGL("uso: wifi <ssid> <pass>"); return; }
    bool valid = true;
    bool saved = cfg::update([&](cfg::Data& live) {
      cfg::Data d = live;
      valid = cfg::setString(d, "ssid", argv[1]) && cfg::setString(d, "pass", argv[2]);
      if (!valid) return false;
      live = d;
      return true;
    });
    if (!valid) { LOGL("SSID o clave invalidos"); return; }
    if (!saved) { LOGL("no se pudo guardar la configuracion"); return; }
    LOGF("WiFi guardado: %s. Reiniciando...\n", cfg::get().ssid);
    delay(300);
    ESP.restart();
  } else if (!strcmp(cmd, "host")) {
    if (argc < 2) { LOGL("uso: host <nombre>"); return; }
    bool valid = true;
    bool saved = cfg::update([&](cfg::Data& live) {
      cfg::Data d = live;
      valid = cfg::setString(d, "hostname", argv[1]);
      if (!valid) return false;
      live = d;
      return true;
    });
    if (!valid) { LOGL("hostname invalido (1-31, letras/numeros/guion)"); return; }
    if (!saved) { LOGL("no se pudo guardar la configuracion"); return; }
    LOGF("hostname=%s (aplica tras reiniciar)\n", cfg::get().hostname);
  } else if (!strcmp(cmd, "auth")) {
    if (argc < 3) { LOGL("uso: auth <usuario> <clave>"); return; }
    bool valid = true;
    bool saved = cfg::update([&](cfg::Data& live) {
      cfg::Data d = live;
      valid = cfg::setString(d, "authUser", argv[1]) && cfg::setString(d, "authPass", argv[2]);
      if (!valid) return false;
      live = d;
      return true;
    });
    if (!valid) { LOGL("usuario (3-31) o clave (4-63) invalidos"); return; }
    if (!saved) { LOGL("no se pudo guardar la configuracion"); return; }
    httpd::invalidateSessions();
    LOGL("credenciales HTTP actualizadas; sesiones cerradas");
  } else if (!strcmp(cmd, "reboot")) {
    LOGL("reiniciando...");
    delay(200);
    ESP.restart();
  } else if (!strcmp(cmd, "reset")) {
    if (argc >= 2 && !strcmp(argv[1], "si")) {
      LOGL("reset de fabrica...");
      delay(200);
      cfg::factoryReset();
    } else {
      LOGL("para confirmar: reset si");
    }
  } else {
    LOGF("comando desconocido: %s (usa 'help')\n", cmd);
  }
}

void begin() {
  LOGL("[console] escribe 'help' para ver comandos");
}

void loop() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      gLine[gLen] = '\0';
      if (gLen > 0) process(gLine);
      gLen = 0;
    } else if (gLen < sizeof(gLine) - 1) {
      gLine[gLen++] = c;
    }
  }
}

}  // namespace console
