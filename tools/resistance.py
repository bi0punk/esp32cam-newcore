#!/usr/bin/env python3
"""Prueba de resistencia para ESP32-CAM NewCore.

Muestrea estado/métricas, mantiene streams MJPEG, pide snapshots, alterna el LED
y puede ejecutar cortes de red controlados mediante comandos externos.

Ejemplo corto:
  CAM_IP=192.168.1.44 AUTH=admin:clave \
    python3 tools/resistance.py --minutes 2 --interval 5 --streams 1 --out /tmp/res

Ejemplo 24 h:
  CAM_IP=192.168.1.44 AUTH=admin:clave \
    python3 tools/resistance.py --hours 24 --interval 10 --streams 1 \
      --led-every 600 --snapshot-every 60 --out resistance/2026-12-11

Corte de red opcional (ejemplo con un router que expone un comando local):
  --cut-every 3600 --cut-seconds 20 \
  --cut-cmd "mi-router apagar-wifi" --restore-cmd "mi-router encender-wifi"
"""
import argparse
import base64
import csv
import datetime
import json
import os
import signal
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

STOP = threading.Event()
LOCK = threading.Lock()


def now_iso():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def log(msg):
    print(f"[{now_iso()}] {msg}", flush=True)


class Client:
    def __init__(self, ip, auth, timeout=6):
        self.ip = ip
        self.auth = auth
        self.timeout = timeout

    def request(self, path, method="GET", data=None, auth=True, port=None, timeout=None):
        url = f"http://{self.ip}:{port}{path}" if port else f"http://{self.ip}{path}"
        req = urllib.request.Request(url, data=data, method=method)
        if auth and self.auth:
            token = base64.b64encode(self.auth.encode()).decode()
            req.add_header("Authorization", "Basic " + token)
        if data is not None:
            req.add_header("Content-Type", "application/json")
        return urllib.request.urlopen(req, timeout=timeout or self.timeout)

    def get_code(self, path, auth=True, timeout=None):
        try:
            with self.request(path, auth=auth, timeout=timeout) as r:
                return r.status
        except urllib.error.HTTPError as e:
            return e.code
        except Exception:
            return 0

    def get_json(self, path, auth=True, timeout=None):
        with self.request(path, auth=auth, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8", "replace"))

    def get_text(self, path, auth=True, timeout=None):
        with self.request(path, auth=auth, timeout=timeout) as r:
            return r.read().decode("utf-8", "replace")

    def get_bytes(self, path, auth=True, timeout=None):
        with self.request(path, auth=auth, timeout=timeout) as r:
            return r.read()

    def post_json(self, path, obj, auth=True, timeout=None):
        body = json.dumps(obj).encode()
        with self.request(path, method="POST", data=body, auth=auth, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8", "replace"))


class StreamWorker(threading.Thread):
    def __init__(self, client, shared):
        super().__init__(daemon=True)
        self.client = client
        self.shared = shared

    def run(self):
        while not STOP.is_set():
            try:
                with self.client.request("/stream", auth=True, port=81, timeout=10) as r:
                    with LOCK:
                        self.shared["sessions"] += 1
                    started = time.monotonic()
                    while not STOP.is_set() and time.monotonic() - started < 20:
                        chunk = r.read(4096)
                        if not chunk:
                            break
                        with LOCK:
                            self.shared["bytes"] += len(chunk)
            except urllib.error.HTTPError as e:
                with LOCK:
                    self.shared["errors"] += 1
                    self.shared["last_error"] = f"HTTP {e.code}"
                if e.code == 503:
                    time.sleep(3)
                else:
                    time.sleep(1)
            except Exception as e:
                with LOCK:
                    self.shared["errors"] += 1
                    self.shared["last_error"] = str(e)[:80]
                time.sleep(2)


def parse_metrics(text):
    out = {}
    for line in text.splitlines():
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) >= 2:
            try:
                out[parts[0]] = float(parts[1])
            except ValueError:
                pass
    return out


def run_cmd(cmd):
    if not cmd:
        return True
    log(f"ejecutando: {cmd}")
    return subprocess.run(cmd, shell=True).returncode == 0


def main():
    ap = argparse.ArgumentParser(description="Prueba de resistencia ESP32-CAM")
    ap.add_argument("--ip", default=os.environ.get("CAM_IP", "192.168.1.15"))
    ap.add_argument("--auth", default=os.environ.get("AUTH", "admin:esp32cam"))
    ap.add_argument("--hours", type=float, default=0)
    ap.add_argument("--minutes", type=float, default=0)
    ap.add_argument("--interval", type=float, default=10, help="segundos entre muestras")
    ap.add_argument("--streams", type=int, default=1, help="clientes MJPEG simultáneos")
    ap.add_argument("--snapshot-every", type=float, default=60, help="0 desactiva")
    ap.add_argument("--led-every", type=float, default=0, help="0 desactiva")
    ap.add_argument("--cut-every", type=float, default=0, help="0 desactiva")
    ap.add_argument("--cut-seconds", type=float, default=20)
    ap.add_argument("--cut-cmd", default="")
    ap.add_argument("--restore-cmd", default="")
    ap.add_argument("--recover-timeout", type=float, default=120)
    ap.add_argument("--out", default="resistance")
    ap.add_argument("--allow-reboots", action="store_true")
    ap.add_argument("--max-unready", type=float, default=300)
    ap.add_argument("--max-degraded", type=float, default=120)
    ap.add_argument("--min-heap", type=float, default=20000)
    ap.add_argument("--max-heap-drop", type=float, default=60000)
    ap.add_argument("--max-snapshot-errors", type=int, default=3)
    args = ap.parse_args()

    duration = args.hours * 3600 + args.minutes * 60
    if duration <= 0:
        ap.error("indica --hours o --minutes")

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    csv_path = out / f"samples-{stamp}.csv"
    summary_path = out / f"summary-{stamp}.json"
    events_path = out / f"events-{stamp}.log"

    def event(msg):
        log(msg)
        with events_path.open("a", encoding="utf-8") as f:
            f.write(f"{now_iso()} {msg}\n")

    client = Client(args.ip, args.auth)
    shared = {"bytes": 0, "sessions": 0, "errors": 0, "last_error": ""}

    def on_stop(signum, frame):
        STOP.set()
    signal.signal(signal.SIGINT, on_stop)
    signal.signal(signal.SIGTERM, on_stop)

    workers = [StreamWorker(client, shared) for _ in range(max(0, args.streams))]
    for w in workers:
        w.start()

    fields = [
        "ts", "uptime", "boots", "reset", "healthz", "readyz", "ready",
        "camera_state", "camera_ready", "generation", "frames", "failures",
        "heap_free", "heap_min", "heap_max_alloc", "psram_free", "rssi",
        "clients", "hub_fps", "hub_published", "hub_delivered", "hub_drops",
        "hub_age_ms", "config_revision", "led_enabled", "led_on",
        "stack_loop", "stack_hub", "stack_motion",
        "snapshot_ok", "snapshot_bytes", "stream_bytes", "stream_sessions",
        "stream_errors", "recovery_ms",
    ]
    f = csv_path.open("w", newline="", encoding="utf-8")
    writer = csv.DictWriter(f, fieldnames=fields)
    writer.writeheader()

    start = time.monotonic()
    deadline = start + duration
    next_snapshot = start
    next_led = start if args.led_every else float("inf")
    next_cut = start if args.cut_every else float("inf")
    led_on = False
    last_boots = None
    last_revision = None
    first_heap = None
    first_heap_min = None
    unready_since = None
    degraded_since = None
    auth_failures = 0
    snapshot_errors = 0
    failures = []
    samples = 0
    last_stream_bytes = 0
    boots_initial = None
    row = {}

    def fail(msg):
        event("FALLO: " + msg)
        failures.append(msg)

    try:
        while not STOP.is_set() and time.monotonic() < deadline:
            loop_start = time.monotonic()
            row = {k: "" for k in fields}
            row["ts"] = now_iso()

            try:
                status = client.get_json("/api/v1/status")
                st = status.get("config", {})
                cam = status.get("camera", {})
                hub = status.get("hub", {})
                row.update({
                    "uptime": status.get("uptime"),
                    "boots": status.get("boots"),
                    "reset": status.get("reset_str"),
                    "camera_state": cam.get("state"),
                    "camera_ready": int(bool(cam.get("ready"))),
                    "generation": cam.get("generation"),
                    "frames": cam.get("frames"),
                    "failures": cam.get("failures"),
                    "heap_free": status.get("heap"),
                    "heap_min": status.get("heap_min"),
                    "heap_max_alloc": status.get("heap_max_alloc"),
                    "psram_free": status.get("psram"),
                    "rssi": status.get("rssi"),
                    "clients": status.get("clients"),
                    "hub_fps": hub.get("fps"),
                    "hub_published": hub.get("published"),
                    "hub_delivered": hub.get("delivered"),
                    "hub_drops": hub.get("drops"),
                    "hub_age_ms": hub.get("age_ms"),
                    "config_revision": st.get("config_revision"),
                    "led_enabled": int(bool(st.get("led_enabled"))),
                    "led_on": int(bool(cam.get("led_on"))),
                })
                auth_failures = 0
            except urllib.error.HTTPError as e:
                if e.code == 401:
                    auth_failures += 1
                    if auth_failures >= 3:
                        fail("autenticación rechazada de forma repetida")
                else:
                    fail(f"status HTTP {e.code}")
            except Exception as e:
                event(f"status no disponible: {e}")

            health = client.get_code("/healthz", auth=False)
            ready_code = client.get_code("/readyz", auth=False)
            row["healthz"] = health
            row["readyz"] = ready_code
            row["ready"] = int(ready_code == 200)

            try:
                metrics = parse_metrics(client.get_text("/api/v1/metrics"))
                row["stack_loop"] = metrics.get("esp32cam_stack_loop_free_words")
                row["stack_hub"] = metrics.get("esp32cam_stack_hub_free_words")
                row["stack_motion"] = metrics.get("esp32cam_stack_motion_free_words")
            except Exception:
                pass

            boots = row.get("boots")
            if isinstance(boots, int):
                if boots_initial is None:
                    boots_initial = boots
                if last_boots is not None and boots != last_boots:
                    msg = f"reinicio detectado: boots {last_boots} -> {boots}"
                    if args.allow_reboots:
                        event(msg)
                    else:
                        fail(msg)
                last_boots = boots

            rev = row.get("config_revision")
            if isinstance(rev, int):
                if last_revision is not None and rev < last_revision:
                    fail(f"revisión de configuración retrocedió: {last_revision} -> {rev}")
                last_revision = rev

            heap = row.get("heap_free")
            heap_min = row.get("heap_min")
            if isinstance(heap, int):
                if first_heap is None:
                    first_heap = heap
                if heap < args.min_heap:
                    fail(f"heap libre bajo: {heap}")
            if isinstance(heap_min, int):
                if first_heap_min is None:
                    first_heap_min = heap_min
                if heap_min < args.min_heap:
                    fail(f"heap mínimo bajo: {heap_min}")

            if ready_code != 200:
                if unready_since is None:
                    unready_since = time.monotonic()
                elif time.monotonic() - unready_since > args.max_unready:
                    fail(f"sin readiness durante {args.max_unready:.0f} s")
            else:
                unready_since = None

            state = row.get("camera_state")
            if state in ("degraded", "recovering", "initializing"):
                if degraded_since is None:
                    degraded_since = time.monotonic()
                elif time.monotonic() - degraded_since > args.max_degraded:
                    fail(f"cámara en {state} durante {args.max_degraded:.0f} s")
            else:
                degraded_since = None

            now = time.monotonic()
            if args.snapshot_every and now >= next_snapshot:
                next_snapshot = now + args.snapshot_every
                try:
                    jpg = client.get_bytes("/api/v1/snapshot")
                    ok = len(jpg) > 2 and jpg[:2] == b"\xff\xd8"
                    row["snapshot_ok"] = int(ok)
                    row["snapshot_bytes"] = len(jpg)
                    if ok:
                        snapshot_errors = 0
                    else:
                        snapshot_errors += 1
                except Exception as e:
                    row["snapshot_ok"] = 0
                    snapshot_errors += 1
                    event(f"snapshot falló: {e}")
                if snapshot_errors >= args.max_snapshot_errors:
                    fail(f"{snapshot_errors} snapshots fallidos consecutivos")

            if args.led_every and now >= next_led:
                next_led = now + args.led_every
                led_on = not led_on
                try:
                    client.post_json("/api/v1/config", {"led_enabled": 1 if led_on else 0})
                    event(f"LED {'encendido' if led_on else 'apagado'}")
                except Exception as e:
                    event(f"no se pudo cambiar el LED: {e}")

            if args.cut_every and now >= next_cut:
                next_cut = now + args.cut_every
                event("inicio de corte de red controlado")
                t_cut = time.monotonic()
                run_cmd(args.cut_cmd)
                time.sleep(args.cut_seconds)
                run_cmd(args.restore_cmd)
                recovered = False
                while time.monotonic() - t_cut < args.recover_timeout:
                    if client.get_code("/healthz", auth=False) == 200:
                        recovered = True
                        row["recovery_ms"] = int((time.monotonic() - t_cut) * 1000)
                        break
                    time.sleep(2)
                if recovered:
                    event(f"red recuperada en {row['recovery_ms']} ms")
                else:
                    fail("no se recuperó tras el corte de red")

            with LOCK:
                stream_bytes = shared["bytes"]
                sessions = shared["sessions"]
                errors = shared["errors"]
            row["stream_bytes"] = stream_bytes - last_stream_bytes
            last_stream_bytes = stream_bytes
            row["stream_sessions"] = sessions
            row["stream_errors"] = errors

            writer.writerow(row)
            f.flush()
            samples += 1
            log(f"muestra {samples}: {row['camera_state']} heap={row.get('heap_free')} "
                f"fps={row.get('hub_fps')} drops={row.get('hub_drops')} "
                f"stream={row['stream_bytes']}B")

            if failures:
                break

            sleep_for = args.interval - (time.monotonic() - loop_start)
            if sleep_for > 0:
                time.sleep(min(sleep_for, max(0, deadline - time.monotonic())))
    finally:
        STOP.set()
        for w in workers:
            w.join(timeout=12)
        try:
            client.post_json("/api/v1/config", {"led_enabled": 0})
        except Exception:
            pass
        f.close()

    duration_s = time.monotonic() - start
    summary = {
        "ip": args.ip,
        "started": stamp,
        "duration_s": round(duration_s, 1),
        "samples": samples,
        "failures": failures,
        "ok": not failures,
        "boots_initial": boots_initial,
        "heap_first": first_heap,
        "heap_min_first": first_heap_min,
        "heap_last": row.get("heap_free") if samples else None,
        "heap_min_last": row.get("heap_min") if samples else None,
        "stream_sessions": shared["sessions"],
        "stream_errors": shared["errors"],
        "stream_bytes": shared["bytes"],
        "csv": str(csv_path),
        "events": str(events_path),
    }
    if first_heap is not None and isinstance(summary["heap_last"], int):
        summary["heap_drop"] = first_heap - summary["heap_last"]
        if summary["heap_drop"] > args.max_heap_drop:
            failures.append(f"heap descendió {summary['heap_drop']} bytes")
            summary["ok"] = False
    summary_path.write_text(json.dumps(summary, indent=2), encoding="utf-8")
    log(f"resumen: {summary_path}")
    print(json.dumps(summary, indent=2))
    return 0 if summary["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
