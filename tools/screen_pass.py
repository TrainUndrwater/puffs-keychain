#!/usr/bin/env python3
"""One light screen pass on the keychain (owner, 19 Dec 4:00 PM), with no cable and no route to it: the
bridge tells it in its answer to the next battery.log push (every 2 minutes while its Wi-Fi is up); it runs
once it has been untouched for 2 minutes, outside the quiet hours (firmware/main/screen_pass.c), and its
"st ..." lines come back in ~/Documents/Puffs/Logs/puffs-battery.log at the push after.
A soak (owner 19 Dec 4:53 PM) is the same steps round after round: soak --minutes 10 (one round is ~72 s;
20 rounds at most; a touch or the quiet hours stop it). summary --since HH:MM gives per step fps min/median,
the memory floors and any restart since.
Usage: tools/screen_pass.py arm [--rounds N] | soak [--minutes M] | read [--since HH:MM] | summary --since HH:MM"""
import argparse, json, math, re, statistics, sys, urllib.request
from pathlib import Path

LOG = Path("~/Documents/Puffs/Logs/puffs-battery.log").expanduser()

ap = argparse.ArgumentParser()
ap.add_argument("what", choices=["arm", "soak", "read", "summary"])
ap.add_argument("--rounds", type=int, default=1)
ap.add_argument("--minutes", type=float, default=10)
ap.add_argument("--day", default="")
ap.add_argument("--port", type=int, default=8765)
ap.add_argument("--since", default="")
a = ap.parse_args()
ROUND_S = 142   # with the two Nest player steps (19 Dec 5:20 PM) and the curved bar A/B (22 Dec)
if a.what in ("arm", "soak"):
    rounds = a.rounds if a.what == "arm" else math.ceil(a.minutes * 60 / ROUND_S)
    rounds = max(1, min(rounds, 20))
    req = urllib.request.Request(f"http://127.0.0.1:{a.port}/api/screen-pass", data=json.dumps({"rounds": rounds}).encode(),
                                 method="POST", headers={"Content-Type": "application/json"})
    urllib.request.urlopen(req, timeout=5).read()
    print(f"armed ({rounds} round{'s' if rounds > 1 else ''}, ~{rounds * ROUND_S // 60 or 1} min): the keychain hears at its "
          "next push (<= 2 min with Wi-Fi up), runs after 2 min untouched")
    sys.exit(0)
if a.what == "summary":
    day = a.day or __import__("datetime").date.today().isoformat()   # today unless --day YYYY-MM-DD
    steps, ilow, iblk, pblk, restarts, end = {}, [], [], [], [], ""
    for line in LOG.read_text(errors="replace").splitlines():
        m = re.match(r"(\S+) (\d\d:\d\d):\d\d \+\d+s (.*)", line)
        if not m or f"{m.group(1)} {m.group(2)}" < f"{day} {a.since}":
            continue
        hh, t = m.group(2), m.group(3)
        f = re.match(r"st (.+?) fps ([\d.]+) .* imin (\d+)", t)
        if f:
            steps.setdefault(f.group(1), []).append(float(f.group(2)))
        mem = re.search(r"internal low (\d+) KB, internal block min (\d+) KB, PSRAM block min (\d+) KB", t)
        if mem:
            ilow.append(int(mem.group(1))); iblk.append(int(mem.group(2))); pblk.append(int(mem.group(3)))
        if t.startswith("reset reason") or t.startswith("boot ("):
            restarts.append(f"{hh} {t[:60]}")
        if t.startswith("st soak") or t.startswith("st aborted") or t.startswith("st end"):
            end = t
    print(f"{'step':40} {'n':>3} {'min':>6} {'median':>7}")
    for k, v in steps.items():
        print(f"{k[:40]:40} {len(v):>3} {min(v):>6.1f} {statistics.median(v):>7.1f}")
    if ilow:
        print(f"memory floors: internal low {min(ilow)} KB, internal block {min(iblk)} KB, PSRAM block {min(pblk)} KB"
              f" (first round {ilow[0]}/{iblk[0]}/{pblk[0]}, last {ilow[-1]}/{iblk[-1]}/{pblk[-1]})")
    print("restarts: " + ("; ".join(restarts) if restarts else "none"))
    print("ended: " + (end or "not yet"))
    sys.exit(0)
rows = []
for line in LOG.read_text(errors="replace").splitlines():
    m = re.match(r"(\S+ (\d\d:\d\d):\d\d) \+\d+s (st .*|alerts pull.*|now pull.*|sheet .*|zzz fps.*)", line)
    if m and m.group(2) >= a.since:
        rows.append(f"{m.group(2)}  {m.group(3)}")
print("\n".join(rows[-60:]) or "no screen pass lines yet")
