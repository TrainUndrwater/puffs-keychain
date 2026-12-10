#!/usr/bin/env python3
"""Print the keychain's card event log (boots, crashes, power, Wi-Fi).
Loads the token from the companion config itself; never prints it.
Usage: tools/puffs_events.py [--old] [--host 10.0.4.191]"""
import argparse, json, os, sys, urllib.request
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("--host", default="10.0.4.191")
ap.add_argument("--old", action="store_true", help="the previous log (events.old)")
a = ap.parse_args()
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
name = "events.old" if a.old else "events.log"
req = urllib.request.Request(f"http://{a.host}/api/files/{name}", headers={"X-Puffs-Token": token})
try:
    with urllib.request.urlopen(req, timeout=15) as r:
        sys.stdout.write(r.read().decode("utf-8", "replace"))
except Exception as e:
    sys.exit(f"couldn't read {name}: {e}")
