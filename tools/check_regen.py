#!/usr/bin/env python3
"""Preflash guard (18 Dec): the build folder's sdkconfig is exactly what a fresh build folder gets
from sdkconfig.defaults + config/shipped.cfg + config/secrets.cfg. No setting lives only in a
build folder, where a clean build would lose it (MILESTONE 5 and 36-line strips did, 18 Dec).

Usage: check_regen.py <build dir> [secrets.cfg]   (needs ESP-IDF in the shell: idf.py)
Secret values are compared, never printed: only their names.
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

FW = Path(__file__).resolve().parent.parent / "firmware"
SECRET_KEYS = ("CONFIG_PUFFS_WIFI_SSID", "CONFIG_PUFFS_WIFI_PASSWORD", "CONFIG_PUFFS_WIFI2_SSID",
               "CONFIG_PUFFS_WIFI2_PASSWORD", "CONFIG_PUFFS_SYNC_TOKEN", "CONFIG_PUFFS_BRIDGE_URL",
               "CONFIG_PUFFS_BRIDGE_URL_AWAY", "CONFIG_PUFFS_AWAY_KEY")


def settings(path: Path) -> dict:
    out = {}
    for line in path.read_text().splitlines():
        if line.startswith("CONFIG_") and "=" in line:
            k, v = line.split("=", 1)
            out[k] = v
        elif line.startswith("# CONFIG_") and line.endswith(" is not set"):
            out[line[2:-11]] = "n"
    return out


def defaults(secrets: Path | None, ble: bool = False) -> str:
    parts = ["sdkconfig.defaults", "config/shipped.cfg"]
    if ble:   # a Bluetooth build (docs/BLE.md) is regenerated with config/ble.cfg, as it was built
        parts.append("config/ble.cfg")
    if secrets:
        parts.append(str(secrets))
    return ";".join(parts)


def differences(have: dict, fresh: dict) -> list[str]:
    out = []
    for k in sorted(set(have) | set(fresh)):
        if have.get(k) == fresh.get(k):
            continue
        if k in SECRET_KEYS:
            out.append(f"{k}: differs (value not shown)")
        else:
            out.append(f"{k}: build folder {have.get(k, '(absent)')}, fresh {fresh.get(k, '(absent)')}")
    return out


def main(argv) -> int:
    if len(argv) not in (2, 3):
        print(__doc__)
        return 2
    build = Path(argv[1]).resolve()
    secrets = Path(argv[2]).expanduser() if len(argv) == 3 else FW / "config" / "secrets.cfg"
    secrets = secrets if secrets.is_file() else None
    if not shutil.which("idf.py"):
        print("regen check: skipped (no ESP-IDF in this shell)")
        return 0
    ble = settings(build / "sdkconfig").get("CONFIG_PUFFS_BLE") == "y"
    tmp = Path(tempfile.mkdtemp(prefix="puffs-regen-"))
    try:
        r = subprocess.run(["idf.py", "-B", str(tmp), "-D", f"SDKCONFIG={tmp / 'sdkconfig'}",
                            "-D", f"SDKCONFIG_DEFAULTS={defaults(secrets, ble)}", "reconfigure"],
                           cwd=FW, capture_output=True, text=True)
        if r.returncode:
            print("regen check: FAILED (reconfigure failed)")
            return 1
        diff = differences(settings(build / "sdkconfig"), settings(tmp / "sdkconfig"))
        if not secrets:   # no secrets file here: the secret names may differ, everything else may not
            diff = [d for d in diff if not d.startswith(SECRET_KEYS)]
        for d in diff:
            print("regen check: " + d)
        if diff:
            print("regen check: FAILED (put the setting in config/shipped.cfg, or use a fresh build folder)")
            return 1
        print("regen check: a fresh build folder gives the same sdkconfig")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
