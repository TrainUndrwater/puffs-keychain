#!/usr/bin/env python3
"""Log the keychain's battery over Wi-Fi (GET /api/status every few minutes) to a CSV,
for a real discharge rate. Loads the token from the companion config; never prints it.
Usage: tools/battery_log.py [--host 192.168.1.50] [--every 300] [--out ~/Documents/Puffs/Logs/puffs-battery.csv]
Prints the %/hour so far after each reading. Ctrl-C to stop."""
import argparse, json, os, time, urllib.request
from datetime import datetime
from pathlib import Path
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402  (signed requests to the keychain)
import puffs_host  # noqa: E402  (the saved address first)

ap = argparse.ArgumentParser()
ap.add_argument("--host", default=None)
ap.add_argument("--every", type=int, default=300)
ap.add_argument("--out", default="~/Documents/Puffs/Logs/puffs-battery.csv")
a = ap.parse_args()
a.host = a.host or puffs_host.keychain_host()
cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
token = os.environ.get("PUFFS_TOKEN") or cfg.get("token", "")
out = Path(a.out).expanduser()
new = not out.exists()
first = None
with out.open("a") as f:
    if new:
        f.write("time,battery_percent,charging,note\n")
    while True:
        now = datetime.now()
        try:
            req = puffs_sign.request(f"http://{a.host}/api/status", token)
            s = json.loads(urllib.request.urlopen(req, timeout=10).read())
            pct, chg, note = s.get("battery_percent"), s.get("charging"), ""
        except Exception as e:
            pct, chg, note = "", "", f"unreachable ({type(e).__name__})"
        f.write(f"{now.isoformat(timespec='seconds')},{pct},{chg},{note}\n"); f.flush()
        line = f"[{now:%H:%M}] {pct}% {'charging' if chg else ''}{note}"
        if isinstance(pct, (int, float)) and not chg:
            if first is None or first[1] < pct:   # start over after a charge
                first = (now, pct)
            hours = (now - first[0]).total_seconds() / 3600
            if hours >= 0.25:
                line += f"  ({(first[1] - pct) / hours:.1f} %/hour over {hours:.1f} h)"
        print(line, flush=True)
        time.sleep(a.every)
