#include "console.h"
#include "app_config.h"
#include "config_store.h"
#include "camera_service.h"
#include "net_wifi.h"
#include "led.h"
#include <Arduino.h>
#include <cstring>

namespace console {

static char   gLine[128];
static size_t gLen = 0;

static void help() {
  Serial.println();
  Serial.println("Comandos:");
  Serial.println("  status                      estado general");
  Serial.println("  wifi <ssid> <pass>          guardar red y reiniciar");
  Serial.println("  host <nombre>               cambiar hostname (mDNS)");
  Serial.println("  auth <usuario> <clave>      cambiar credenciales HTTP");
  Serial.println("  reboot                      reiniciar");
  Serial.println("  reset si                    reset de fábrica");
  Serial.println();
}

static void printStatus() {
  cfg::Data& c = cfg::get();
  sensor_t*  s = camera::sensor();
  Serial.println();
  Serial.printf("fw=%s  uptime=%lus  heap=%uKB  psram=%uKB\n",
                FW_VERSION, millis() / 1000, ESP.getFreeHeap() / 1024,
                ESP.getFreePsram() / 1024);
  Serial.printf("net=%s  ip=%s  rssi=%d  host=%s\n",
                net::stateName(), net::ip().toString().c_str(), net::rssi(), c.hostname);
  Serial.printf("camera=%s  pid=0x%02x  fs=%u  q=%u  frames=%lu  fallos=%d  clientes=%d\n",
                camera::ready() ? "ok" : camera::lastError(),
                s ? (int)s->id.PID : -1, c.framesize, c.quality,
                (unsigned long)camera::totalFrames(), camera::failures(),
                led::streamClients());
  if (c.ledIntensity > 0) Serial.printf("led=%u (manual=%d)\n", c.ledIntensity, c.ledEnabled);
  Serial.println();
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
    if (argc < 3) { Serial.println("uso: wifi <ssid> <pass>"); return; }
    strncpy(cfg::get().ssid, argv[1], sizeof(cfg::get().ssid) - 1);
    strncpy(cfg::get().pass, argv[2], sizeof(cfg::get().pass) - 1);
    cfg::save();
    Serial.printf("WiFi guardado: %s. Reiniciando...\n", cfg::get().ssid);
    delay(300);
    ESP.restart();
  } else if (!strcmp(cmd, "host")) {
    if (argc < 2) { Serial.println("uso: host <nombre>"); return; }
    strncpy(cfg::get().hostname, argv[1], sizeof(cfg::get().hostname) - 1);
    cfg::save();
    Serial.printf("hostname=%s (aplica tras reiniciar)\n", cfg::get().hostname);
  } else if (!strcmp(cmd, "auth")) {
    if (argc < 3) { Serial.println("uso: auth <usuario> <clave>"); return; }
    strncpy(cfg::get().authUser, argv[1], sizeof(cfg::get().authUser) - 1);
    strncpy(cfg::get().authPass, argv[2], sizeof(cfg::get().authPass) - 1);
    cfg::save();
    Serial.println("credenciales HTTP actualizadas");
  } else if (!strcmp(cmd, "reboot")) {
    Serial.println("reiniciando...");
    delay(200);
    ESP.restart();
  } else if (!strcmp(cmd, "reset")) {
    if (argc >= 2 && !strcmp(argv[1], "si")) {
      Serial.println("reset de fabrica...");
      delay(200);
      cfg::factoryReset();
    } else {
      Serial.println("para confirmar: reset si");
    }
  } else {
    Serial.printf("comando desconocido: %s (usa 'help')\n", cmd);
  }
}

void begin() {
  Serial.println("[console] escribe 'help' para ver comandos");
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
