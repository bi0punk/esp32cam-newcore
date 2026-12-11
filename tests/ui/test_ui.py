#!/usr/bin/env python3
"""Pruebas DOM del flujo de guardado de la UI (Playwright + Chromium).

Cubre respuestas 200, 400, 401, 500 (fallo NVS), timeout, doble envío,
aplicación degradada y que hostname no reinicie tras un error.
"""
import functools
import http.server
import json
import pathlib
import threading
import time

from playwright.sync_api import sync_playwright

ROOT = pathlib.Path(__file__).resolve().parents[2]
WEB = ROOT / "web"
STATUS = json.loads((pathlib.Path(__file__).parent / "status.json").read_text())

STATE = {
    "config_calls": 0,
    "reboot_calls": 0,
    "config": {"status": 200, "body": {}, "delay": 0},
}


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=str(WEB), **kwargs)

    def log_message(self, *args):
        pass

    def _json(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except BrokenPipeError:
            pass

    def do_GET(self):
        if self.path.startswith("/api/v1/status"):
            return self._json(200, STATUS)
        if self.path.startswith("/healthz"):
            return self._json(200, {"status": "ok"})
        if self.path.startswith("/api/v1/logs"):
            return self._json(200, {"ok": True, "lines": []})
        if self.path.startswith("/api/v1/events"):
            return self._json(200, {"ok": True, "events": []})
        return super().do_GET()

    def do_POST(self):
        if self.path.startswith("/api/v1/config"):
            STATE["config_calls"] += 1
            cfg = STATE["config"]
            if cfg["delay"]:
                time.sleep(cfg["delay"])
            return self._json(cfg["status"], cfg["body"])
        if self.path.startswith("/api/v1/reboot"):
            STATE["reboot_calls"] += 1
            return self._json(200, {"ok": True})
        if self.path.startswith("/api/v1/logout"):
            return self._json(200, {"ok": True})
        return self._json(404, {"error": "not found"})


def start_server():
    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    return httpd, f"http://127.0.0.1:{httpd.server_address[1]}/"


def reset_config(status=200, body=None, delay=0):
    STATE["config_calls"] = 0
    STATE["reboot_calls"] = 0
    STATE["config"] = {
        "status": status,
        "delay": delay,
        "body": body if body is not None else {
            "ok": True, "reboot_required": False, "config_revision": 6,
            "persisted": True, "apply_status": "applied",
        },
    }


def load(page):
    page.goto(BASE, wait_until="domcontentloaded")
    page.wait_for_function(
        "() => document.querySelector('#brandSub') && "
        f"document.querySelector('#brandSub').textContent.includes('{STATUS['fw']}')",
        timeout=8000,
    )


def clear_toasts(page):
    page.evaluate("document.getElementById('toasts').innerHTML = ''")


def wait_toast(page, text, timeout=9000):
    page.wait_for_function(
        "t => Array.from(document.querySelectorAll('#toasts .toast'))"
        ".some(e => e.textContent.includes(t))",
        arg=text,
        timeout=timeout,
    )


def go_network(page):
    page.evaluate("location.hash = '#/network'")
    page.wait_for_selector("#hostInput", state="visible")


def change(page, selector, value):
    page.eval_on_selector(
        selector,
        "(el, v) => { el.value = v; el.dispatchEvent(new Event('change', {bubbles:true})); }",
        value,
    )


def check(cond, msg):
    if not cond:
        raise AssertionError(msg)


def main():
    httpd, base = start_server()
    global BASE
    BASE = base
    failures = []

    def run(name, fn):
        try:
            reset_config()
            with sync_playwright() as p:
                browser = p.chromium.launch()
                page = browser.new_page()
                load(page)
                fn(page)
                browser.close()
            print(f"  OK   {name}")
        except Exception as e:
            failures.append((name, str(e)))
            print(f"  FAIL {name}: {e}")

    def t_ok(page):
        clear_toasts(page)
        page.click("#ledBtn")
        wait_toast(page, "LED encendido")
        check(STATE["config_calls"] == 1, f"config_calls={STATE['config_calls']}")

    def t_400(page):
        reset_config(400, {"ok": False, "error": "valor fuera de rango", "field": "quality"})
        clear_toasts(page)
        change(page, "#quality", "20")
        wait_toast(page, "quality: valor fuera de rango")
        check(not page.is_disabled("#quality"), "el control quedo deshabilitado")

    def t_500_nvs(page):
        reset_config(500, {"ok": False, "error": "no se pudo persistir la configuracion"})
        clear_toasts(page)
        change(page, "#fps", "20")
        wait_toast(page, "no se pudo persistir la configuracion")
        check(not page.is_disabled("#fps"), "el control quedo deshabilitado")

    def t_401(page):
        reset_config(401, {"error": "unauthorized"})
        clear_toasts(page)
        page.eval_on_selector(
            "#hmirror",
            "el => { el.checked = !el.checked; el.dispatchEvent(new Event('change',{bubbles:true})); }",
        )
        wait_toast(page, "unauthorized")
        check("show" in (page.get_attribute("#login", "class") or ""), "no se mostro el login")

    def t_timeout(page):
        reset_config(200, delay=7)
        clear_toasts(page)
        change(page, "#fps", "18")
        wait_toast(page, "timeout", timeout=10000)
        check(not page.is_disabled("#fps"), "el control quedo deshabilitado tras timeout")

    def t_hostname_no_reboot(page):
        reset_config(500, {"ok": False, "error": "no se pudo persistir la configuracion"})
        clear_toasts(page)
        go_network(page)
        page.fill("#hostInput", "nuevo-host")
        page.click("#hostSave")
        wait_toast(page, "no se pudo persistir")
        check(STATE["reboot_calls"] == 0, "se solicito reboot tras un fallo")
        page.wait_for_timeout(2500)  # deja pasar al menos un refresh
        check(page.input_value("#hostInput") == "nuevo-host", "el formulario perdio el borrador")

    def t_hostname_ok(page):
        reset_config()
        clear_toasts(page)
        go_network(page)
        page.fill("#hostInput", "nuevo-host")
        page.click("#hostSave")
        wait_toast(page, "Cámara en línea", timeout=10000)
        check(STATE["reboot_calls"] == 1, f"reboot_calls={STATE['reboot_calls']}")

    def t_double_submit(page):
        reset_config(200, delay=1)
        clear_toasts(page)
        page.evaluate(
            """() => {
              setVar({quality: 20}, {key:'quality'});
              setVar({quality: 21}, {key:'quality'});
            }"""
        )
        wait_toast(page, "Operación en curso")
        page.wait_for_timeout(1500)
        check(STATE["config_calls"] == 1, f"config_calls={STATE['config_calls']}")

    def t_degraded(page):
        reset_config(200, {
            "ok": True, "reboot_required": False, "config_revision": 7,
            "persisted": True, "apply_status": "degraded",
        })
        clear_toasts(page)
        change(page, "#fps", "17")
        wait_toast(page, "aplicación quedó degradada")

    run("200 guardado correcto", t_ok)
    run("400 error por campo", t_400)
    run("500 fallo de NVS", t_500_nvs)
    run("401 sesion invalida", t_401)
    run("timeout de red", t_timeout)
    run("hostname no reinicia ante error", t_hostname_no_reboot)
    run("hostname ok reinicia y verifica", t_hostname_ok)
    run("doble envio bloqueado", t_double_submit)
    run("aplicacion degradada", t_degraded)

    httpd.shutdown()
    if failures:
        print(f"\n{len(failures)} fallo(s)")
        return 1
    print("\nUI: TODO OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
