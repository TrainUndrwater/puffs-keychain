#!/usr/bin/env python3
"""Print the keychain's card event log (boots, crashes, power, Wi-Fi).
Loads the token from the companion config itself; never prints it.
Usage: tools/puffs_events.py [--old] [--host 192.168.1.50]"""
import argparse, json, os, sys, urllib.request
from pathlib import Path
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)
import puffs_host  # noqa: E402  (the saved address first)

ap = argparse.ArgumentParser()
ap.add_argument("--host", default=None)
ap.add_argument("--old", action="store_true", help="the previous log (events.old)")
a = ap.parse_args()
a.host = a.host or puffs_host.keychain_host()
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
name = "events.old" if a.old else "events.log"
req = puffs_sign.request(f"http://{a.host}/api/files/{name}", token)
try:
    with urllib.request.urlopen(req, timeout=15) as r:
        sys.stdout.write(r.read().decode("utf-8", "replace"))
except Exception as e:
    sys.exit(f"couldn't read {name}: {e}")
