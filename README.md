# ESP32-CAM Firmware (NewCore)

[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
![Platform](https://img.shields.io/badge/platform-ESP32-blue)
![Core](https://img.shields.io/badge/arduino--esp32-3.3.10-orange)
![Version](https://img.shields.io/badge/version-2.1.2-orange)

Firmware modular para la **AI Thinker ESP32-CAM** (OV2640, 4 MB flash, 4 MB PSRAM):
stream MJPEG multi-cliente, OTA, UI web, API autenticada, MQTT/Home Assistant y
detección de movimiento.

## Características

- **Vídeo**: stream MJPEG hasta 3 clientes simultáneos (FrameHub con descarte justo)
  y captura JPEG instantánea.
- **UI web SPA** en español: En vivo, Cámara, Red, Sistema, Movimiento e Integraciones;
  tema oscuro/claro y diseño responsive.
- **Red**: WiFi con reconexión automática, portal cautivo `ESP32CAM-XXXX` y mDNS
  (`esp32cam.local`).
- **Seguridad**: login con sesión (cookie 12 h) y HTTP Basic para scripts; límite
  de intentos de login.
- **OTA web** sobre particiones A/B (`app0`/`app1`) con verificación SHA-256 opcional.
- **Configuración** persistente en NVS, transaccional (doble ranura + CRC).
- **MQTT / Home Assistant**: LWT, reconexión y autodescubrimiento (sensores, LED,
  resolución, botones, cámara por snapshot y movimiento).
- **Movimiento**: diferencia de frames a baja resolución con ROI, sensibilidad,
  histéresis y eventos MQTT.
- **Observabilidad**: `/healthz`, `/readyz`, `/api/v1/metrics` (Prometheus),
  `/api/v1/logs`, watchdog y auto-recuperación de cámara.
- **Consola serie** de recuperación (WiFi, hostname, credenciales, reset).

## Instalación

```bash
git clone https://github.com/bi0punk/esp32cam-newcore.git
cd esp32cam-newcore
./tools/install_toolchain.sh   # core, librerías y cámara fijados
./build.sh flash               # compila y flashea por USB (115200)
./verify.sh <ip>               # pruebas funcionales
```

Actualizaciones posteriores por OTA:

```bash
./ota.sh build/esp32cam-newcore.ino.bin <ip>
```

Los binarios publicados están en
[GitHub Releases](https://github.com/bi0punk/esp32cam-newcore/releases):
`vX.Y.Z-merged.bin` para flasheo USB en `0x0` y `vX.Y.Z.bin` para OTA.

> El CH340 de la AI Thinker falla de forma intermitente a 460800: usar **115200**.

## Primer arranque

- Las claves HTTP y del AP se generan al azar y se muestran **solo por el puerto
  serie** (115200) en el primer arranque o tras un reset de fábrica.
- El **WiFi no viene preconfigurado**: si no hay red guardada, la placa abre el
  portal cautivo `ESP32CAM-XXXX` (clave del AP por serie) en
  `http://192.168.4.1`. También por consola: `wifi <ssid> <clave>`.
- Rotación de credenciales, equipos migrados y reset: [docs/CREDENTIALS.md](docs/CREDENTIALS.md).

## Uso

```
UI:      http://<ip>/
Stream:  http://<ip>:81/stream
Captura: http://<ip>/capture  ·  /api/v1/snapshot
Estado:  http://<ip>/status   ·  /api/v1/status
Salud:   http://<ip>/healthz  ·  /readyz
```

Reproductor externo:

```bash
ffplay -fflags nobuffer -flags low_delay -framedrop \
  -headers "Authorization: Basic $(printf 'usuario:clave' | base64)" \
  http://<ip>:81/stream
```

## Documentación

- [API v1](docs/API.md) — endpoints, configuración, OTA y MQTT.
- [Credenciales](docs/CREDENTIALS.md) — primer arranque y rotación.
- [Seguridad](docs/SECURITY.md) — proxy HTTPS, MQTT TLS y límites.
- [CHANGELOG](CHANGELOG.md) — historial de versiones.

## Compilar y verificar

El toolchain está fijado en `tools/toolchain.json` (Arduino CLI, core, librerías,
cámara, placa y particiones). `build.sh` compila en una carpeta canónica,
regenera la UI y escribe `build/manifest.json` con commit, versión, tamaños y
SHA-256. `build.sh flash` escribe bootloader, tabla de particiones y app
conservando la NVS.

```bash
./build.sh
python3 tools/check_manifest.py build/manifest.json
```

El CI de GitHub Actions ejecuta tests host, tests UI (Playwright) y compilación
del firmware; `tools/check_secrets.py` escanea secretos en el árbol y en el
historial. Para pruebas de carga: `python3 tools/resistance.py --help`.

## Límites conocidos

- **Ancho de banda WiFi** (~2,5 Mbps): un cliente VGA rinde ~14 fps; para 3
  clientes conviene QVGA (320×240) o bajar `fps`.
- **Sin TLS en el dispositivo** (HTTP, MJPEG y MQTT): pensado para LAN de
  confianza; para acceso externo usar gateway TLS/VPN ([docs/SECURITY.md](docs/SECURITY.md)).
- **ArduinoOTA experimental** y desactivado por defecto; el OTA web es la vía
  soportada.
