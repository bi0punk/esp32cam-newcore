# API v1 — ESP32-CAM NewCore

Base: `http://<ip>/`. Autenticación por **cookie de sesión** (`POST /api/v1/login`) o
**HTTP Basic** en cualquier petición. Solo el login emite `Set-Cookie`; Basic no
crea sesión ni cookie y está pensado para scripts.

El **portal de rescate** (`ESP32CAM-XXXX`) usa el puerto 80: el API se detiene
antes de levantarlo y se reactiva al volver a STA. El portal se cierra solo tras
10 minutos sin conexión y reintenta la red guardada.

Cambiar `authUser`/`authPass` invalida todas las sesiones y cierra sus streams.
`POST /api/v1/logout` invalida la sesión actual; los streams asociados se
cierran en ≤2 s. Basic no crea sesión y sigue disponible para scripts.

En un equipo **nuevo**, las claves HTTP y del AP se generan al azar y se
muestran **solo por el puerto serie** en el primer arranque. Los equipos
migrados conservan sus credenciales. La clave del AP se puede rotar con
`apPass` (8–63).

```bash
# Login (guarda la cookie en cookies.txt)
curl -c cookies.txt -H 'Content-Type: application/json' \
     -d '{"user":"admin","pass":"CLAVE"}' http://<ip>/api/v1/login

# Peticiones autenticadas con cookie
curl -b cookies.txt http://<ip>/api/v1/status
```

Códigos: `200` OK · `400` parámetro inválido · `401` no autorizado · `429` demasiados intentos de login · `500` fallo interno · `503` sin slots de stream.

## Sesión

| Método | Ruta | Cuerpo | Respuesta |
|---|---|---|---|
| POST | `/api/v1/login` | `{"user","pass"}` | `{"ok":true,"user","expires"}` + `Set-Cookie` · `401` credenciales · `429` + `Retry-After: 60` tras 10 fallos/minuto |
| POST | `/api/v1/logout` | — | `{"ok":true}` + cookie caducada |

## Estado

| Método | Ruta | Descripción |
|---|---|---|
| GET | `/api/v1/status` | sistema + cámara + hub + motion + mqtt + config |
| GET | `/status` | compatibilidad con la UI antigua (plano) |
| GET | `/healthz` | público: liveness, siempre `200` con estado de cámara |
| GET | `/readyz` | público: readiness; `503` si cámara o hub no están listos |
| GET | `/api/v1/health` | autenticado: cámaras, hub, tareas, heap, NVS, MQTT y red |
| GET | `/api/v1/metrics` | Prometheus (`text/plain; version=0.0.4`) |
| GET | `/api/v1/logs?lines=N` | últimas líneas del ring (máx. 60) |
| GET | `/api/v1/events` | últimos 10 eventos de movimiento |

## Cámara

| Método | Ruta | Descripción |
|---|---|---|
| GET | `/api/v1/snapshot` | JPEG instantáneo (del hub si hay stream) |
| GET | `/capture` | alias de snapshot (compatibilidad) |
| GET | `/control?var=...&val=...` | compatibilidad; `val` debe ser un entero decimal exacto |
| GET | `/stream` (puerto 81) | MJPEG multipart |

## Configuración

`GET /api/v1/config` devuelve la configuración (sin contraseñas).
`POST /api/v1/config` acepta un objeto JSON parcial. La validación es
transaccional: se aplica sobre una copia y, si cualquier clave falla, no se
modifica ni la configuración en RAM ni la NVS. Las claves desconocidas o fuera
de rango devuelven `400` con el campo culpable:

```json
{"ok":false,"error":"variable o valor no valido","field":"quality"}
```

Las claves `motionRoiX/Y/W/H` se validan como conjunto. Los ajustes de sensor en
vivo (`special_effect`, `wb_mode`, `awb`, `aec`, `agc`, `bpc`, `wpc`, `lenc`,
`dcw`, `colorbar`, etc.) se aceptan y aplican, pero no se persisten.

### Persistencia

La configuración se guarda en NVS como registro versionado con revisión, tamaño
y CRC32. Se usan dos ranuras alternas (`cfgA`/`cfgB`): se escribe en la inactiva,
se relee para verificar y solo entonces se activa. Al arrancar se elige la
revisión válida más reciente.

- `GET /api/v1/config` y `/api/v1/status` incluyen `config_revision`,
  `persisted` y `storage_ok` dentro de `config`.
- `POST /api/v1/config` devuelve `config_revision`, `persisted`,
  `apply_status` (`applied` o `degraded`) y `framesize_effective`.
- Un cambio de `framesize` reinicia el driver y prueba un frame. Si el perfil
  nuevo no se aplica, se restaura el anterior y `apply_status` queda `degraded`.
- Si la escritura o su verificación fallan, responde `500`, conserva la
  revisión anterior y no anuncia reinicio.
- En el primer arranque con el esquema v1 se migra automáticamente y se
  conservan las claves v1 como respaldo para un rollback al firmware 2.0.0.
  Los cambios posteriores viven solo en el registro nuevo.

`config_source` indica de dónde salió la configuración efectiva (`record`,
`legacy`, `defaults` o `unknown`) y `legacy_backup` confirma que el respaldo v1
sigue presente.

### Rollback al firmware 2.0.0

1. Flashear el binario 2.0.0 en `0x10000` (o por OTA).
2. El firmware antiguo lee las claves v1 conservadas, que reflejan la
   configuración previa a la migración.
