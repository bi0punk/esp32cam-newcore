#!/usr/bin/env bash
# Verificación funcional de la cámara. Devuelve 0 solo si todo pasa.
# Uso: ./verify.sh [ip]   (o CAM_IP=... AUTH=usuario:clave)
set -uo pipefail

IP="${1:-${CAM_IP:-192.168.1.50}}"
AUTH="${AUTH:-admin:esp32cam}"
AUTH_USER="${AUTH%%:*}"
AUTH_PASS="${AUTH#*:}"
BASE="http://$IP"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
PASS=0
FAIL=0

ok()  { echo "  OK   $1"; PASS=$((PASS + 1)); }
bad() { echo "  FAIL $1"; FAIL=$((FAIL + 1)); }

http() {
  local out="$1"; shift
  curl -sS --connect-timeout 2 --max-time 10 \
    -o "$out" -w '%{http_code}' "$@" 2>"$TMP/curl.err" || true
}

check_code() {
  local name="$1" want="$2" got="$3"
  if [ "$got" = "$want" ]; then ok "$name"; else bad "$name (HTTP $got, esperado $want)"; fi
}

json_ok() {
  local name="$1" file="$2" script="$3"
  if python3 -c "$script" "$file" >/dev/null 2>&1; then ok "$name"; else bad "$name"; fi
}

echo "== Verificando $BASE"

C="$(http "$TMP/healthz.json" "$BASE/healthz")"
check_code "healthz (sin auth)" 200 "$C"
json_ok "healthz JSON" "$TMP/healthz.json" \
  'import json,sys; d=json.load(open(sys.argv[1])); assert d["status"] in ("ok","degraded") and "camera" in d'

C="$(http "$TMP/readyz.json" "$BASE/readyz")"
check_code "readyz" 200 "$C"
json_ok "readyz JSON" "$TMP/readyz.json" \
  'import json,sys; d=json.load(open(sys.argv[1])); assert d["ready"] is True and d["camera"] is True and d["hub"] is True'

C="$(http "$TMP/health.json" -u "$AUTH" "$BASE/api/v1/health")"
check_code "health API" 200 "$C"
json_ok "health JSON" "$TMP/health.json" \
  'import json,sys; d=json.load(open(sys.argv[1])); assert d["ready"] is True; assert d["camera"]["state"]=="ready" and d["hub"]["ready"] and "tasks" in d and "storage" in d'

C="$(http "$TMP/unauth.json" "$BASE/api/v1/status")"
check_code "status API (401 sin auth)" 401 "$C"

C="$(http "$TMP/status.json" -u "$AUTH" "$BASE/api/v1/status")"
check_code "status API (auth)" 200 "$C"
json_ok "status JSON completo" "$TMP/status.json" \
  'import json,sys; d=json.load(open(sys.argv[1])); assert d["ok"] is True; assert "camera" in d and "config" in d and "hub" in d; assert d["mqtt"]["running"] is True and d["mqtt"]["base"] and d["mqtt"]["client_id"].startswith("esp32cam-"); assert "state" in d["ota"] and "busy" in d["ota"]'

C="$(http "$TMP/config.json" -u "$AUTH" "$BASE/api/v1/config")"
check_code "config GET" 200 "$C"
json_ok "config sin secretos" "$TMP/config.json" \
  'import json,sys; c=json.load(open(sys.argv[1]))["config"]; assert "pass" not in c and "authPass" not in c and "mqttPass" not in c; assert "config_revision" in c'

C="$(http "$TMP/ui.html" -D "$TMP/ui.hdr" "$BASE/")"
check_code "UI raíz" 200 "$C"
if grep -qi '^Content-Security-Policy:' "$TMP/ui.hdr" && grep -q '<!doctype html>' "$TMP/ui.html"; then
  ok "UI con CSP"
else
  bad "UI con CSP"
fi

LOGIN_JSON="$(python3 -c 'import json,sys; print(json.dumps({"user":sys.argv[1],"pass":sys.argv[2]}))' "$AUTH_USER" "$AUTH_PASS")"
C="$(http "$TMP/login.json" -c "$TMP/cookies.txt" -H 'Content-Type: application/json' \
  -d "$LOGIN_JSON" "$BASE/api/v1/login")"
