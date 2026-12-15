# Credenciales y provisioning local

## Primer arranque

Un equipo nuevo (o tras `factory reset`) genera:

- Usuario HTTP `admin`.
- Clave HTTP aleatoria de 12 caracteres.
- Clave del AP de rescate aleatoria de 10 caracteres.

Se muestran **solo por el puerto serie**, no en la API ni en el log en RAM:

```text
[setup] Credenciales iniciales (canal local serie):
  HTTP: admin / xxxxxxxxxxxx
  AP:   ESP32CAM-XXXX / xxxxxxxxxx
  Cambia la clave HTTP al primer uso.
```

Leer el puerto serie:

```bash
arduino-cli monitor -p /dev/ttyUSB0 -c baudrate=115200
```

Anotar las claves en un gestor de secretos. No se pueden recuperar desde la
web sin autenticarse.

## WiFi en el primer arranque

El firmware no incluye SSID ni contraseña WiFi por defecto. Si no hay red
guardada (equipo nuevo o tras `factory reset`), tras ~45 s de intentos se abre
el portal cautivo `ESP32CAM-XXXX` con la clave del AP indicada por serie. Desde
`http://192.168.4.1` se introducen SSID, contraseña y hostname; los valores se
validan y persisten de forma transaccional antes de reiniciar.

También se puede configurar por consola serie:

```text
wifi <ssid> <clave>
```

## Equipos migrados

Los equipos que ya tenían configuración conservan sus credenciales. Las de
fábrica históricas son `admin / esp32cam`; cámbialas:

```bash
curl -u admin:esp32cam -H 'Content-Type: application/json' \
  -d '{"authUser":"admin","authPass":"NUEVA_CLAVE"}' \
  http://IP/api/v1/config
```

El cambio invalida sesiones y cierra streams. La consola serie también dispone
de `auth <usuario> <clave>` para recuperación local.

## Clave del AP de rescate

```bash
curl -u admin:CLAVE -H 'Content-Type: application/json' \
  -d '{"apPass":"NUEVA_CLAVE_AP"}' \
  http://IP/api/v1/config
```

Rango 8–63. Se aplica la próxima vez que arranque el portal. El portal solo es
accesible cerca del equipo (WPA2 del AP) y no expone el API.

## Reset de fábrica

`POST /api/v1/factory-reset` o `reset si` por consola borra la NVS, genera
credenciales nuevas y las imprime por serie antes de reiniciar. Requiere acceso
físico o autenticación previa.

## Buenas prácticas

- Cambiar la clave HTTP en el primer uso y no reutilizarla entre cámaras.
- Guardar las claves fuera del repositorio.
- Rotar credenciales si se comparte una captura de la consola o del log.
- Para exposición fuera de la LAN, usar el gateway TLS de
  [SECURITY.md](SECURITY.md); no publicar el dispositivo directamente.
