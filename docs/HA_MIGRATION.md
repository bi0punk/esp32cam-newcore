# Migración de identidad MQTT / Home Assistant

## Identidad por defecto

- Un equipo **nuevo** recibe una base única derivada de su MAC:
  `esp32cam-XXXXXX` (por ejemplo `esp32cam-C40A24`).
- Un equipo **migrado** conserva la base que ya tenía (por ejemplo `esp32cam`).
  Esto evita romper automatizaciones existentes.

`GET /api/v1/status` publica `mqtt.base` y `mqtt.client_id` para identificar el
equipo sin mirar la NVS.

## Dos cámaras con la misma base

Si dos equipos comparten `mqttBase`, los topics chocan y Home Assistant mezcla
estados. Migrar **uno por uno**:

1. Elegir la cámara que se va a mover y anotar su `client_id` y su base actual.
2. Cambiar solo esa cámara:

   ```bash
   curl -u admin:CLAVE -H 'Content-Type: application/json' \
     -d '{"mqttBase":"esp32cam-C40A24"}' \
     http://IP/api/v1/config
   ```

3. Esperar la reconexión y verificar en el broker:

   ```bash
   mosquitto_sub -h BROKER -t 'esp32cam-C40A24/#' -v
   ```

   Deben aparecer `availability online`, `state`, `snapshot` y los topics de
   descubrimiento bajo `homeassistant/.../esp32cam-C40A24/...`.
4. No tocar la segunda cámara hasta validar la primera.

## Limpiar entidades retenidas antiguas

Cambiar de base crea entidades nuevas en HA. Las antiguas siguen retenidas
hasta borrarlas. **No** borrar topics de la base antigua si otra cámara aún la
usa.

Inventario:

```bash
mosquitto_sub -h BROKER -t 'homeassistant/#' -v > inventario.txt
grep 'homeassistant/.*/esp32cam/' inventario.txt
```

Para cada topic de descubrimiento del equipo migrado, publicar vacío retenido:

```bash
mosquitto_pub -h BROKER -r -n \
  -t 'homeassistant/sensor/esp32cam/rssi/config'
```

Repetir con los componentes publicados (sensor, binary_sensor, switch, select,
number, button, camera). Después, en Home Assistant, eliminar el dispositivo
antiguo si quedó huérfano y recargar MQTT.

## Comprobación final

- `GET /api/v1/status` muestra la base nueva y `mqtt.connected=true`.
- Cada cámara tiene un `client_id` distinto.
- Solo una cámara publica en cada base.
- HA muestra el estado, la cámara, los eventos y el LED del equipo correcto.
- Los topics retenidos de la base antigua se retiraron solo cuando ya no había
  otra cámara usándolos.

## Límites de seguridad

HTTP y MQTT siguen sin TLS en la LAN. Para exposición fuera de la LAN, usar un
gateway con TLS verificado o una red aislada; no exponer admin, OTA ni MJPEG
directamente a Internet.