check_code "login" 200 "$C"
SID="$(awk '$6 == "sid" {print $7}' "$TMP/cookies.txt" 2>/dev/null | tail -n1)"
if [ -n "$SID" ]; then ok "cookie emitida"; else bad "cookie emitida"; fi

C="$(http "$TMP/session.json" -b "$TMP/cookies.txt" "$BASE/api/v1/status")"
check_code "status con cookie" 200 "$C"

C="$(http "$TMP/logout.json" -b "$TMP/cookies.txt" -c "$TMP/cookies.txt" \
  -X POST "$BASE/api/v1/logout")"
check_code "logout" 200 "$C"

C="$(http "$TMP/revoked.json" -H "Cookie: sid=$SID" "$BASE/api/v1/status")"
check_code "cookie revocada" 401 "$C"

# Una sesión revocada debe cerrar también su stream.
C="$(http "$TMP/login2.json" -c "$TMP/cookies2.txt" -H 'Content-Type: application/json' \
  -d "$LOGIN_JSON" "$BASE/api/v1/login")"
if [ "$C" = 200 ]; then
  START_MS="$(date +%s%3N)"
  curl -sS -m 6 -b "$TMP/cookies2.txt" -o "$TMP/revoke.mjpg" "$BASE:81/stream" 2>/dev/null &
  STREAM_PID=$!
  sleep 2
  http "$TMP/logout2.json" -b "$TMP/cookies2.txt" -c "$TMP/cookies2.txt" \
    -X POST "$BASE/api/v1/logout" >/dev/null
  wait "$STREAM_PID" 2>/dev/null || true
  END_MS="$(date +%s%3N)"
  ELAPSED=$((END_MS - START_MS))
  if [ -s "$TMP/revoke.mjpg" ] && [ "$ELAPSED" -lt 5000 ]; then
    ok "stream cerrado al revocar sesión ($ELAPSED ms)"
  else
    bad "stream cerrado al revocar sesión ($ELAPSED ms)"
  fi
else
  bad "login para prueba de revocación"
fi

C="$(http "$TMP/legacy.json" -u "$AUTH" "$BASE/status")"
check_code "status legacy" 200 "$C"

C="$(http "$TMP/invalid.json" -u "$AUTH" -H 'Content-Type: application/json' \
  -d '{"__verify_unknown__":1}' "$BASE/api/v1/config")"
check_code "config rechaza clave desconocida" 400 "$C"
json_ok "config error con campo" "$TMP/invalid.json" \
  'import json,sys; d=json.load(open(sys.argv[1])); assert d["ok"] is False and d["field"]=="__verify_unknown__"'

REV0="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["config"]["config_revision"])' "$TMP/status.json")"
FPS="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["config"]["fps"])' "$TMP/status.json")"
C="$(http "$TMP/noop.json" -u "$AUTH" -H 'Content-Type: application/json' \
  -d "{\"fps\":$FPS}" "$BASE/api/v1/config")"
check_code "config no-op" 200 "$C"
json_ok "config no-op persistido" "$TMP/noop.json" \
  'import json,sys; d=json.load(open(sys.argv[1])); assert d["ok"] is True and d["persisted"] is True'
C="$(http "$TMP/status2.json" -u "$AUTH" "$BASE/api/v1/status")"
REV1="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["config"]["config_revision"])' "$TMP/status2.json")"
if [ "$C" = 200 ] && [ "$REV0" = "$REV1" ]; then
  ok "revisión estable sin cambios"
else
  bad "revisión estable sin cambios ($REV0 -> $REV1, HTTP $C)"
fi

