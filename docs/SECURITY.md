# Seguridad de despliegue

## Modelo de confianza

El firmware está pensado para una **LAN de confianza**. HTTP, MJPEG y MQTT van
sin TLS en el tramo final al dispositivo. No exponer los puertos 80/81/1883 a
Internet ni a redes no confiables.

Para acceso remoto o redes hostiles, usar un **gateway TLS** y segmentación:

```text
cliente -> HTTPS/TLS -> reverse proxy / VPN -> LAN aislada -> ESP32-CAM
```

## HTTPS con reverse proxy

El proxy termina TLS y reenvía al dispositivo. Mantiene cookie/Basic, CSP y el
stream MJPEG.

### Caddy

```caddyfile
cam.example.com {
    reverse_proxy 192.168.1.50:80
    handle /stream* {
        reverse_proxy 192.168.1.50:81
    }
}
```

### nginx

```nginx
server {
    listen 443 ssl;
    server_name cam.example.com;
    # ssl_certificate / ssl_certificate_key ...

    location = /stream {
        proxy_pass http://192.168.1.50:81;
        proxy_buffering off;
        proxy_read_timeout 1h;
    }
    location / {
        proxy_pass http://192.168.1.50:80;
        proxy_set_header Host $host;
    }
}
```

- Restringir el proxy a usuarios autorizados (VPN, mTLS o auth del proxy).
- No cachear respuestas autenticadas ni el stream.
- El dispositivo sigue usando su cookie de sesión; el proxy no debe reescribir
  `Set-Cookie` ni `Authorization`.
- La UI detecta HTTPS y pide el stream en `/stream` (mismo origen, sin contenido
  mixto); en acceso directo por HTTP usa `http://<ip>:81/stream`.

## MQTT con TLS

Opciones recomendadas, en orden:

1. Broker MQTT con TLS verificado en un gateway y la cámara en una VLAN
   aislada que solo alcanza ese broker.
2. Bridge TLS desde un broker local al broker principal.
3. Si el tramo final queda en claro, documentar la VLAN, el firewall y el TLS
   del gateway; asumir que quien vea ese tramo puede leer las credenciales MQTT.

El firmware no implementa TLS MQTT propio en esta versión. No usar credenciales
MQTT compartidas con otros servicios.

## Firewall y segmentación

- Bloquear todo el tráfico entrante a la cámara salvo el proxy/VPN.
- Permitir salida solo a broker MQTT, NTP y actualizaciones si se usan.
- No publicar 80/81/1883 con port forwarding.
- Separar cámaras de equipos de usuario en una VLAN.
- Deshabilitar UPnP en el router.

## Límites conocidos

- HTTP/MJPEG/MQTT sin TLS en el dispositivo.
- OTA con SHA-256 opcional verifica integridad del transporte, **no firma** ni
  autentica al publicador; descargar binarios del release oficial y comparar el
  manifiesto.
- No hay secure boot ni cifrado de NVS; el acceso físico permite extraer
  credenciales.
- La recuperación USB sigue siendo la vía de rescate ante un OTA fallido.

## Checklist mínima

- [ ] Credenciales únicas y cambiadas en el primer uso.
- [ ] AP de rescate con clave propia; portal solo en uso local.
- [ ] Puertos 80/81/1883 no expuestos a Internet.
- [ ] HTTPS terminado en proxy/VPN con acceso restringido.
- [ ] MQTT con TLS en gateway o VLAN aislada documentada.
- [ ] Releases descargados del repositorio oficial y `manifest.json` verificado.
- [ ] Copia de configuración/credenciales y procedimiento USB probado.
