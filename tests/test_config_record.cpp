#include "../config_record.h"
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
  std::strcpy(d.ssid, "wifi-demo");
  std::strcpy(d.hostname, "esp32cam");
  d.framesize = 12;
  d.quality = 14;
  d.motionRoiW = 100;
  d.motionRoiH = 100;

  uint8_t buf[cfg::RECORD_MAX_SIZE];
  size_t len = cfg::encodeRecord(d, 7, buf, sizeof(buf));
  CHECK(len == cfg::RECORD_MAX_SIZE);

  // Sin espacio no se escribe nada.
  CHECK(cfg::encodeRecord(d, 7, buf, cfg::RECORD_MAX_SIZE - 1) == 0);

  // Round-trip.
  cfg::Data out;
  std::memset(&out, 0, sizeof(out));
  uint32_t rev = 0;
  CHECK(cfg::decodeRecord(buf, len, out, rev));
  CHECK(rev == 7);
  CHECK(out.framesize == 12);
  CHECK(std::strcmp(out.ssid, "wifi-demo") == 0);
  CHECK(std::memcmp(&d, &out, sizeof(d)) == 0);

  // Longitud incorrecta.
  CHECK(!cfg::decodeRecord(buf, len - 1, out, rev));

  // CRC: un byte alterado del payload se rechaza.
  uint8_t bad[cfg::RECORD_MAX_SIZE];
  std::memcpy(bad, buf, len);
  bad[cfg::RECORD_HEADER_SIZE + 3] ^= 0x01;
  CHECK(!cfg::decodeRecord(bad, len, out, rev));

  // Magia incorrecta.
  std::memcpy(bad, buf, len);
  bad[0] ^= 0xFF;
  CHECK(!cfg::decodeRecord(bad, len, out, rev));

  // Versión desconocida.
  std::memcpy(bad, buf, len);
  bad[4] = 0x03;
  CHECK(!cfg::decodeRecord(bad, len, out, rev));

  // Tamaño declarado distinto de sizeof(Data).
  std::memcpy(bad, buf, len);
  bad[12] ^= 0x01;
  CHECK(!cfg::decodeRecord(bad, len, out, rev));

  std::puts("config_record: OK");
  return 0;
}
