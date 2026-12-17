#!/usr/bin/env python3
"""Comprueba que el repositorio no contenga secretos reales.

- app_config.h no debe traer SSID/clave WiFi por defecto.
- Ningun archivo versionado puede contener un token cuyo SHA-256 coincida con
  un secreto comprometido conocido (solo se guardan hashes).
"""
import hashlib
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent

# SHA-256 de secretos comprometidos que no deben reaparecer en el repo.
FORBIDDEN_TOKEN_HASHES = {
    "1b202bd33308a6d7606046f8c72e7bc30f4ad2c9e1e78abf47415b55d116df4a",
}

TEXT_EXT = {".h", ".cpp", ".ino", ".md", ".json", ".sh", ".py", ".yml", ".yaml", ".txt", ".html", ".csv", ""}
TOKEN_RE = re.compile(r"[A-Za-z0-9]{6,64}")


def check_defaults():
    text = (ROOT / "app_config.h").read_text(encoding="utf-8")
    errors = []
    for macro in ("DEF_WIFI_SSID", "DEF_WIFI_PASS"):
        m = re.search(rf'#define\s+{macro}\s+"([^"]*)"', text)
        if not m:
            errors.append(f"falta {macro} en app_config.h")
        elif m.group(1):
            errors.append(f"{macro} no debe tener valor por defecto")
    return errors


def tracked_files():
    out = subprocess.run(["git", "-C", str(ROOT), "ls-files"], capture_output=True, text=True)
    if out.returncode != 0:
        return [p for p in ROOT.rglob("*") if p.is_file() and ".git" not in p.parts and "build" not in p.parts]
    return [ROOT / line for line in out.stdout.splitlines() if line.strip()]


def check_tokens():
    errors = []
    for path in tracked_files():
        if path.suffix.lower() not in TEXT_EXT or not path.is_file():
            continue
        try:
            data = path.read_text(encoding="utf-8", errors="ignore")
        except OSError:
            continue
        for m in TOKEN_RE.finditer(data):
            if hashlib.sha256(m.group(0).encode()).hexdigest() in FORBIDDEN_TOKEN_HASHES:
                line = data.count("\n", 0, m.start()) + 1
                errors.append(f"{path.relative_to(ROOT)}:{line} contiene un secreto comprometido")
    return errors


def iter_history_blobs():
    """Contenido de todos los blobs alcanzables del repositorio (si hay .git)."""
    if not (ROOT / ".git").exists():
        return
    listing = subprocess.run(["git", "-C", str(ROOT), "rev-list", "--objects", "--all"],
                             capture_output=True, text=True)
    if listing.returncode != 0:
        return
    for line in listing.stdout.splitlines():
        parts = line.split(" ", 1)
        sha = parts[0]
        check = subprocess.run(
            ["git", "-C", str(ROOT), "cat-file", "-t", sha],
            capture_output=True, text=True)
        if check.stdout.strip() != "blob":
            continue
        blob = subprocess.run(["git", "-C", str(ROOT), "cat-file", "blob", sha],
                              capture_output=True)
        if blob.returncode == 0 and 0 < len(blob.stdout) <= 5 * 1024 * 1024:
            yield sha, blob.stdout


def check_history():
    errors = []
    for sha, raw in iter_history_blobs():
        data = raw.decode("utf-8", errors="ignore")
        for m in TOKEN_RE.finditer(data):
            if hashlib.sha256(m.group(0).encode()).hexdigest() in FORBIDDEN_TOKEN_HASHES:
                errors.append(f"historial git: blob {sha[:10]} contiene un secreto comprometido")
                break
    return errors


def main():
    errors = check_defaults() + check_tokens() + check_history()
    if errors:
        for e in errors:
            print("SECRET:", e, file=sys.stderr)
        return 1
    print("Sin secretos conocidos en el repositorio")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
