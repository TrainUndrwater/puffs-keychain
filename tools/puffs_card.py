#!/usr/bin/env python3
"""Put today's weather card (Open-Meteo, as the bridge makes it) straight into
the keychain's chat, to see how it looks without asking. Loads the token from
the companion config itself; never prints it.
Usage: tools/puffs_card.py [--host 192.168.1.50] [--city NAME]"""
import argparse, json, os, sys, urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "companion"))
import puffs_forecast  # noqa: E402
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)
import puffs_host  # noqa: E402  (the saved address first)

ap = argparse.ArgumentParser()
ap.add_argument("--host", default=None)
ap.add_argument("--city", help="show this city name instead (for screenshots)")
a = ap.parse_args()
a.host = a.host or puffs_host.keychain_host()
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
w = puffs_forecast.fetch()
if not w:
    sys.exit("no ~/.config/puffs/weather.json")
if a.city:
    w["card"]["city"] = a.city
body = json.dumps(w["card"], ensure_ascii=False).encode()
req = puffs_sign.request(f"http://{a.host}/api/card", token, body, "POST", {"Content-Type": "application/json"})
with urllib.request.urlopen(req, timeout=20) as r:
    print(r.read().decode(), f"({len(body)} B: {w['text']})")
