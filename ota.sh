#!/usr/bin/env bash
# Sube un firmware por OTA (app-only .bin).
# Uso: ./ota.sh build/esp32cam-newcore.ino.bin [ip]
set -euo pipefail
FILE="${1:?uso: ./ota.sh <firmware.bin> [ip]}"
IP="${2:-192.168.1.15}"
AUTH="${AUTH:-admin:esp32cam}"

echo ">> subiendo $FILE ($(stat -c%s "$FILE") bytes) a $IP"
curl -u "$AUTH" -H "Content-Type: application/octet-stream" \
     --data-binary @"$FILE" \
     "http://$IP/api/v1/ota" \
     -w "\nhttp=%{http_code} tiempo=%{time_total}s\n"
