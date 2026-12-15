#pragma once
#include <Arduino.h>

namespace httpd {

bool begin();          // arranca los dos servidores (80 API/UI, 81 stream)
bool stop();           // cierra servidores y sesiones; false si hay tareas async activas
void invalidateSessions();  // rota credenciales: cierra sesiones y streams
bool started();
void loop();
const char* lastError();

}  // namespace httpd
