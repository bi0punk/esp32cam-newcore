#include "../config_validate.h"
#include <cstdio>
#include <cstring>

#define CHECK(x)                                                          \
  do {                                                                    \
    if (!(x)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);  \
      return 1;                                                           \
    }                                                                     \
  } while (0)

int main() {
  cfg::Data d;
  std::memset(&d, 0, sizeof(d));

  // Rangos numéricos y no modificación ante rechazo.
  d.framesize = 10;
  CHECK(cfg::applyVar(d, "framesize", 13));
  CHECK(d.framesize == 13);
  CHECK(!cfg::applyVar(d, "framesize", 14));
  CHECK(d.framesize == 13);
  CHECK(!cfg::applyVar(d, "framesize", -1));

  CHECK(cfg::applyVar(d, "quality", 0));
  CHECK(cfg::applyVar(d, "quality", 63));
  CHECK(!cfg::applyVar(d, "quality", 64));

  CHECK(cfg::applyVar(d, "fps", 1));
  CHECK(cfg::applyVar(d, "fps", 25));
  CHECK(!cfg::applyVar(d, "fps", 0));
  CHECK(!cfg::applyVar(d, "fps", 26));

  CHECK(cfg::applyVar(d, "brightness", -2));
  CHECK(cfg::applyVar(d, "brightness", 2));
  CHECK(!cfg::applyVar(d, "brightness", -3));
  CHECK(!cfg::applyVar(d, "brightness", 3));

  CHECK(cfg::applyVar(d, "hmirror", 0));
  CHECK(cfg::applyVar(d, "hmirror", 1));
  CHECK(!cfg::applyVar(d, "hmirror", 2));

  CHECK(cfg::applyVar(d, "led_intensity", 0));
  CHECK(cfg::applyVar(d, "led_intensity", 255));
  CHECK(!cfg::applyVar(d, "led_intensity", 256));

  CHECK(cfg::applyVar(d, "mqttPort", 1));
  CHECK(cfg::applyVar(d, "mqttPort", 65535));
  CHECK(!cfg::applyVar(d, "mqttPort", 0));

  CHECK(cfg::applyVar(d, "motionSensitivity", 1));
  CHECK(cfg::applyVar(d, "motionSensitivity", 100));
  CHECK(!cfg::applyVar(d, "motionSensitivity", 0));
  CHECK(!cfg::applyVar(d, "motionSensitivity", 101));

  CHECK(cfg::applyVar(d, "motionCooldown", 1));
  CHECK(cfg::applyVar(d, "motionCooldown", 300));
  CHECK(!cfg::applyVar(d, "motionCooldown", 0));
  CHECK(!cfg::applyVar(d, "motionCooldown", 301));

  // ROI como conjunto.
  CHECK(cfg::setRoi(d, 0, 0, 100, 100));
  CHECK(!cfg::setRoi(d, 96, 0, 5, 5));
  CHECK(!cfg::setRoi(d, 0, 0, 4, 5));
  CHECK(!cfg::setRoi(d, 50, 50, 51, 50));

  CHECK(cfg::setRoi(d, 0, 0, 50, 50));
  CHECK(!cfg::applyVar(d, "motionRoiX", 60));
  CHECK(d.motionRoiX == 0);
  CHECK(cfg::applyVar(d, "motionRoiX", 50));
  CHECK(d.motionRoiX == 50);

  // Cadenas: límites y terminación.
  CHECK(cfg::setString(d, "hostname", "cam"));
  CHECK(std::strcmp(d.hostname, "cam") == 0);
  CHECK(!cfg::setString(d, "hostname", ""));
  CHECK(std::strcmp(d.hostname, "cam") == 0);
  CHECK(!cfg::setString(d, "hostname", "12345678901234567890123456789012"));
  CHECK(cfg::setString(d, "authUser", "abc"));
  CHECK(!cfg::setString(d, "authUser", "ab"));
  CHECK(cfg::setString(d, "apPass", "12345678"));
  CHECK(!cfg::setString(d, "apPass", "1234567"));
  CHECK(cfg::setString(d, "mqttHost", ""));
  CHECK(!cfg::setString(d, "mqttBase", ""));

  // Charset: hostname (alfanumerico y guion) y topics MQTT de un nivel.
  CHECK(cfg::setString(d, "hostname", "esp32-cam-1"));
  CHECK(!cfg::setString(d, "hostname", "-cam"));
  CHECK(!cfg::setString(d, "hostname", "cam-"));
  CHECK(!cfg::setString(d, "hostname", "cam local"));
  CHECK(!cfg::setString(d, "hostname", "cam.local"));
  CHECK(std::strcmp(d.hostname, "esp32-cam-1") == 0);
  CHECK(cfg::setString(d, "mqttBase", "esp32cam_C40A24"));
  CHECK(!cfg::setString(d, "mqttBase", "esp32/cam"));
  CHECK(!cfg::setString(d, "mqttBase", "esp32#"));
  CHECK(!cfg::setString(d, "mqttDiscPrefix", "home assistant"));
  CHECK(!cfg::setString(d, "mqttDiscPrefix", "homeassistant/+"));
  CHECK(std::strcmp(d.mqttBase, "esp32cam_C40A24") == 0);

  // Claves desconocidas.
  CHECK(!cfg::applyVar(d, "bogus", 1));
  CHECK(!cfg::setString(d, "bogus", "x"));
  CHECK(!cfg::applyVar(d, nullptr, 1));
  CHECK(!cfg::setString(d, "hostname", nullptr));

  std::puts("config_validate: OK");
  return 0;
}
