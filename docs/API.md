# API v1

Base: `http://<ip>/`. Autenticación por **cookie de sesión** (`POST /api/v1/login`)
o **HTTP Basic** en cualquier petición. Solo el login emite `Set-Cookie`; Basic no
crea sesión y está pensado para scripts.

El **portal de rescate** (`ESP32CAM-XXXX`) usa el puerto 80: el API se detiene
antes de levantarlo y se reactiva al volver a la red guardada. Se cierra a los
10 minutos sin uso. Cambiar `authUser`/`authPass` invalida todas las sesiones y
cierra sus streams.

```bash
# Login (guarda la cookie en cookies.txt)
curl -c cookies.txt -H 'Content-Type: application/json' \
     -d '{"user":"admin","pass":"CLAVE"}' http://<ip>/api/v1/login

# Petición autenticada con cookie
curl -b cookies.txt http://<ip>/api/v1/status
```

Códigos: `200` OK · `400` parámetro inválido · `401` no autorizado · `429`
demasiados intentos de login · `500` fallo interno · `503` sin slots de stream o
recurso no disponible.

## Sesión

| Método | Ruta | Cuerpo | Respuesta |
|---|---|---|---|
| POST | `/api/v1/login` | `{"user","pass"}` | `{"ok":true,"user","expires"}` + `Set-Cookie` · `401` credenciales · `429` + `Retry-After: 60` tras 10 fallos/minuto |
| POST | `/api/v1/logout` | — | `{"ok":true}` + cookie caducada |

## Estado y salud

| Método | Ruta | Descripción |
|---|---|---|
| GET | `/api/v1/status` | sistema, `camera`, `hub`, `motion`, `mqtt`, `ota`, `config` |
| GET | `/status` | compatibilidad con la UI antigua (plano) |
| GET | `/healthz` | público: liveness (`200` mientras el loop atiende) |
| GET | `/readyz` | público: `200` solo si cámara y FrameHub están listos; si no `503` + `Retry-After: 2` |
| GET | `/api/v1/health` | autenticado: cámara, hub, stacks, heap, NVS, MQTT y red |
| GET | `/api/v1/metrics` | Prometheus (`text/plain; version=0.0.4`) |
| GET | `/api/v1/logs?lines=N` | últimas líneas del ring (máx. 60) |
| GET | `/api/v1/events` | últimos 10 eventos de movimiento |

En `camera`: `ready`, `state` (`initializing`/`ready`/`recovering`/`degraded`),
`pid`, `generation`, `next_retry_ms`, `psram`, `fb_count`, `framesize_effective`,
`quality_effective`, `frames`, `failures`, `error`.
En `hub`: `fps`, `published`, `delivered`, `drops`, `age_ms`, `clients`, `target`.

## Cámara

| Método | Ruta | Descripción |
|---|---|---|
| GET | `/api/v1/snapshot` | JPEG; reutiliza el frame del hub si tiene ≤1,5 s, si no captura directo; `503` si la cámara no está disponible |
| GET | `/capture` | alias de snapshot (compatibilidad) |
| GET | `/control?var=...&val=...` | compatibilidad; `val` entero decimal exacto; validado |
| GET | `/stream` (puerto 81) | MJPEG multipart; máx. 3 clientes (el cuarto recibe `503`); sin frames 10 s cierra |

## Configuración

`GET /api/v1/config` devuelve la configuración (sin contraseñas).
`POST /api/v1/config` acepta un objeto JSON parcial y es **transaccional**: si
cualquier clave falla no cambia nada y responde `400` con el campo culpable:

```json
{"ok":false,"error":"variable o valor no valido","field":"quality"}
```

Respuesta correcta: `{"ok":true,"reboot_required":bool,"config_revision":N,
"persisted":true,"apply_status":"applied"|"degraded","framesize_effective":N}`.
Si el sensor rechaza una resolución se restaura el perfil anterior y se persiste
el valor efectivo. Los ajustes de sensor en vivo (`special_effect`, `wb_mode`,
`awb`, `aec`, `agc`, `bpc`, `wpc`, `lenc`, `dcw`, `colorbar`, etc.) se aplican
pero no se persisten. La configuración se guarda en NVS con doble ranura y CRC;
un fallo de escritura devuelve `500` y conserva la revisión anterior.

