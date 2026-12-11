#!/usr/bin/env python3
"""Lee valores de tools/toolchain.json sin depender de jq."""
import json
import pathlib
import sys

MANIFEST = pathlib.Path(__file__).resolve().parent / "toolchain.json"


def main():
    if len(sys.argv) != 3 or sys.argv[1] != "get":
        sys.exit("uso: tools/toolchain.py get <clave[.subclave]>")
    value = json.loads(MANIFEST.read_text(encoding="utf-8"))
    for part in sys.argv[2].split("."):
        value = value[part]
    if isinstance(value, (dict, list)):
        sys.exit(f"{sys.argv[2]} no es un valor simple")
    print(value)


if __name__ == "__main__":
    main()
