#pragma once
#include "config_data.h"
#include <stddef.h>
#include <stdint.h>

namespace cfg {

// Registro versionado que se guarda como blob en NVS. Incluye revisión,
// longitud y CRC32 para detectar escrituras incompletas o corruptas.
static constexpr uint32_t RECORD_MAGIC   = 0x31474643;  // "CFG1"
static constexpr uint16_t RECORD_VERSION = 2;

struct RecordHeader {
  uint32_t magic;
  uint16_t version;
  uint16_t headerSize;
  uint32_t revision;
  uint32_t size;
  uint32_t crc;
};

static constexpr size_t RECORD_HEADER_SIZE = sizeof(RecordHeader);
static constexpr size_t RECORD_MAX_SIZE    = RECORD_HEADER_SIZE + sizeof(Data);

static_assert(sizeof(RecordHeader) == 20, "RecordHeader debe medir 20 bytes");

uint32_t crc32(const uint8_t* data, size_t len);
uint32_t recordCrc(const Data& d);

// Serializa el registro completo. Devuelve bytes escritos o 0 si no cabe.
size_t encodeRecord(const Data& d, uint32_t revision, uint8_t* out, size_t cap);

// Valida y decodifica. Devuelve false ante longitud, magia, versión o CRC
// incorrectos, sin tocar `out`.
bool decodeRecord(const uint8_t* in, size_t len, Data& out, uint32_t& revision);

}  // namespace cfg
