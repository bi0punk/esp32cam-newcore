#pragma once
#include <Arduino.h>

namespace httpd {

bool begin();          // arranca los dos servidores (80 API/UI, 81 stream)
bool started();
void loop();
const char* lastError();

}  // namespace httpd
