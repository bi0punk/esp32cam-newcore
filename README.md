# ESP32-CAM Firmware

[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-ESP32-blue)
![Core](https://img.shields.io/badge/arduino--esp32-3.3.10-orange)
![Version](https://img.shields.io/badge/version-2.1.2-orange)

Firmware modular para la **AI Thinker ESP32-CAM** (OV2640, 4 MB flash, 4 MB PSRAM):
stream MJPEG multi-cliente, OTA, API autenticada, UI web y métricas Prometheus.

## Estado del proyecto

| Fase | Contenido | Estado |
|---|---|---|
| F0 | Baseline y script de verificación | ✅ |
| F1 | Núcleo: WiFi + portal cautivo, auth, API v1, consola serie | ✅ |
| F2 | OTA (app0/app1), subida web y rollback | ✅ |
| F3 | FrameHub: productor único, 3 clientes, captura instantánea | ✅ |
| F4 | TWDT, métricas Prometheus, logs en RAM, reset reason | ✅ |
| F5 | UI completa (SPA, login con sesión, ajustes, OTA, logs) | ✅ |
| F6 | MQTT / Home Assistant con autodescubrimiento | ✅ |
| F7 | Detección de movimiento + ROI | ✅ |
| F8 | Revisión, CI, documentación y release 2.0.0 | ✅ |
| 2.1.0 | Portal seguro, sesiones, MQTT en tarea, OTA asíncrona y credenciales únicas | ✅ |
| 2.1.1 | Sin credenciales por defecto, historial purgado, parada HTTP coordinada | ✅ |
| 2.1.2 | Fix ROI, login con límite de intentos, config transaccional, stream tras HTTPS | ✅ |

## Documentación

- [API v1 completa](docs/API.md) — endpoints, configuración y MQTT.
- [Credenciales](docs/CREDENTIALS.md) — provisioning local y rotación.
- [Seguridad](docs/SECURITY.md) — HTTPS/MQTT por gateway, VLAN y límites.
- [CHANGELOG](CHANGELOG.md) — historial de versiones.

## Instalación rápida

```bash
git clone https://github.com/bi0punk/esp32cam-newcore.git
cd esp32cam-newcore
./tools/install_toolchain.sh   # core, librerías y cámara fijados
./build.sh flash               # compila y flashea por USB (115200)
./verify.sh <ip>               # pruebas funcionales
```

Tras el primer flasheo, las actualizaciones se hacen por OTA:

```bash
./ota.sh build/esp32cam-newcore.ino.bin <ip>
```

Equipos **nuevos**: las claves HTTP y del AP se generan al azar y se muestran
solo por el puerto serie en el primer arranque. El **WiFi no viene preconfigurado**:
si no hay red guardada, la placa abre el portal cautivo `ESP32CAM-XXXX`
(clave del AP en el puerto serie) en `http://192.168.4.1` para introducir SSID y
contraseña; también por consola: `wifi <ssid> <clave>`. Los equipos migrados
conservan sus credenciales; las de fábrica históricas son **admin / esp32cam**.


## Qué incluye esta versión

- **Arranque sin bucles**: si la cámara falla no reinicia; sirve diagnóstico por web y serie.
- **WiFi no bloqueante** con reintentos y **portal cautivo** si no conecta
  (red `ESP32CAM-XXXX`, WPA2 con la clave del AP, web en `http://192.168.4.1`; se
  cierra tras 10 min sin uso y reintenta la red guardada).
- **mDNS** `esp32cam.local` (requiere `avahi` en el PC).
- **Autenticación**: login con sesión (cookie `HttpOnly`, 12 h, hasta 4 sesiones) y
  **HTTP Basic** para scripts. La cookie se comparte entre puertos, así el `<img>`
  del stream no vuelve a pedir credenciales.
- **UI SPA** (ES, oscuro/claro con acento naranja): En vivo, Cámara, Red, Sistema,
  Movimiento y Integraciones; router por hash, toasts, sparkline de FPS y responsive.
- **API v1** con validación estricta y respuestas 400 en vez de 500.
- **Sin endpoints de depuración** (`/reg`, `/greg`, `/xclk`, `/pll`, `/bmp` eliminados).
- **Cámara**: VGA, 2 framebuffers en PSRAM (`GRAB_LATEST`), *fallback* a DRAM,
  health-check cada 30 s y auto-reinicio tras 3 fallos.
- **FrameHub**: un productor único copia el último JPEG a cada cliente (hasta 3),
  con descarte de frames para clientes lentos, *handlers* asíncronos (varios streams
  simultáneos) y `/capture` servido desde el último frame.
- **LED flash** con contador de clientes y apagado de seguridad a los 5 minutos.
- **Consola serie** de recuperación (WiFi, hostname, credenciales, reset).
- **CI** en GitHub Actions: compila el firmware en cada push y publica el artefacto.
- **Observabilidad**: `/healthz`, `/api/v1/metrics` (Prometheus), `/api/v1/logs`
  (ring de 60 líneas en RAM), contador de arranques, motivo de reinicio y heap mínimo.
- **Watchdog**: TWDT de 30 s sobre el bucle principal y el productor de frames.
- **MQTT / Home Assistant**: cliente con LWT, reconexión, `state`/`cmd`/`snapshot`
  y autodescubrimiento (sensores, switch LED, resolución, calidad/FPS, botones y cámara).
- **Detección de movimiento**: diferencia de frames a 1/8 (80×60 en VGA), ROI,
  histéresis y enfriamiento; evento MQTT + snapshot y `binary_sensor` en HA.
- **Configuración persistente** en NVS (guardado diferido para no desgastar la flash).

## Rendimiento medido

| Prueba | Resultado |
|---|---|
| 1 stream VGA (q14, 15 fps objetivo) | ~14 fps, ~350 KB/s |
| 3 streams simultáneos QVGA | 11 / 12,6 / 9,2 fps por cliente |
| 3 streams simultáneos VGA | ~4 fps por cliente (enlace saturado) |
| `/capture` con 3 streams | ~110 ms (instantáneo del hub) |
| 4º cliente | HTTP 503 limpio |
| Enlace | 802.11n, canal 6, RSSI −64…−72 dBm, ~2,4–3 Mbps |

> El límite práctico es el enlace WiFi, no la CPU. Para varios espectadores usa
> QVGA (320×240) o baja `fps`; para uno solo, VGA se ve bastante mejor.

## Uso

```
UI:        http://<ip>/            usuario admin / clave esp32cam
Stream:    http://<ip>:81/stream
Captura:   http://<ip>/capture
Estado:    http://<ip>/status          (compatibilidad v1)
API:       http://<ip>/api/v1/status
Salud:     http://<ip>/healthz         (sin auth, mínimo)
```

MJPEG en reproductor externo:

```bash
ffplay -fflags nobuffer -flags low_delay -framedrop \
  -headers "Authorization: Basic YWRtaW46ZXNwMzJjYW0=" \
  http://192.168.1.50:81/stream
```

## API v1

| Método | Ruta | Descripción |
|---|---|---|
| POST | `/api/v1/login` | inicia sesión (cookie `sid`) |
| POST | `/api/v1/logout` | cierra la sesión |
| GET | `/api/v1/status` | estado del sistema + cámara + configuración |
| GET | `/api/v1/config` | configuración actual (sin secretos) |
| POST | `/api/v1/config` | actualización parcial JSON, validada |
| GET | `/api/v1/snapshot` | JPEG instantáneo |
| POST | `/api/v1/reboot` | reiniciar |
| POST | `/api/v1/factory-reset` | reset de fábrica |
| GET | `/api/v1/metrics` | métricas Prometheus |
| GET | `/api/v1/logs?lines=N` | últimas líneas de log (máx. 60) |
| GET | `/api/v1/events` | últimos eventos de movimiento |
| POST | `/api/v1/motion/test` | dispara un evento sintético (pruebas) |
| GET | `/stream` (:81) | MJPEG multipart |

Ejemplo:

```bash
curl -u admin:esp32cam -H 'Content-Type: application/json' \
     -d '{"framesize":10,"quality":14}' \
     http://192.168.1.50/api/v1/config
```

## Observabilidad

```bash
curl -u admin:esp32cam http://<ip>/api/v1/metrics
curl -u admin:esp32cam 'http://<ip>/api/v1/logs?lines=40'
```

Métricas: uptime, heap libre/mínimo, PSRAM, RSSI, estado de cámara, frames,
fallos, fps del hub, publicados, drops, clientes, motivo de reinicio y arranques.
La UI incluye un panel "Sistema" con uptime, reset, heap mínimo y visor de logs.

## MQTT / Home Assistant

Se configura desde **Integraciones** en la UI o por API:

```bash
curl -u admin:CLAVE -H 'Content-Type: application/json' \
  -d '{"mqttEnabled":1,"mqttHost":"192.168.1.10","mqttPort":1883,
       "mqttUser":"user","mqttPass":"pass","mqttBase":"esp32cam",
       "mqttDisc":1,"mqttSnapInterval":0}' \
  http://<ip>/api/v1/config
```

Topics:

| Topic | Contenido |
|---|---|
| `<base>/availability` | `online` / `offline` (LWT, retained) |
| `<base>/state` | JSON con ip, rssi, heap, psram, uptime, fps, clientes, drops, resolución, calidad, LED, cámara |
| `<base>/snapshot` | JPEG bajo demanda (o cada `mqttSnapInterval` s) |
| `<base>/cmd` | Comandos JSON |

Un equipo nuevo usa una base única `esp32cam-XXXXXX`; los equipos migrados
conservan su base anterior. Si dos cámaras comparten base, seguir
[docs/HA_MIGRATION.md](docs/HA_MIGRATION.md). Los eventos incluyen `boot_id`,
`seq` y `uptime_ms` para deduplicar en el receptor.

Comandos:

```bash
mosquitto_pub -h HOST -t esp32cam/cmd -m '{"led":true}'
mosquitto_pub -h HOST -t esp32cam/cmd -m '{"resolution":6,"quality":16}'
mosquitto_pub -h HOST -t esp32cam/cmd -m '{"fps":15}'
mosquitto_pub -h HOST -t esp32cam/cmd -m '{"snapshot":true}'
mosquitto_pub -h HOST -t esp32cam/cmd -m '{"reboot":true}'
```

Descubrimiento HA (`homeassistant/...`, retained): sensores RSSI/FPS/heap/uptime/
clientes/drops, binario de cámara, switch del LED, select de resolución, números de
calidad y FPS, botones de captura/reinicio y cámara por snapshot.

> Para pruebas puede usarse un broker temporal en la LAN; en producción apunta al
> Mosquitto de Home Assistant.

## Detección de movimiento

Se activa desde la vista **Movimiento** o por API:

```bash
curl -u admin:CLAVE -H 'Content-Type: application/json' \
  -d '{"motionEnabled":1,"motionSensitivity":60,"motionCooldown":10,
       "motionRoiX":0,"motionRoiY":0,"motionRoiW":100,"motionRoiH":100}' \
  http://<ip>/api/v1/config
```

- Analiza a 2 fps: usa el último frame del hub si hay stream; si no, captura.
- Sensibilidad 1–100 (umbral de píxeles cambiados), enfriamiento y ROI en %.
- Al detectar: evento en `<base>/event`, `ON` en `<base>/motion` (HA lo apaga a los 10 s),
  snapshot a `<base>/snapshot` e historial en `/api/v1/events`.
- Prueba rápida sin moverte: `POST /api/v1/motion/test`.

## Consola serie (115200)

```
status                  estado general
wifi <ssid> <pass>      guardar red y reiniciar
host <nombre>           cambiar hostname
auth <usuario> <clave>  cambiar credenciales HTTP
reboot                  reiniciar
reset si                reset de fábrica
```

## OTA (actualización por red)

- Partición `min_spiffs`: **1,9 MB** por ranura (`app0`/`app1`) + 128 KB SPIFFS.
  La app ocupa ~1,18 MB, por lo que hay margen.
- **OTA web** (soportado): sube el `.bin` de la app desde la UI o con `ota.sh`.
- El firmware se escribe en la ranura inactiva y se reinicia; si la subida falla,
  la versión en ejecución no se toca.

```bash
./ota.sh build/esp32cam-newcore.ino.bin 192.168.1.50
```

- **ArduinoOTA** (`espota.py`/IDE): implementado pero **experimental** y desactivado
  por defecto. Activar con `{"otaArduino":1}` y reiniciar. En esta placa la
  autenticación resultó intermitente; usa OTA web como vía principal.
- Rollback: `release/v2.0.0-dev.bin` está en el repo para volver por OTA.

## Migración desde v1 (una sola vez por USB)

```bash
./build.sh flash    # escribe bootloader+tabla+app; conserva NVS y configuración
```

## Compilar y flashear

El toolchain está fijado en `tools/toolchain.json` (Arduino CLI, core, librerías,
cámara, placa y particiones). `build.sh` compila en una carpeta temporal llamada
`esp32cam-newcore`, regenera la UI y publica `build/manifest.json` con commit,
versión, tamaños y SHA-256.

```bash
./tools/install_toolchain.sh   # instala exactamente lo fijado en el manifiesto
./build.sh                     # compila y genera build/manifest.json
python3 tools/check_manifest.py build/manifest.json
./build.sh flash               # compila y flashea a 115200
./verify.sh <ip>               # pruebas funcionales (auth, captura, stream)
```

Para entregar fuentes:

```bash
./tools/package.sh             # release/esp32cam-newcore-src.zip con carpeta canónica
```

CI compila desde ese ZIP, verifica los hashes y publica firmware + manifiesto +
ZIP fuente como artefactos.

Flasheo manual:

```bash
esptool --port /dev/ttyUSB0 --baud 115200 \
  write_flash 0x0 build/esp32cam-newcore.ino.merged.bin
```

> A 460800 el enlace CH340 de esta placa falla de forma intermitente: usar **115200**.

## Resistencia

Para validar 24 h o 72 h con carga de stream, snapshots, LED y cortes de red:

```bash
CAM_IP=<ip> AUTH='usuario:clave' \
  python3 tools/resistance.py --hours 24 --interval 10 --streams 1 \
    --led-every 600 --snapshot-every 60 --out resistance/24h
```

Criterios, logs y comandos de corte: [docs/RESISTANCE.md](docs/RESISTANCE.md).

## Estructura

```
esp32cam-newcore.ino     arranque y orquestación
app_config.h        versión, pines, límites, valores por defecto
config_data.h       estructura de configuración sin dependencias
config_validate.*   validación pura (API, consola, MQTT y tests host)
config_record.*     registro versionado con CRC para NVS
config_store.*      persistencia doble cfgA/cfgB + migración v1
net_wifi.*          WiFi no bloqueante, mDNS y portal cautivo
camera_service.*    init/probe/fallback, ajustes de sensor, health-check
http_server.*       API/UI (:80), stream (:81), auth, validación
led.*               LED flash con refcount y seguridad
console.*           consola serie de recuperación
web/index.html      UI (se embebe en ui_index.h con tools/gen_ui.py)
tools/              toolchain, build, manifiesto y resistencia 24/72 h
tests/              tests host de validación/registro y DOM (Playwright)
```

## Limitaciones conocidas (siguiente fase)

- **Ancho de banda**: el enlace WiFi limita el total a ~2,5 Mbps; con 3 clientes VGA
  el reparto es justo pero a ~4 fps. Para 3 clientes, usar QVGA.
- **Sin TLS**: Basic auth viaja en claro; pensado para LAN de confianza (v3).
- **ArduinoOTA experimental** (desactivado por defecto); OTA web es la vía soportada.
- Sin MQTT/Home Assistant ni detección de movimiento (F6/F7).
- MQTT sin TLS (pensado para LAN); TLS queda para más adelante.
- La detección trabaja sobre el JPEG a 1/8; con cambios fuertes de luz conviene
  ajustar sensibilidad o reducir el ROI.
- La UI es una base funcional; el rediseño completo llega en F5.

## Rollback a v1

```bash
cd ~/esp32cam
esptool --port /dev/ttyUSB0 --baud 115200 \
  write_flash 0x0 build/esp32cam.ino.merged.bin
```
