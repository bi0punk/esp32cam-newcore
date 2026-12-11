#!/usr/bin/env python3
"""Comprueba que el toolchain instalado coincide con tools/toolchain.json."""
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
MANIFEST = json.loads((ROOT / "tools" / "toolchain.json").read_text(encoding="utf-8"))


def run(args, check=False):
    try:
        return subprocess.run(args, capture_output=True, text=True, check=check)
    except FileNotFoundError:
        return None


def version_tuple(text):
    nums = re.findall(r"\d+", text)
    return tuple(int(n) for n in nums[:3])


def same_version(installed, expected):
    a, b = version_tuple(installed), version_tuple(expected)
    length = max(len(a), len(b))
    return a + (0,) * (length - len(a)) == b + (0,) * (length - len(b))


def main():
    cli = os.environ.get("ARDUINO_CLI") or shutil.which("arduino-cli")
    if not cli:
        sys.exit("ERROR: arduino-cli no encontrado")

    errors = []
    warnings = []

    out = run([cli, "version"])
    text = out.stdout if out else ""
    match = re.search(r"(\d+\.\d+\.\d+)", text)
    if not match:
        errors.append("no se pudo leer la version de arduino-cli")
    elif not same_version(match.group(1), MANIFEST["arduino_cli"]):
        warnings.append(f"arduino-cli {match.group(1)} != {MANIFEST['arduino_cli']}")

    out = run([cli, "core", "list"])
    text = out.stdout if out else ""
    core_ver = None
    for line in text.splitlines():
        parts = line.split()
        if len(parts) >= 2 and parts[0] == "esp32:esp32":
            core_ver = parts[1]
            break
    expected_core = MANIFEST["core"].split("@", 1)[1]
    if not core_ver:
        errors.append("core esp32:esp32 no instalado")
    elif not same_version(core_ver, expected_core):
        errors.append(f"core {core_ver} != {expected_core}")

    out = run([cli, "lib", "list", "--format", "json"])
    installed_libs = {}
    if out and out.returncode == 0:
        try:
            data = json.loads(out.stdout)
            for item in data.get("installed_libraries", []):
                lib = item.get("library", {})
                installed_libs[lib.get("name")] = lib.get("version", "")
        except json.JSONDecodeError:
            warnings.append("no se pudo parsear la lista de librerias")
    for name, expected in MANIFEST["libraries"].items():
        actual = installed_libs.get(name)
        if not actual:
            warnings.append(f"libreria {name} no instalada")
        elif not same_version(actual, expected):
            warnings.append(f"{name} {actual} != {expected}")

    out = run([cli, "config", "get", "directories.user"])
    user_dir = (out.stdout if out else "").strip()
    camera_dir = pathlib.Path(user_dir) / "libraries" / "esp32-camera" if user_dir else None
    if not camera_dir or not camera_dir.is_dir():
        errors.append("esp32-camera no esta en el directorio de librerias")
    else:
        tag = run(["git", "-C", str(camera_dir), "describe", "--tags", "--always"])
        tag_text = (tag.stdout if tag else "").strip()
        if tag_text != MANIFEST["camera"]["tag"]:
            warnings.append(f"esp32-camera {tag_text or 'desconocida'} != {MANIFEST['camera']['tag']}")

    for msg in errors:
        print(f"ERROR: {msg}")
    for msg in warnings:
        print(f"WARN:  {msg}")
    if errors:
        return 1
    print("Toolchain OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
