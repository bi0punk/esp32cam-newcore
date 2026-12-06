#!/usr/bin/env python3
"""Genera ui_index.h a partir de web/index.html (cadena PROGMEM)."""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "web" / "index.html"
DST = ROOT / "ui_index.h"
DELIM = "UIHTML"

src = SRC.read_text(encoding="utf-8")
if f"){DELIM}\"" in src:
    sys.exit(f"El HTML contiene el delimitador {DELIM}")

out = (
    "#pragma once\n"
    "// Generado por tools/gen_ui.py — no editar a mano.\n"
    f'static const char UI_INDEX_HTML[] PROGMEM = R"{DELIM}(' + src + f'){DELIM}";\n'
)
DST.write_text(out, encoding="utf-8")
print(f"ui_index.h generado: {len(src)} bytes de HTML")
