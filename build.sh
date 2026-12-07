#!/usr/bin/env bash
# Compila y (opcionalmente) flashea la v2.
# Uso: ./build.sh [flash]
set -euo pipefail
cd "$(dirname "$0")"

export PATH="$HOME/.local/bin:$PATH"
FQBN="esp32:esp32:esp32cam:PartitionScheme=min_spiffs"

python3 tools/gen_ui.py
arduino-cli compile --fqbn "$FQBN" --output-dir build .

if [[ "${1:-}" == "flash" ]]; then
  PORT="${PORT:-/dev/ttyUSB0}"
  BAUD="${BAUD:-115200}"
  ESPTOOL="$HOME/.arduino15/packages/esp32/tools/esptool_py/5.3.0/esptool"
  CORE="$HOME/.arduino15/packages/esp32/hardware/esp32/3.3.10"

  echo ">> flasheando particiones + app en $PORT a $BAUD (NVS intacta)"
  "$ESPTOOL" --port "$PORT" --baud "$BAUD" --connect-attempts 5 --after hard-reset \
    write-flash \
      0x1000 build/esp32cam-newcore.ino.bootloader.bin \
      0x8000 build/esp32cam-newcore.ino.partitions.bin \
      0xE000 "$CORE/tools/partitions/boot_app0.bin" \
      0x10000 build/esp32cam-newcore.ino.bin
fi
