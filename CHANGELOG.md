# Changelog

Todas las versiones relevantes de **esp32cam-newcore**.

## [2.1.2] — 2026-12-17

### Corregido

- **ROI de movimiento**: un `POST /api/v1/config` con solo `motionRoiX/Y/W/H`
  (lo que envía el botón "Guardar ROI") se validaba pero no se persistía y la API
  respondía `ok`. Ahora se publica y persiste; `verify.sh` incluye la regresión.
- **Login**: eliminado el `delay(500)` que bloqueaba el servidor API en cada
  intento fallido; se sustituye por un límite de 10 fallos/minuto con `429` y
  `Retry-After: 60`.
- **Vídeo tras proxy HTTPS**: la UI usa `/stream` en el mismo origen cuando se
  sirve por HTTPS (evita contenido mixto y el puerto 81 no publicado).
- **Configuración transaccional**: nuevo `cfg::update()` que ejecuta validación,
  mutación y persistencia bajo el mismo lock; HTTP, MQTT y consola lo usan, y los
  lectores de estado trabajan sobre `cfg::snapshot()`.
- **Consola**: los comandos `wifi`, `host` y `auth` aplican los cambios de forma
  atómica (antes un fallo parcial dejaba el primer campo aplicado).
- **Primer arranque sin WiFi**: con SSID vacío el portal cautivo se abre en ~1 s
  en lugar de esperar 45 s.
- `mqttBase` y `mqttDiscPrefix` exigen un único nivel de topic (`A-Za-z0-9_-`);
  `hostname` valida charset y guiones. Tests host ampliados.
- README, CHANGELOG y `docs/API.md` actualizados; `check_secrets.py` escanea
  también todos los blobs del historial de git.

### Documentación

- README y guías recortados (1.128 → ~600 líneas): sin duplicados ni detalles
  internos. `docs/HA_MIGRATION.md` queda como nota en `docs/API.md`;
  `docs/RESISTANCE.md` se elimina (`tools/resistance.py --help` como referencia).

## [2.1.1] — 2026-12-15

### Seguridad

- Eliminadas las credenciales WiFi reales que estaban como valores por defecto
  (`app_config.h`) y el historial del repositorio. Un equipo nuevo ya no trae
  red preconfigurada: abre el portal cautivo para introducir SSID y clave.
- Eliminada la IP de broker MQTT por defecto; el campo queda vacío hasta que el
  usuario lo configure.
- IPs personales sustituidas por placeholders en README, docs, scripts y tests.
- Nuevo `tools/check_secrets.py` (hashes, sin secretos en claro) ejecutado en CI.

### Corregido

- Parada coordinada del servidor HTTP: `httpd::stop()` espera a que terminen las
  tareas asíncronas de stream y OTA antes de liberar los servidores; si no
  terminan a tiempo, el portal se pospone y se reintenta.
- Configuración: instantánea y mutaciones (consola, MQTT y LED) pasan por la API
  sincronizada de `config_store`; el callback MQTT valida sobre una copia y
  publica con `cfg::replace`.
- Si el sensor rechaza una resolución, se revierte también el valor persistido
  para que la configuración coincida con el perfil efectivo.
- `metricsHandler` acota el resultado de `snprintf` al tamaño del buffer.
- Validación de charset en `hostname`, `mqttBase` y `mqttDiscPrefix`.
- Limitado el log de fallos de dimensiones en movimiento y protegidos sus
  contadores con sección crítica.

## [2.1.0] — 2026-12-11

### Añadido

- Estado explícito del driver de cámara (`initializing`, `ready`, `recovering`,
  `degraded`), generación, reintento con backoff y diagnóstico por valor
  (`camera::Status`). La API publica estado, PID, PSRAM, fb_count y ajustes
  efectivos sin exponer punteros al sensor.
- El estado de salud se publica en `/healthz`, `/api/v1/status` y métricas.
- `/healthz` queda como liveness; `/readyz` publica readiness (`503` si cámara o
  FrameHub no están listos) y `/api/v1/health` detalla cámara, hub, stacks,
  heap, NVS y red. MQTT es opcional y no bloquea readiness.
- Métricas de stack libre, heap máximo asignable y `ready`. Se valida la
  creación de tareas/mutex y el PWM del LED; movimiento libera sus buffers si
  no puede crear la tarea.
- LED con un solo dueño: `streamClients()` sale de `hub::activeClients()` y el
  stream ya no incrementa un contador paralelo. Arranca apagado conservando la
  intensidad preferida; el auto-apagado de 5 min persiste de forma diferida.
