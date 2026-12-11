#!/usr/bin/env bash
# Instala el toolchain fijado en tools/toolchain.json.
set -euo pipefail
cd "$(dirname "$0")/.."

CLI="${ARDUINO_CLI:-arduino-cli}"
CORE="$(python3 tools/toolchain.py get core)"
AJ="$(python3 tools/toolchain.py get libraries.ArduinoJson)"
PS="$(python3 tools/toolchain.py get libraries.PubSubClient)"
CAM_REPO="$(python3 tools/toolchain.py get camera.repo)"
CAM_TAG="$(python3 tools/toolchain.py get camera.tag)"

echo ">> arduino-cli: $($CLI version | head -1)"
"$CLI" config init --overwrite
"$CLI" config add board_manager.additional_urls \
  https://espressif.github.io/arduino-esp32/package_esp32_index.json
"$CLI" core update-index
"$CLI" core install "$CORE"
"$CLI" lib install "ArduinoJson@$AJ" "PubSubClient@$PS"

USER_DIR="$("$CLI" config get directories.user 2>/dev/null | tr -d '\r' | tail -n1)"
if [ -z "$USER_DIR" ] || [ "${#USER_DIR}" -gt 200 ] || [ "${USER_DIR#/}" = "$USER_DIR" ]; then
  USER_DIR="$HOME/Arduino"
fi
LIBS="$USER_DIR/libraries"
mkdir -p "$LIBS"
echo ">> librerías: $LIBS"

if [ -d "$LIBS/esp32-camera/.git" ]; then
  if ! git -C "$LIBS/esp32-camera" fetch --depth 1 origin tag "$CAM_TAG"; then
    echo "WARN: no se pudo actualizar esp32-camera; se usa la copia local" >&2
  fi
  git -C "$LIBS/esp32-camera" checkout -q "$CAM_TAG" 2>/dev/null || true
else
  rm -rf "$LIBS/esp32-camera"
  git clone --depth 1 --branch "$CAM_TAG" "$CAM_REPO" "$LIBS/esp32-camera"
fi

python3 tools/verify_toolchain.py
