# Seguridad de despliegue

## Modelo de confianza

El firmware está pensado para una **LAN de confianza**. HTTP, MJPEG y MQTT van
sin TLS en el tramo final al dispositivo: no exponer los puertos 80/81/1883 a
Internet ni a redes no confiables. Para acceso remoto, usar gateway TLS y
segmentación:

```text
cliente -> HTTPS/TLS -> reverse proxy / VPN -> LAN aislada -> ESP32-CAM
```

## HTTPS con reverse proxy

```caddyfile
cam.example.com {
    reverse_proxy 192.168.1.50:80
    handle /stream* {
        reverse_proxy 192.168.1.50:81
    }
}
```

Con nginx: `location = /stream` hacia `http://<ip>:81` con `proxy_buffering off`
y el resto hacia `http://<ip>:80`.

- Restringir el proxy a usuarios autorizados (VPN, mTLS o auth del proxy).
- No cachear respuestas autenticadas ni el stream; no reescribir `Set-Cookie`
  ni `Authorization`.
- La UI detecta HTTPS y pide el stream en `/stream` (mismo origen); en acceso
  directo por HTTP usa `http://<ip>:81/stream`.

## MQTT con TLS

El firmware no implementa TLS MQTT propio. Recomendado: broker con TLS en un
gateway y la cámara en una VLAN aislada que solo lo alcanza, o un bridge TLS
local hacia el broker principal. Si el tramo final va en claro, documentar VLAN
y firewall, y no reutilizar credenciales MQTT de otros servicios.

## Firewall y segmentación

- Bloquear todo el tráfico entrante salvo el proxy/VPN; no publicar 80/81/1883
  (ni activar UPnP).
- Separar las cámaras en una VLAN propia.
- Permitir salida solo al broker MQTT/NTP si se usan.

## Límites conocidos

- HTTP/MJPEG/MQTT sin TLS en el dispositivo.
- OTA con SHA-256 opcional verifica integridad del transporte, **no firma** ni
  autentica al publicador: descargar binarios del release oficial y comprobar
  `manifest.json`.
- Sin secure boot ni cifrado de NVS: el acceso físico permite extraer
  credenciales. La recuperación USB es la vía de rescate ante un OTA fallido.

## Checklist mínima

- [ ] Credenciales únicas y cambiadas en el primer uso.
- [ ] AP de rescate con clave propia.
- [ ] Puertos 80/81/1883 no expuestos a Internet.
- [ ] HTTPS terminado en proxy/VPN con acceso restringido.
- [ ] MQTT con TLS en gateway o VLAN aislada documentada.
- [ ] Binarios del release oficial con `manifest.json` verificado y rescate USB probado.