- Herramienta `tools/resistance.py` para ventanas de 24/72 h con stream,
  snapshots, LED, cortes de red opcionales, CSV de muestras, resumen y criterios
  de parada. Guía en `docs/RESISTANCE.md`.
- MQTT pasa a una tarea propia: conexión, callbacks, publicación y reinicio por
  cambio de configuración viven en el mismo contexto. `restart()` solo marca la
  bandera y el estado `running/connected` se publica por valor.
- Eventos de movimiento en cola acotada (8) con `boot_id`, `seq`, `uptime_ms` y
  `ts`; TTL 30 s y descarte del más antiguo al llenarse. `queued` y `dropped`
  se publican en estado y métricas.
- OTA en tarea asíncrona: el API sigue atendiendo durante la subida, el segundo
  intento recibe `503`, se valida ranura, tamaño, magic ESP32 y `sha256`
  opcional (`X-Firmware-SHA256`). Estado y progreso visibles en `status.ota`;
  `ota.sh` calcula y verifica el hash.
- Equipos nuevos usan base MQTT y nombre únicos derivados de la MAC
  (`esp32cam-XXXXXX`); los migrados conservan su base. `status.mqtt` publica
  `base`/`client_id` y se añade la guía `docs/HA_MIGRATION.md` para separar
  cámaras y limpiar descubrimiento retenido.
- Equipos nuevos generan claves HTTP y AP aleatorias en el primer arranque y
  las muestran solo por el puerto serie; `apPass` es configurable (8–63) y el
  reset de fábrica regenera las claves. Guía en `docs/CREDENTIALS.md`.
- Guía de despliegue seguro `docs/SECURITY.md`: HTTPS por reverse proxy, MQTT
  TLS en gateway/VLAN y límites de integridad OTA (SHA-256 no es firma).
- Los rechazos del stream (`too many clients`/`no slots`) devuelven JSON válido
  completo. Si FrameHub no puede crear todos sus recursos, los libera y arranca
  sin streams en lugar de quedar a medias.
- El portal cautivo detiene el API antes de ocupar el puerto 80, escapa el HTML,
  valida SSID/clave/hostname y persiste con la configuración transaccional. Se
  cierra a los 10 min sin uso y reintenta STA; la clave del AP ya no se registra
  en logs.
- La cookie de sesión solo se crea en el login. Basic ya no crea sesión ni
  cookie (scripts independientes) y el buffer de `Set-Cookie` es estable por
  sesión, corrigiendo cabeceras corruptas en capturas y errores de config.
- Cambiar `authUser`/`authPass` (API o consola `auth`) invalida las sesiones y
  cierra sus streams. Logout y expiración también los cierran, terminando el
  chunked para que el cliente salga de inmediato.

### Corregido

- Cambiar `framesize` ya no se aplica en caliente: se pausan las capturas, se
  reinicializa el driver, se prueba un frame y se invalida el snapshot. Si el
  perfil nuevo falla, se restaura el anterior y la API responde
  `apply_status=degraded` con `framesize_effective`.
- FrameHub con slots de vida fija: los semáforos se crean al arrancar y no se
  destruyen en `unsubscribe()`. El teardown espera al lock antes de liberar el
  buffer, evita reutilizar un slot en cierre y descarta frames obsoletos tras un
  cambio de resolución. Métricas `delivered`/`drops` y FPS que vuelve a cero al
  vencer la ventana.
- Frescura por frame: snapshots, MQTT y movimiento solo reutilizan frames del
  hub con edad ≤1,5 s; si no, capturan del driver. `/api/v1/snapshot` responde
  `503` con estado y `Retry-After` si la cámara no está disponible. El stream
  cierra la sesión tras 10 s sin frames.

## [2.0.1] — 2026-12-11

### Añadido

- Validación de configuración separada en `config_validate.*` (sin Arduino ni
  NVS) y tests host ejecutados en CI (`host-tests`).
- Persistencia versionada en NVS con doble registro (`cfgA`/`cfgB`), CRC32 y
  verificación de escritura. La configuración v1 se migra automáticamente y sus
  claves se conservan como respaldo para rollback.
- Respuestas de configuración con `config_revision`, `persisted`,
  `apply_status`, `storage_ok`, `config_source` y `legacy_backup`.
- Migración v1 con respaldo conservado y procedimiento de rollback documentado.
  Un esquema desconocido usa defaults en RAM sin sobrescribir la NVS.
