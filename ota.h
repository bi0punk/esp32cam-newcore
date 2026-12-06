#pragma once

namespace ota {
void begin();   // inicia ArduinoOTA (llamar cuando haya red)
void loop();    // atiende peticiones ArduinoOTA
bool started();
}
