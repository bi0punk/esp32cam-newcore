# Prueba de resistencia 24 h / 72 h

`tools/resistance.py` mantiene carga real contra la cámara y registra métricas
para el criterio de cierre de 2.0.2 / 2.1.0.

## Qué hace

- Muestrea `/api/v1/status`, `/healthz`, `/readyz` y `/api/v1/metrics`.
- Mantiene 1–3 clientes MJPEG y los reconecta periódicamente.
- Pide snapshots y valida el magic JPEG.
- Puede alternar el LED (arranque apagado; el script lo deja apagado al salir).
- Puede ejecutar cortes de red controlados mediante comandos externos.
- Guarda `samples-*.csv`, `summary-*.json` y `events-*.log`.
- Devuelve código distinto de 0 si se cumple un criterio de parada.

## Uso corto

```bash
CAM_IP=192.168.1.44 AUTH='usuario:clave' \
  python3 tools/resistance.py --minutes 2 --interval 5 \
    --streams 1 --snapshot-every 10 --out /tmp/res
```

## 24 h

```bash
CAM_IP=192.168.1.44 AUTH='usuario:clave' \
  nohup python3 tools/resistance.py \
    --hours 24 --interval 10 --streams 1 \
    --led-every 600 --snapshot-every 60 \
    --out resistance/24h > resistance-24h.log 2>&1 &
```

Para 72 h antes del piloto, cambiar `--hours 72` y el directorio de salida.

## Cortes de red controlados

El script no toca el router por sí solo. Se le pasan comandos locales:

```bash
--cut-every 3600 --cut-seconds 20 \
--cut-cmd "mi-router wifi-off" \
--restore-cmd "mi-router wifi-on"
```

Si no se dispone de un router controlable, ejecutar la prueba sin
`--cut-every` y hacer los cortes manualmente, anotando la hora en el log.

## Criterios de parada

| Flag | Defecto | Condición |
|---|---:|---|
| `--max-unready` | 300 s | `/readyz` falla de forma continua |
| `--max-degraded` | 120 s | cámara en `degraded/recovering/initializing` |
| `--min-heap` | 20 KB | heap libre o mínimo por debajo |
| `--max-heap-drop` | 60 KB | caída de heap entre la primera y la última muestra |
| `--max-snapshot-errors` | 3 | snapshots fallidos consecutivos |
| reinicios | — | `boots` cambia sin `--allow-reboots` |
| revisión | — | `config_revision` retrocede |

`--allow-reboots` solo para reinicios **intencionados** (por ejemplo, un corte
de energía programado). Un reinicio inesperado invalida el candidato.

## Evidencia a conservar

- `samples-*.csv` y `summary-*.json` generados por el script.
- `events-*.log`.
- Log serie completo durante la ventana (por ejemplo,
  `arduino-cli monitor -p /dev/ttyUSB0 -c baudrate=115200 > serie-24h.log`).
- Hora y causa de cada corte de red o reinicio intencionado.
- `manifest.json` del firmware y versión desplegada.

## Criterio de cierre

- Cero reinicios inesperados.
- Cámara `ready` y snapshot válido al final de la ventana.
- Sin tendencia descendente sostenida de heap; `heap_min` estable.
- Clientes liberados en ≤5 s tras desconexión.
- Recuperación de red registrada tras cada corte.
- Tendencias de FPS y drops coherentes con la carga aplicada.

El script no sustituye la inspección del log serie ni la prueba física del LED,
el sensor y la alimentación.
