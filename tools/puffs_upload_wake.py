#!/usr/bin/env python3
"""Puts a "Hey Puffs" wake word model on the keychain's card (puffs/wake).

    python3 tools/puffs_upload_wake.py ~/Puffs/wakeword/out

The folder holds hey_puffs.tflite and hey_puffs.json (made by the training
steps in docs/BUILDING.md). The keychain uses them from its next start. The
token comes from ~/.config/puffs/config.json and is never printed.
"""
import argparse
import json
import sys
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from puffs_host import keychain_base
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)

ap = argparse.ArgumentParser()
ap.add_argument("src", help="folder with hey_puffs.tflite and hey_puffs.json")
ap.add_argument("--host", help="the keychain's IP address (default: puffs.local, then its last known address)")
args = ap.parse_args()
token = json.loads((Path.home() / ".config/puffs/config.json").read_text())["token"]
base = "http://" + args.host if args.host else keychain_base()
for name in ["hey_puffs.json", "hey_puffs.tflite"]:
    data = (Path(args.src).expanduser() / name).read_bytes()
    req = puffs_sign.request(base + "/api/wake/" + name, token, data, "PUT", {"Content-Type": "application/octet-stream"})
    with urllib.request.urlopen(req, timeout=60) as r:
        print(name, len(data), "bytes:", r.read().decode())
