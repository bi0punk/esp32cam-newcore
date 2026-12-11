#!/usr/bin/env bash
# Sube un firmware por OTA (app-only .bin) y falla si la operación no es válida.
# Uso: ./ota.sh <firmware.bin> [ip]
set -euo pipefail

FILE="${1:?uso: ./ota.sh <firmware.bin> [ip]}"
IP="${2:-${CAM_IP:-192.168.1.15}}"
AUTH="${AUTH:-admin:esp32cam}"
BASE="http://$IP"
CONNECT_TIMEOUT="${OTA_CONNECT_TIMEOUT:-5}"
MAX_TIME="${OTA_MAX_TIME:-180}"

if [ ! -f "$FILE" ]; then
  echo "ERROR: no existe $FILE" >&2
  exit 2
fi
SIZE="$(wc -c < "$FILE" | tr -d ' ')"
if [ "$SIZE" -le 0 ]; then
  echo "ERROR: $FILE está vacío" >&2
  exit 2
fi
MAGIC="$(od -An -tx1 -N1 "$FILE" | tr -d ' \n')"
if [ "$MAGIC" != "e9" ]; then
  echo "ERROR: $FILE no parece una imagen ESP32 (magic 0x$MAGIC)" >&2
  exit 2
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# Comprobación temprana del tamaño real de la ranura OTA.
if STATUS="$(curl -sS --connect-timeout "$CONNECT_TIMEOUT" --max-time 10 \
      -u "$AUTH" "$BASE/api/v1/status" 2>/dev/null)"; then
  MAX="$(printf '%s' "$STATUS" | python3 -c \
    'import json,sys; print(json.load(sys.stdin)["ota"]["max"])' 2>/dev/null || true)"
  if [ -n "$MAX" ] && [ "$SIZE" -gt "$MAX" ]; then
    echo "ERROR: $SIZE bytes supera la ranura OTA ($MAX)" >&2
    exit 2
  fi
fi

echo ">> subiendo $FILE ($SIZE bytes) a $IP"
CODE="$(curl -sS --connect-timeout "$CONNECT_TIMEOUT" --max-time "$MAX_TIME" \
  -u "$AUTH" -H "Content-Type: application/octet-stream" \
  --data-binary @"$FILE" -o "$TMP/resp.json" -w '%{http_code}' \
  "$BASE/api/v1/ota" || true)"

if [ -z "$CODE" ]; then
  echo "ERROR: fallo de red al subir el firmware" >&2
  exit 1
fi
if [ "$CODE" != "200" ]; then
  echo "ERROR: HTTP $CODE" >&2
  cat "$TMP/resp.json" >&2 || true
  echo >&2
  exit 1
fi
if ! python3 - "$TMP/resp.json" <<'PY'
import json
import sys
try:
    data = json.load(open(sys.argv[1]))
except Exception as exc:
    sys.exit(f"respuesta no JSON: {exc}")
if data.get("ok") is not True:
    sys.exit(f"respuesta no OK: {data}")
PY
then
  exit 1
fi

cat "$TMP/resp.json"
echo
echo ">> OTA OK"