# Regresión: un POST con SOLO campos ROI debe persistirse (no descartarse).
read -r ROI_X ROI_Y ROI_W ROI_H <<EOF
$(python3 -c 'import json,sys; m=json.load(open(sys.argv[1]))["motion"]; print(m["roi_x"],m["roi_y"],m["roi_w"],m["roi_h"])' "$TMP/status2.json")
EOF
NEW_X=10; [ "$ROI_X" = "10" ] && NEW_X=20
C="$(http "$TMP/roi.json" -u "$AUTH" -H 'Content-Type: application/json' \
  -d "{\"motionRoiX\":$NEW_X,\"motionRoiY\":10,\"motionRoiW\":50,\"motionRoiH\":50}" "$BASE/api/v1/config")"
http "$TMP/status_roi.json" -u "$AUTH" "$BASE/api/v1/status" >/dev/null
json_ok "ROI solo se persiste" "$TMP/status_roi.json" \
  'import json,sys; s=json.load(open(sys.argv[1])); c=s["config"]; m=s["motion"]; assert c["motionRoiX"]=='"$NEW_X"' and c["motionRoiY"]==10 and c["motionRoiW"]==50 and c["motionRoiH"]==50 and m["roi_x"]=='"$NEW_X"''
http "$TMP/roi_restore.json" -u "$AUTH" -H 'Content-Type: application/json' \
  -d "{\"motionRoiX\":$ROI_X,\"motionRoiY\":$ROI_Y,\"motionRoiW\":$ROI_W,\"motionRoiH\":$ROI_H}" "$BASE/api/v1/config" >/dev/null

C="$(http "$TMP/snap.jpg" -D "$TMP/snap.hdr" -u "$AUTH" "$BASE/api/v1/snapshot")"
if [ "$C" = 200 ] && grep -qi '^Content-Type: image/jpeg' "$TMP/snap.hdr" \
   && python3 -c 'import sys; assert open(sys.argv[1],"rb").read(2)==b"\xff\xd8"' "$TMP/snap.jpg" 2>/dev/null; then
  ok "snapshot JPEG"
else
  bad "snapshot JPEG (HTTP $C)"
fi

C="$(http "$TMP/cap.jpg" -D "$TMP/cap.hdr" -u "$AUTH" "$BASE/capture")"
if [ "$C" = 200 ] && grep -qi '^Content-Type: image/jpeg' "$TMP/cap.hdr" \
   && python3 -c 'import sys; assert open(sys.argv[1],"rb").read(2)==b"\xff\xd8"' "$TMP/cap.jpg" 2>/dev/null; then
  ok "capture JPEG"
else
  bad "capture JPEG (HTTP $C)"
fi

curl -sS --connect-timeout 2 --max-time 4 -u "$AUTH" \
  -D "$TMP/stream.hdr" -o "$TMP/stream.bin" "$BASE:81/stream" 2>/dev/null || true
if grep -qi '^Content-Type: multipart/x-mixed-replace' "$TMP/stream.hdr" \
   && grep -aq -- '--123456789000000000000987654321' "$TMP/stream.bin"; then
  ok "stream MJPEG :81"
else
  bad "stream MJPEG :81"
fi

C="$(http "$TMP/reboot401.json" -X POST "$BASE/api/v1/reboot")"
check_code "reboot existe y exige auth" 401 "$C"
C="$(http "$TMP/factory401.json" -X POST "$BASE/api/v1/factory-reset")"
check_code "factory-reset existe y exige auth" 401 "$C"
C="$(http "$TMP/ota401.json" -X POST "$BASE/api/v1/ota")"
check_code "OTA exige auth" 401 "$C"

C="$(http "$TMP/metrics.txt" -u "$AUTH" "$BASE/api/v1/metrics")"
if [ "$C" = 200 ] && grep -q '^esp32cam_uptime_seconds ' "$TMP/metrics.txt"; then
  ok "métricas Prometheus"
else
  bad "métricas Prometheus (HTTP $C)"
fi

C="$(http "$TMP/logs.json" -u "$AUTH" "$BASE/api/v1/logs?lines=5")"
check_code "logs" 200 "$C"
C="$(http "$TMP/events.json" -u "$AUTH" "$BASE/api/v1/events")"
check_code "eventos" 200 "$C"

echo
echo "== $PASS OK, $FAIL fallo(s)"
[ "$FAIL" -eq 0 ] || exit 1
echo "TODO OK"
