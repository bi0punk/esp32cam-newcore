#!/usr/bin/env python3
"""Genera build/manifest.json tras compilar."""
import datetime
import hashlib
import json
import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOLCHAIN = json.loads((ROOT / "tools" / "toolchain.json").read_text(encoding="utf-8"))


def git(args):
    try:
        return subprocess.run(
            ["git", "-C", str(ROOT)] + args,
            capture_output=True, text=True, check=True,
        ).stdout.strip()
    except Exception:
        return ""


def main():
    out_dir = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / "build"
    sketch = TOOLCHAIN["sketch"]

    fw_match = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', (ROOT / "app_config.h").read_text())
    fw_version = fw_match.group(1) if fw_match else "desconocida"

    commit = os.environ.get("BUILD_COMMIT") or git(["rev-parse", "HEAD"]) or "unknown"
    dirty_env = os.environ.get("BUILD_DIRTY")
    if dirty_env is not None:
        dirty = dirty_env.strip().lower() in ("1", "true", "yes")
    else:
        dirty = bool(git(["status", "--porcelain"]))

    files = {}
    for suffix in ("ino.bin", "ino.merged.bin"):
        name = f"{sketch}.{suffix}"
        path = out_dir / name
        if not path.is_file():
            sys.exit(f"ERROR: falta {path}")
        files[name] = {
            "size": path.stat().st_size,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        }

    manifest = {
        "sketch": sketch,
        "board": TOOLCHAIN["board"],
        "fqbn": TOOLCHAIN["fqbn"],
        "partition_scheme": TOOLCHAIN["partition_scheme"],
        "core": TOOLCHAIN["core"],
        "arduino_cli": TOOLCHAIN["arduino_cli"],
        "libraries": TOOLCHAIN["libraries"],
        "camera": TOOLCHAIN["camera"],
        "fw_version": fw_version,
        "commit": commit,
        "dirty": dirty,
        "built_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "files": files,
    }

    path = out_dir / "manifest.json"
    path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(f">> manifiesto: {path}")
    for name, meta in files.items():
        print(f"   {name}: {meta['size']} bytes  sha256={meta['sha256']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
