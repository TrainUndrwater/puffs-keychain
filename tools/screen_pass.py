#!/usr/bin/env python3
"""One light screen pass on the keychain (owner, 19 Dec 4:00 PM), with no cable and no route to it: the
bridge tells it in its answer to the next battery.log push (every 2 minutes while its Wi-Fi is up); it runs
once it has been untouched for 2 minutes, outside the quiet hours (firmware/main/screen_pass.c), and its
"st ..." lines come back in ~/Library/Logs/puffs-battery.log at the push after.
Usage: tools/screen_pass.py arm | tools/screen_pass.py read [--since HH:MM]"""
import argparse, json, re, sys, urllib.request
from pathlib import Path

LOG = Path("~/Library/Logs/puffs-battery.log").expanduser()

ap = argparse.ArgumentParser()
ap.add_argument("what", choices=["arm", "read"])
ap.add_argument("--port", type=int, default=8765)
ap.add_argument("--since", default="")
a = ap.parse_args()
if a.what == "arm":
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/api/screen-pass", data=b"{}", method="POST")
    urllib.request.urlopen(req, timeout=5).read()
    print("armed: the keychain hears at its next push (<= 2 min with Wi-Fi up), runs after 2 min untouched")
    sys.exit(0)
rows = []
for line in LOG.read_text(errors="replace").splitlines():
    m = re.match(r"(\S+ (\d\d:\d\d):\d\d) \+\d+s (st .*|alerts pull.*|sheet .*|zzz fps.*)", line)
    if m and m.group(2) >= a.since:
        rows.append(f"{m.group(2)}  {m.group(3)}")
print("\n".join(rows[-60:]) or "no screen pass lines yet")
