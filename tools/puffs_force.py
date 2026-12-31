#!/usr/bin/env python3
"""Force's presses (firmware/main/force_app.c): fetch the last 60 from the card as Force left them, a table and, with --out,
the file itself. Only reads. Usage: tools/puffs_force.py [--old] [--out presses.txt] [--host puffs.local]
Loads the token from the companion config itself; never prints it."""
import argparse
import json
import os
import re
import sys
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_sign  # noqa: E402
import puffs_host  # noqa: E402  (the saved address first)

HEAD = re.compile(r"press (\d+) (-?\d+) (\w+) (\d+) ms, popped (\d+), fingers (\d+)(, a drag)?:")


def parse(text):
    """[{n, at, label, ms, popped, fingers, drag, curve: [(ms, size, roll, jolt)]}]"""
    out = []
    for line in text.splitlines():
        m = HEAD.match(line)
        if m:
            out.append({"n": int(m[1]), "at": int(m[2]), "label": m[3], "ms": int(m[4]), "popped": int(m[5]), "fingers": int(m[6]),
                        "drag": bool(m[7]), "curve": []})
        elif out and line.strip():
            out[-1]["curve"].append(tuple(int(v) for v in line.split()))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default=None)
    ap.add_argument("--old", action="store_true", help="the time before")
    ap.add_argument("--out")
    a = ap.parse_args()
    a.host = a.host or puffs_host.keychain_host()
    cfg = json.loads(Path("~/.config/puffs/config.json").expanduser().read_text())
    req = puffs_sign.request(f"http://{a.host}/api/files/force.{'old' if a.old else 'log'}", os.environ.get("PUFFS_TOKEN") or cfg.get("token", ""))
    with urllib.request.urlopen(req, timeout=15) as r:
        text = r.read().decode("utf-8", "replace")
    if a.out:
        Path(a.out).write_text(text)
    for p in parse(text):
        most = [max((c[k] for c in p["curve"]), default=0) for k in (1, 2, 3)]
        print(f"{p['n']:3} {p['label']:6} {p['ms']:5} ms  size {most[0]:3}  roll {most[1] / 10:4.1f} px  jolt {most[2]:4} mg  popped {p['popped']}{'  drag' if p['drag'] else ''}")


if __name__ == "__main__":
    main()
