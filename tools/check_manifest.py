#!/usr/bin/env python3
"""Verifica que el manifiesto y los binarios publicados sean coherentes."""
import hashlib
import json
import pathlib
import sys

REQUIRED = (
    "sketch", "board", "fqbn", "partition_scheme", "core", "arduino_cli",
    "libraries", "camera", "fw_version", "commit", "dirty", "built_at", "files",
)


def main():
    path = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else pathlib.Path("build/manifest.json")
    if not path.is_file():
        sys.exit(f"ERROR: no existe {path}")
    data = json.loads(path.read_text(encoding="utf-8"))

    for key in REQUIRED:
        if key not in data:
            sys.exit(f"ERROR: falta la clave {key} en el manifiesto")

    if data["sketch"] != "esp32cam-newcore":
        sys.exit(f"ERROR: sketch inesperado: {data['sketch']}")

    files = data["files"]
    expected = {f"{data['sketch']}.ino.bin", f"{data['sketch']}.ino.merged.bin"}
    if set(files) != expected:
        sys.exit(f"ERROR: binarios inesperados: {sorted(files)}")

    for name, meta in files.items():
        binary = path.parent / name
        if not binary.is_file():
            sys.exit(f"ERROR: falta {binary}")
        size = binary.stat().st_size
        digest = hashlib.sha256(binary.read_bytes()).hexdigest()
        if size != meta["size"]:
            sys.exit(f"ERROR: tamano de {name}: {size} != {meta['size']}")
        if digest != meta["sha256"]:
            sys.exit(f"ERROR: sha256 de {name} no coincide")

    print(f"Manifest OK: {data['sketch']} v{data['fw_version']} commit={data['commit']} dirty={data['dirty']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