| Clave | Tipo | Rango |
|---|---|---|
| `framesize` | int | 0–13 |
| `quality` | int | 0–63 (menor = más calidad) |
| `fps` | int | 1–25 |
| `brightness`, `contrast`, `saturation` | int | −2–2 |
| `hmirror`, `vflip` | 0/1 | — |
| `led_enabled` | 0/1 | — |
| `led_intensity` | int | 0–255 |
| `hostname` | string | 1–31, letras/números/guion (requiere reinicio) |
| `ssid` | string | 1–32 (requiere reinicio) |
| `pass` | string | 0–63 (requiere reinicio) |
| `authUser` | string | 3–31 |
| `authPass` | string | 4–63 |
| `apPass` | string | 8–63 (portal de rescate) |
| `motionEnabled` | 0/1 | — |
| `motionSensitivity` | int | 1–100 |
| `motionCooldown` | int | 1–300 s |
| `motionRoiX/Y` | int | 0–95 (`X+W ≤ 100`) |
| `motionRoiW/H` | int | 5–100 (`X+W ≤ 100`) |
| `mqttEnabled` | 0/1 | — |
| `mqttHost` | string | 0–63 |
| `mqttPort` | int | 1–65535 |
| `mqttUser`, `mqttPass` | string | ≤31 / ≤63 |
| `mqttBase` | string | 1–31, un nivel (`A-Za-z0-9_-`) |
| `mqttDisc` | 0/1 | — |
| `mqttDiscPrefix` | string | 1–31, un nivel (`A-Za-z0-9_-`) |
| `mqttDevName` | string | 1–31 |
| `mqttSnapInterval` | int | 0–3600 s |
| `otaArduino` | 0/1 | experimental |

## Acciones

| Método | Ruta | Descripción |
|---|---|---|
| POST | `/api/v1/reboot` | reinicia |
| POST | `/api/v1/factory-reset` | borra la NVS, regenera credenciales y reinicia |
| POST | `/api/v1/ota` | cuerpo binario (`application/octet-stream`), máx. 1,9 MB |
| POST | `/api/v1/motion/test` | dispara un evento de movimiento sintético |

## OTA

`POST /api/v1/ota` recibe una imagen de aplicación (`0x10000`, no la merged) y la
procesa en una tarea asíncrona; el progreso aparece en `status.ota` (`state`,
`busy`, `written`, `total`, `error`).

- Valida la ranura inactiva, el tamaño y el magic ESP32 (`0xE9`).
- `X-Firmware-SHA256: <hex>` es opcional; si se envía, aborta si no coincide.
- Un segundo intento concurrente recibe `503` con `Retry-After`.
- Al terminar correctamente reinicia en la ranura nueva; conservar el rescate
  USB hasta validar el arranque.

## MQTT

Topics según `mqttBase`. Un equipo nuevo usa una base única derivada de la MAC
(`esp32cam-XXXXXX`); los equipos migrados conservan su base anterior. Si dos
cámaras comparten base, cambiar `mqttBase` en una de ellas y retirar los topics
retenidos antiguos (`mosquitto_pub -r -n -t '<topic>'`).

| Topic | Payload |
|---|---|
| `<base>/availability` | `online` / `offline` (LWT, retained) |
| `<base>/state` | JSON de estado (retained, cada 10 s) |
| `<base>/snapshot` | JPEG (bajo demanda o cada `mqttSnapInterval` s) |
| `<base>/event` | `{"motion":true,"ratio":N,"ts":S,"uptime_ms":MS,"boot_id":ID,"seq":N}` |
| `<base>/motion` | `ON` (Home Assistant lo apaga a los 10 s) |
| `<base>/cmd` | comandos JSON |

Comandos:

```json
{"led": true}
{"resolution": 6}
{"quality": 16}
{"fps": 15}
{"snapshot": true}
{"reboot": true}
{"state": true}
```

Descubrimiento en `<mqttDiscPrefix>/<componente>/<mqttBase>/<objeto>/config`
(retained): sensores, binarios, switch, select, números, botones y cámara.
