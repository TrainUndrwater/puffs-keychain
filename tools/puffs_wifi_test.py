#!/usr/bin/env python3
"""
Check that the keychain answers over Wi-Fi and that a recording copies to the Mac.

    python3 tools/puffs_wifi_test.py
    python3 tools/puffs_wifi_test.py --host 192.168.1.50    # if puffs.local doesn't resolve

Reads the device address and token from ~/.config/puffs/config.json (written
by tools/set_sync_token.py). Lists the recordings on the keychain, copies the
smallest real one to ~/Puffs/wifi-test/ and checks its size. Nothing is
deleted from the keychain. Prints no secrets.
"""
import argparse
import json
import time
import urllib.request
from pathlib import Path

sys_path_dir = Path(__file__).resolve().parent
import sys
sys.path.insert(0, str(sys_path_dir))
from puffs_host import keychain_base
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)

cfg = json.loads((Path.home() / ".config/puffs/config.json").read_text())
ap = argparse.ArgumentParser()
ap.add_argument("--host", help="the keychain's IP address (from its log or your router), instead of puffs.local")
args = ap.parse_args()
base, token = keychain_base(cfg.get("device", "http://puffs.local")), cfg["token"]
if args.host:
    base = "http://" + args.host


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *a, **k):
        return None


_OPENER = urllib.request.build_opener(_NoRedirect)


def get(path, timeout=60):
    req = puffs_sign.request(base + path, token)
    t = time.time()
    with _OPENER.open(req, timeout=timeout) as r:   # no redirects: the token stays here
        return r.read(), time.time() - t


try:
    body, dt = get("/api/status", 15)
except Exception as e:
    raise SystemExit(f"The keychain didn't answer at {base} ({e}). Is it plugged in and on Wi-Fi?")
status = json.loads(body)
print(f"Keychain answered in {dt:.1f} s: " + ", ".join(f"{k} {v}" for k, v in status.items() if k != "token"))

body, _ = get("/api/files")
files = json.loads(body)
files = files if isinstance(files, list) else files.get("files", [])
print(f"{len(files)} recording(s) waiting on the keychain")
real = sorted((f for f in files if f.get("size", 0) > 50_000), key=lambda f: f["size"])
if not real:
    raise SystemExit("No recordings big enough to test with yet.")
f = real[0]
name = Path(f["name"]).name   # never a path from the device
if name != f["name"] or not name.endswith(".wav"):
    raise SystemExit("The keychain sent an odd file name; stopping.")
data, dt = get("/api/files/" + f["name"], 120)
out = Path.home() / "Puffs" / "wifi-test"
out.mkdir(parents=True, exist_ok=True)
(out / name).write_bytes(data)
ok = len(data) == f["size"]
print(f"Copied {f['name']}: {len(data):,} of {f['size']:,} bytes in {dt:.1f} s ({len(data) / dt / 1024:.0f} KB/s) "
      f"-> {out / f['name']}  {'OK' if ok else 'SIZE MISMATCH'}")