- Pruebas DOM con Playwright/Chromium en CI: 200, 400, 401, fallo de NVS,
  timeout, doble envío, aplicación degradada y hostname sin reinicio tras error.
- Build reproducible con `tools/toolchain.json`: compilación en carpeta canónica
  `esp32cam-newcore`, `build/manifest.json` con commit, versión, tamaños y
  SHA-256, y CI que compila desde el ZIP fuente y publica los artefactos.
- `build.sh` deriva esptool/core de Arduino CLI (sin rutas personales fijas).
- `verify.sh` comprueba 24 casos (auth, JSON, errores por campo, JPEG, stream,
  métricas, revisión de config) con temporales por invocación y sin `bash -c`.
- `save()` compara el CRC de la configuración y no crea una revisión nueva si
  no hubo cambios efectivos (`/control` o MQTT con el mismo valor).
- `ota.sh` valida archivo, magic ESP32 y tamaño de ranura; usa timeouts separados
  y devuelve error ante fallo de red, HTTP distinto de 200 o respuesta no OK.
- El control heredado `/control` usa un parser entero estricto: rechaza sufijos,
  espacios y prefijos no numéricos.

### Corregido

- Las rutas `/api/v1/reboot` y `/api/v1/factory-reset` no se registraban al
  superar el límite de handlers (18 rutas frente a 16). La tabla de rutas ahora
  deriva `max_uri_handlers` y verifica cada alta.
- `POST /api/v1/config` aplicaba cambios parciales si una clave posterior
  fallaba. Ahora valida sobre una copia y publica de forma atómica; el error
  incluye el campo culpable.
- Rangos de configuración unificados entre valores por defecto, API y consola;
  documentación de `quality`, `ssid` y `pass` alineada con el código.
- `save()` ya no devuelve éxito sin comprobar la NVS. Un fallo de escritura o de
  verificación conserva la revisión anterior y la API responde `500` sin
  anunciar reinicio.
- La UI propaga el resultado del guardado, muestra el campo culpable, conserva
  los borradores ante rechazo/timeout y bloquea dobles envíos de la misma
  acción. Hostname solo reinicia tras una persistencia confirmada.
- El toggle del LED usa el estado del propio botón (ya no un status viejo), y
  el refresco admite una sola petición en curso.

## [2.0.0] — 2026-12-07

Primera versión estable. Reescritura modular del firmware de la AI Thinker ESP32-CAM.

### Añadido

- **Núcleo modular**: configuración, red, cámara, hub de vídeo, HTTP, MQTT, movimiento, LED y consola.
- **WiFi no bloqueante** con reintentos, portal cautivo (`ESP32CAM-XXXX`) y mDNS.
- **Autenticación**: login con sesión (cookie `HttpOnly`, 12 h) y HTTP Basic para scripts.
- **API v1** con validación estricta y códigos 400/401/503 correctos.
- **OTA web** sobre particiones `app0`/`app1` (1,9 MB), con progreso en la UI y rollback manual.
- **UI SPA** (ES, oscuro/claro, acento naranja): En vivo, Cámara, Red, Sistema, Movimiento e Integraciones.
- **FrameHub**: productor único, hasta 3 clientes MJPEG concurrentes con descarte justo y captura instantánea.
- **Observabilidad**: `/api/v1/metrics` (Prometheus), `/api/v1/logs`, reset reason, arranques y heap mínimo.
- **MQTT / Home Assistant**: LWT, reconexión, `state`/`cmd`/`snapshot` y autodescubrimiento.
- **Detección de movimiento**: diferencia de frames a 1/8, ROI, sensibilidad, histéresis y eventos MQTT.
- **Consola serie** de recuperación y **CI** de compilación en GitHub Actions.

### Corregido

- El LED no se apagaba con stream activo (ahora es solo manual).
- ROI de movimiento sin validar podía leer fuera del buffer.
- Posible carrera entre la reinicialización de cámara y las capturas en curso.
- `unique_id` duplicado entre el sensor de FPS y el número de FPS objetivo.
- Contraseña del portal AP expuesta en los logs.
- Copias de cadena sin terminación explícita en consola.
- Cabeceras de seguridad ausentes en la UI (CSP, nosniff, frame-options).

### Seguridad

- Credenciales de ejemplo en el README; cámbialas al primer uso.
- HTTP y MQTT sin TLS (pensado para LAN de confianza).

### Limitaciones conocidas

- ArduinoOTA desactivado por defecto (experimental).
- La cámara MQTT publica snapshots, no vídeo continuo.
- El ancho de banda WiFi limita el número de espectadores simultáneos.
