#pragma once
#include <Arduino.h>

namespace httpd {

bool begin();          // arranca los dos servidores (80 API/UI, 81 stream)
void stop();           // cierra servidores y sesiones antes del portal
void invalidateSessions();  // rota credenciales: cierra sesiones y streams
bool started();
void loop();
const char* lastError();

}  // namespace httpd
