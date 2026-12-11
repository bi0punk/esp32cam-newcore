#!/usr/bin/env bash
# Empaqueta el contenido versionado (HEAD) en un ZIP con carpeta canónica.
set -euo pipefail
cd "$(dirname "$0")/.."

OUT="${1:-release/esp32cam-newcore-src.zip}"
mkdir -p "$(dirname "$OUT")"
git archive --format=zip --prefix=esp32cam-newcore/ -o "$OUT" HEAD
echo ">> ZIP fuente: $OUT"