3. Los cambios hechos con el esquema nuevo no se importan al volver atrás.
   Anotarlos antes del rollback y reaplicarlos por UI/API después.
4. Al regresar al firmware nuevo, se vuelve a elegir el registro `cfgA`/`cfgB`
   válido de mayor revisión, que conserva los cambios del esquema nuevo.

Si `config_source` es `unknown`, el firmware nuevo no sobrescribe la NVS: usa
defaults en RAM y deja el diagnóstico visible. Recuperar acceso por USB/consola
y decidir entre migrar manualmente o ejecutar `reset si`.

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

## Estado de cámara

`GET /api/v1/status` incluye un objeto `camera` con el estado publicado por el
propietario del driver:

| Campo | Significado |
|---|---|
| `ready` | captura operativa en este momento |
| `state` | `initializing`, `ready`, `recovering` o `degraded` |
| `pid` | PID del sensor (`-1` si no se pudo leer) |
| `generation` | se incrementa en cada inicialización correcta |
| `next_retry_ms` | tiempo restante hasta el próximo reintento (0 = ninguno) |
| `psram`, `fb_count` | capacidades reales usadas por el driver |
| `framesize_effective`, `quality_effective` | ajustes que el sensor aceptó |
| `frames`, `failures`, `error` | contadores y último diagnóstico |

Los ajustes solicitados siguen en `config`; los efectivos permiten detectar una
aplicación degradada. Si el sensor rechaza una resolución, la API revierte también
el valor persistido para que `config.framesize` coincida con el efectivo. No se
expone ningún puntero al driver.

## FrameHub

`GET /api/v1/status` incluye `hub` con `fps`, `published`, `delivered`,
`drops`, `age_ms`, `clients` y `target`. `delivered` cuenta frames entregados a
clientes (puede superar `published` con varios clientes); `age_ms` es la edad
del frame retenido para snapshot.

- `GET /stream` admite hasta 3 clientes simultáneos; el cuarto recibe `503` con
  JSON (`too many clients`/`no slots`). Una sesión sin frames durante 10 s se
  cierra.
- `GET /api/v1/snapshot` y `/capture` reutilizan el frame del hub solo si tiene
  ≤1,5 s; en caso contrario capturan directamente. Si la cámara está degradada,
  responden `503` con `state`, `next_retry_ms` y `Retry-After: 2`.

## Salud y readiness

- `/healthz` es **liveness**: responde `200` mientras el loop atiende; incluye el
  estado de cámara pero no falla por ella.
- `/readyz` es **readiness**: `200` solo si cámara y FrameHub están listos;
  `503` en caso contrario, con `Retry-After: 2`. MQTT es opcional y no afecta.
- `/api/v1/health` (autenticado) detalla cámara, hub, `snapshot_age_ms`,
  palabras libres de stack (`tasks`), heap libre/mínimo/máximo bloque, NVS
  (`storage`) y red. `mqtt.optional=true` documenta que su caída no bloquea la
  captura.

## Acciones

| Método | Ruta | Descripción |
|---|---|---|
| POST | `/api/v1/reboot` | reinicia |
| POST | `/api/v1/factory-reset` | borra NVS y reinicia |
| POST | `/api/v1/ota` | cuerpo binario (`application/octet-stream`), máx. 1,9 MB |
| POST | `/api/v1/motion/test` | dispara un evento sintético |

## OTA

`POST /api/v1/ota` recibe una imagen de aplicación (`0x10000`, no la merged) en
una tarea asíncrona: el API sigue respondiendo y el progreso aparece en
`status.ota` (`state`, `busy`, `written`, `total`, `error`).

- Se valida la ranura inactiva y que el tamaño no la supere.
- Se exige magic ESP32 (`0xE9`); una imagen merged se rechaza por tamaño.
- `X-Firmware-SHA256: <hex>` es opcional; si se envía, la actualización se
  aborta cuando no coincide. La respuesta incluye `sha256` y `partition`.
- Un segundo intento concurrente recibe `503` con `Retry-After`.
- Estados: `receiving`, `verifying`, `success`, `error`. Tras el éxito se
  reinicia en la ranura nueva; conservar recuperación USB hasta validar el
  arranque.

## MQTT

Topics según `mqttBase`. Un equipo nuevo usa una base única
(`esp32cam-XXXXXX`); los equipos migrados conservan su base anterior
(habitualmente `esp32cam`). `status.mqtt` publica `base` y `client_id`.

| Topic | Payload |
|---|---|
| `esp32cam/availability` | `online` / `offline` (LWT, retained) |
| `esp32cam/state` | JSON de estado (retained, cada 10 s) |
| `esp32cam/snapshot` | JPEG (bajo demanda o cada `mqttSnapInterval`) |
| `esp32cam/event` | `{"motion":true,"ratio":N,"ts":S,"uptime_ms":MS,"boot_id":ID,"seq":N}` |
| `esp32cam/motion` | `ON` (Home Assistant lo apaga a los 10 s) |
| `esp32cam/cmd` | comandos JSON |

La conexión, callbacks y publicaciones corren en una tarea MQTT propia. Cambiar
host, base o credenciales reinicia el cliente desde esa tarea. Los eventos usan
una cola de 8 con TTL de 30 s; al llenarse se descarta el más antiguo. El estado
`mqtt` publica `running`, `connected`, `boot_id`, `event_seq`, `queued` y
`dropped`, también expuestos en `/api/v1/metrics`.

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

Descubrimiento en `homeassistant/<componente>/esp32cam/<objeto>/config` (retained):
sensores, binarios, switch, select, números, botones y cámara.
