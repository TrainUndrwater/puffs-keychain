#!/usr/bin/env python3
"""Open screens on the keychain quietly (POST /api/show) and screenshot each one,
for the guide. Loads the token from the companion config itself; never prints it.
Usage: tools/puffs_show.py OUT_DIR [home apps chat pals settings watching] [--host 192.168.1.50]"""
import argparse, json, os, subprocess, sys, time, urllib.request
from pathlib import Path
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)
import puffs_host  # noqa: E402  (the saved address first)

ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("screens", nargs="*", default=["home", "apps", "chat", "pals", "settings", "watching"])
ap.add_argument("--host", default=None)
a = ap.parse_args()
a.host = a.host or puffs_host.keychain_host()
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
Path(a.out).mkdir(parents=True, exist_ok=True)
shot = Path(__file__).with_name("puffs_screen.py")
for name in a.screens:
    req = puffs_sign.request(f"http://{a.host}/api/show", token, name.encode(), "POST")
    try:
        urllib.request.urlopen(req, timeout=10).read()
    except Exception as e:
        print(f"{name}: couldn't open it ({e})")
        continue
    time.sleep(2.5)   # let it slide in and settle
    subprocess.run([sys.executable, str(shot), str(Path(a.out) / f"{name}.png"), "--host", a.host, "--round"], check=False)
req = puffs_sign.request(f"http://{a.host}/api/show", token, b"home", "POST")
urllib.request.urlopen(req, timeout=10).read()
print("back home")
