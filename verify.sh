#!/usr/bin/env bash
# Verificación funcional de la v2.
set -uo pipefail
IP="${1:-192.168.1.15}"
AUTH="${AUTH:-admin:esp32cam}"
FAIL=0

check() {
  local name="$1"; shift
  if "$@" >/dev/null 2>&1; then
    echo "  OK   $name"
  else
    echo "  FAIL $name"; FAIL=1
  fi
}

echo "== Verificando $IP"
check "healthz (sin auth)"      curl -fsS --max-time 5 "http://$IP/healthz"
check "status API (401 bloquea)" bash -c "! curl -fsS --max-time 5 'http://$IP/api/v1/status'"
check "status API (auth)"       curl -fsS --max-time 5 -u "$AUTH" "http://$IP/api/v1/status"
check "healthz con auth"        curl -fsS --max-time 5 -u "$AUTH" "http://$IP/healthz"
check "UI autenticada"          curl -fsS --max-time 8 -u "$AUTH" "http://$IP/"
check "captura JPEG"            bash -c "curl -fsS --max-time 10 -u '$AUTH' 'http://$IP/capture' -o /tmp/cam.jpg && file /tmp/cam.jpg | grep -q JPEG"
check "snapshot API"            bash -c "curl -fsS --max-time 10 -u '$AUTH' 'http://$IP/api/v1/snapshot' -o /tmp/snap.jpg && file /tmp/snap.jpg | grep -q JPEG"
check "stream :81"              bash -c "curl -fsS --max-time 4 -u '$AUTH' 'http://$IP:81/stream' -o /tmp/stream.mjpg; [ \$(grep -c $'\xff\xd8' /tmp/stream.mjpg 2>/dev/null || echo 0) -gt 0 ] || [ -s /tmp/stream.mjpg ]"
check "info hub"                bash -c "curl -fsS --max-time 5 -u '$AUTH' 'http://$IP/api/v1/status' | grep -q '\"hub\"'"
check "info motion"             bash -c "curl -fsS --max-time 5 -u '$AUTH' 'http://$IP/api/v1/status' | grep -q '\"motion\"'"
check "info MQTT"               bash -c "curl -fsS --max-time 5 -u '$AUTH' 'http://$IP/api/v1/status' | grep -q '\"mqtt\"'"
check "info OTA"                bash -c "curl -fsS --max-time 5 -u '$AUTH' 'http://$IP/api/v1/status' | grep -q '\"ota\"'"

echo
if [ "$FAIL" -eq 0 ]; then echo "TODO OK"; else echo "HAY FALLOS"; fi
exit "$FAIL"
