#!/usr/bin/env bash
# Compila y (opcionalmente) flashea la v2.
set -euo pipefail
cd "$(dirname "$0")"

export PATH="$HOME/.local/bin:$PATH"
python3 tools/gen_ui.py

arduino-cli compile --fqbn esp32:esp32:esp32cam --output-dir build . "$@"

if [[ "${1:-}" == "flash" ]]; then
  PORT="${PORT:-/dev/ttyUSB0}"
  BAUD="${BAUD:-115200}"
  ESPTOOL="$HOME/.arduino15/packages/esp32/tools/esptool_py/5.3.0/esptool"
  echo ">> flasheando en $PORT a $BAUD"
  "$ESPTOOL" --port "$PORT" --baud "$BAUD" --connect-attempts 5 \
    --after hard-reset write-flash 0x0 build/esp32cam-v2.ino.merged.bin
fi
