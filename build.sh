#!/usr/bin/env bash
# Compila el firmware en una carpeta canónica y (opcionalmente) flashea.
# Uso: ./build.sh [flash]
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$PWD"

CLI="${ARDUINO_CLI:-$(command -v arduino-cli || true)}"
if [ -z "$CLI" ]; then
  echo "ERROR: arduino-cli no encontrado" >&2
  exit 1
fi

FQBN="$(python3 tools/toolchain.py get fqbn)"
SKETCH="$(python3 tools/toolchain.py get sketch)"
CORE="$(python3 tools/toolchain.py get core)"
CORE_VER="${CORE##*@}"

python3 tools/verify_toolchain.py

OUT="$ROOT/build"
rm -rf "$OUT"
mkdir -p "$OUT"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
SKETCH_DIR="$TMP/$SKETCH"
mkdir -p "$SKETCH_DIR"

# Copia el árbol de trabajo a la carpeta canónica que exige Arduino.
tar -cf - \
  --exclude='.git' --exclude='build' --exclude='release' --exclude='ui_index.h' \
  . | tar -xf - -C "$SKETCH_DIR"

python3 "$SKETCH_DIR/tools/gen_ui.py"
"$CLI" compile --fqbn "$FQBN" --output-dir "$OUT" "$SKETCH_DIR"

python3 tools/manifest.py "$OUT"
python3 tools/check_manifest.py "$OUT/manifest.json"

if [[ "${1:-}" == "flash" ]]; then
  DATA_DIR="$("$CLI" config get directories.data)"
  CORE_DIR="$DATA_DIR/packages/esp32/hardware/esp32/$CORE_VER"
  ESPTOOL="${ESPTOOL:-$(find "$DATA_DIR/packages/esp32/tools/esptool_py" -type f -name esptool | sort -V | tail -1)}"
  if [ -z "$ESPTOOL" ] || [ ! -x "$ESPTOOL" ]; then
    echo "ERROR: esptool no encontrado en $DATA_DIR" >&2
    exit 1
  fi
  if [ ! -f "$CORE_DIR/tools/partitions/boot_app0.bin" ]; then
    echo "ERROR: boot_app0.bin no encontrado en $CORE_DIR" >&2
    exit 1
  fi

  PORT="${PORT:-/dev/ttyUSB0}"
  BAUD="${BAUD:-115200}"

  echo ">> flasheando particiones + app en $PORT a $BAUD (NVS intacta)"
  "$ESPTOOL" --port "$PORT" --baud "$BAUD" --connect-attempts 5 --after hard-reset \
    write-flash \
      0x1000 "$OUT/$SKETCH.ino.bootloader.bin" \
      0x8000 "$OUT/$SKETCH.ino.partitions.bin" \
      0xE000 "$CORE_DIR/tools/partitions/boot_app0.bin" \
      0x10000 "$OUT/$SKETCH.ino.bin"
fi
