#!/usr/bin/env python3
"""Open screens on the keychain quietly (POST /api/show) and screenshot each one,
for the guide. Loads the token from the companion config itself; never prints it.
Usage: tools/puffs_show.py OUT_DIR [home apps chat pals settings watching] [--host 10.0.4.191]"""
import argparse, json, os, subprocess, sys, time, urllib.request
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("screens", nargs="*", default=["home", "apps", "chat", "pals", "settings", "watching"])
ap.add_argument("--host", default="10.0.4.191")
a = ap.parse_args()
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
Path(a.out).mkdir(parents=True, exist_ok=True)
shot = Path(__file__).with_name("puffs_screen.py")
for name in a.screens:
    req = urllib.request.Request(f"http://{a.host}/api/show", data=name.encode(), method="POST",
                                 headers={"X-Puffs-Token": token})
    try:
        urllib.request.urlopen(req, timeout=10).read()
    except Exception as e:
        print(f"{name}: couldn't open it ({e})")
        continue
    time.sleep(2.5)   # let it slide in and settle
    subprocess.run([sys.executable, str(shot), str(Path(a.out) / f"{name}.png"), "--host", a.host, "--round"], check=False)
req = urllib.request.Request(f"http://{a.host}/api/show", data=b"home", method="POST", headers={"X-Puffs-Token": token})
urllib.request.urlopen(req, timeout=10).read()
print("back home")
