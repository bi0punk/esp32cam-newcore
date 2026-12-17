# Credenciales y provisioning

## Primer arranque

Un equipo nuevo (o tras `factory reset`) genera usuario HTTP `admin`, clave HTTP
aleatoria de 12 caracteres y clave del AP de rescate de 10 caracteres. Se
muestran **solo por el puerto serie**, nunca en la API ni en el log en RAM:

```text
[setup] Credenciales iniciales (canal local serie):
  HTTP: admin / xxxxxxxxxxxx
  AP:   ESP32CAM-XXXX / xxxxxxxxxx
```

Leer el puerto serie:

```bash
arduino-cli monitor -p /dev/ttyUSB0 -c baudrate=115200
```

## WiFi

No hay SSID ni contraseña WiFi por defecto. Si no hay red guardada, la placa
abre en ~1 s el portal cautivo `ESP32CAM-XXXX` (clave del AP por serie) en
`http://192.168.4.1` para introducir SSID, contraseña y hostname; se validan y
persisten antes de reiniciar. También por consola:

```text
wifi <ssid> <clave>
```

## Equipos migrados

Conservan sus credenciales. Las de fábrica históricas son `admin / esp32cam`;
cámbialas:

```bash
curl -u admin:esp32cam -H 'Content-Type: application/json' \
  -d '{"authUser":"admin","authPass":"NUEVA_CLAVE"}' \
  http://IP/api/v1/config
```

## Rotación

- **HTTP**: `{"authUser":"admin","authPass":"NUEVA_CLAVE"}` por API o
  `auth <usuario> <clave>` por consola. Invalida sesiones y cierra streams.
- **AP de rescate**: `{"apPass":"NUEVA_CLAVE_AP"}` (8–63); se aplica en el
  próximo arranque del portal.

## Reset de fábrica

`POST /api/v1/factory-reset` o `reset si` por consola: borra la NVS, regenera
las claves y las imprime por serie antes de reiniciar. Requiere acceso físico o
autenticación previa.

## Buenas prácticas

- Cambiar la clave HTTP en el primer uso y no reutilizarla entre cámaras.
- Guardar las claves fuera del repositorio; rotarlas si se comparte una captura
  de consola o del log.
- Para exposición fuera de la LAN, usar el gateway TLS de [SECURITY.md](SECURITY.md).
