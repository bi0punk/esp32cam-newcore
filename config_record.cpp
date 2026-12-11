#include "config_record.h"
#include <cstring>

namespace cfg {

uint32_t crc32(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
  }
  return ~crc;
}

uint32_t recordCrc(const Data& d) {
  return crc32(reinterpret_cast<const uint8_t*>(&d), sizeof(Data));
}

size_t encodeRecord(const Data& d, uint32_t revision, uint8_t* out, size_t cap) {
  const size_t total = RECORD_HEADER_SIZE + sizeof(Data);
  if (!out || cap < total) return 0;

  RecordHeader h;
  h.magic      = RECORD_MAGIC;
  h.version    = RECORD_VERSION;
  h.headerSize = (uint16_t)RECORD_HEADER_SIZE;
  h.revision   = revision;
  h.size       = (uint32_t)sizeof(Data);
  h.crc        = recordCrc(d);

  memcpy(out, &h, sizeof(h));
  memcpy(out + RECORD_HEADER_SIZE, &d, sizeof(Data));
  return total;
}

bool decodeRecord(const uint8_t* in, size_t len, Data& out, uint32_t& revision) {
  if (!in || len != RECORD_HEADER_SIZE + sizeof(Data)) return false;

  RecordHeader h;
  memcpy(&h, in, sizeof(h));
  if (h.magic != RECORD_MAGIC) return false;
  if (h.version != RECORD_VERSION) return false;
  if (h.headerSize != RECORD_HEADER_SIZE) return false;
  if (h.size != sizeof(Data)) return false;

  Data tmp;
  memcpy(&tmp, in + RECORD_HEADER_SIZE, sizeof(Data));
  if (recordCrc(tmp) != h.crc) return false;

  out = tmp;
  revision = h.revision;
  return true;
}

}  // namespace cfg
