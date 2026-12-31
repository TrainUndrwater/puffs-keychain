#!/usr/bin/env python3
"""Battery use per rest stage from the keychain's battery.log (owner, 17 Dec 6:02 PM: battery test).

    tools/battery_report.py /Volumes/<card>/puffs/battery.log [more logs...]
    tools/battery_report.py --fetch      # copies it off the keychain over Wi-Fi first (on this Mac)
    tools/battery_report.py              # the copy the bridge keeps: ~/Documents/Puffs/Logs/puffs-battery.log

Each minute the keychain writes "tick <pct>% <mV>mV usb U chg C stage S ...". Every pair of
ticks on battery (no USB, not charging) at most 3 minutes apart counts toward the stage of the
first one. A deep sleep counts from its "deep sleep" line to the next tick after it woke.
Prints, per stage: hours seen, % per hour and mV per hour (mV moves sooner than % does), and
roughly how many hours a full charge lasts at that rate.
"""
import re
import sys
from datetime import datetime

LINE = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) \+\d+s (.*)$")
MICAMP = re.compile(r" mic (\d) amp (\d)")
TICK = re.compile(r"tick (-?\d+)% (\d+)mV usb (\d) chg (\d) stage (\w+)")


def read(paths):
    out = []
    for p in paths:
        with open(p, errors="replace") as f:
            for raw in f:
                m = LINE.match(raw.strip())
                if m:
                    out.append((datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S"), m.group(2)))
    out.sort(key=lambda x: x[0])
    return out


def report(entries):
    per = {}   # stage -> [seconds, pct drop, mV drop]
    prev = None          # (time, pct, mv, stage) of the last tick on battery
    asleep_from = None   # (time, pct, mv) at a "deep sleep" line
    for t, what in entries:
        if what.startswith("deep sleep"):
            asleep_from = (t, prev[1], prev[2]) if prev and (t - prev[0]).total_seconds() < 180 else None
            prev = None
            continue
        m = TICK.match(what)
        if not m:
            continue
        pct, mv, usb, chg, stage = int(m[1]), int(m[2]), m[3] == "1", m[4] == "1", m[5]
        if what.endswith(" ble linked"):   # Bluetooth nudges with the Mac linked (docs/BLE.md): its own row
            stage += " (Mac linked)"
        if usb or chg:
            prev = asleep_from = None
            continue
        if asleep_from:
            secs = (t - asleep_from[0]).total_seconds()
            if secs > 0:
                s = per.setdefault("deep sleep", [0, 0, 0])
                s[0] += secs; s[1] += asleep_from[1] - pct; s[2] += asleep_from[2] - mv
            asleep_from = None
        if prev and 0 < (t - prev[0]).total_seconds() <= 180:
            s = per.setdefault(prev[3], [0, 0, 0])
            s[0] += (t - prev[0]).total_seconds(); s[1] += prev[1] - pct; s[2] += prev[2] - mv
        prev = (t, pct, mv, stage)
    return per


def fetch():
    import argparse
    import os
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "companion"))
    import puffs_sync
    cfg = puffs_sync.load_config(argparse.Namespace(config="~/.config/puffs/config.json"))
    path = puffs_sync.fetch_battery_log(cfg)
    if not path:
        print("Couldn't reach the keychain (is it on Wi-Fi?)")
    return path


def main(argv):
    from pathlib import Path
    if "--fetch" in argv:
        argv = [a for a in argv if a != "--fetch"]
        p = fetch()
        if p and not argv:
            argv = [str(p)]
    if not argv:
        kept = Path("~/Documents/Puffs/Logs/puffs-battery.log").expanduser()
        if not kept.exists():
            print(__doc__.strip())
            return 2
        argv = [str(kept)]
    entries = read(argv)
    per = report(entries)
    if not per:
        print("No time on battery in the log yet.")
        return 1
    print(f"{'stage':<11} {'hours':>6} {'%/hour':>7} {'mV/hour':>8} {'full lasts':>11}")
    for stage in ("awake", "time", "off", "zzz", "dot", "deep sleep"):
        if stage not in per:
            continue
        secs, dp, dmv = per[stage]
        h = secs / 3600
        rate = dp / h if h else 0
        lasts = f"~{100 / rate:.0f} h" if rate > 0 else "-"
        print(f"{stage:<11} {h:6.1f} {rate:7.1f} {dmv / h if h else 0:8.0f} {lasts:>11}")
    mic = [m for _, w in entries for m in [MICAMP.search(w)] if m and w.startswith("tick")]
    if mic:
        print(f"mic on in {100 * sum(m[1] == '1' for m in mic) / len(mic):.0f}% of minutes, "
              f"speaker amp on in {100 * sum(m[2] == '1' for m in mic) / len(mic):.0f}% ({len(mic)} minutes)")
    print("(% comes from the fuel gauge in 1 % steps: trust a stage after a few hours of it)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
