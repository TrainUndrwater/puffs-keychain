#!/usr/bin/env python3
"""Remove the old recordings (.wav) from the Puffs SD card's puffs/inbox, ONLY those with a checked copy in a backup.

Each card file is hashed and must match the backup's MANIFEST.sha256 entry AND the backup's own copy (same size, same
hash). Anything else is skipped and reported. The inbox folder, .part files and everything else stay.
Dry run by default; --go removes (for real, not into the card's .Trashes).

  python3 tools/sd_clear_inbox.py                      # dry run
  python3 tools/sd_clear_inbox.py --go                 # remove
"""
import argparse, hashlib, os, sys
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("--card", default="/Volumes/NO NAME")
ap.add_argument("--backup", default=str(Path(__file__).resolve().parents[1] / "sd-backup" / "2026-12-23-1357"))
ap.add_argument("--go", action="store_true")
a = ap.parse_args()

card, bk = Path(a.card), Path(a.backup)
inbox = card / "puffs" / "inbox"
if not inbox.is_dir():
    sys.exit(f"no puffs/inbox on {card}: is Puffs' card in the Mac?")
man = {}
for line in open(bk / "MANIFEST.sha256"):
    d, p = line.rstrip("\n").split("  ", 1)
    man[p] = d

def sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()

ok, skip, other = [], [], []
for e in sorted(os.listdir(inbox)):
    p = inbox / e
    if not p.is_file():
        continue
    if not e.lower().endswith(".wav"):
        other.append(e); continue
    rel = f"puffs/inbox/{e}"
    copy = bk / "card" / rel
    d = man.get(rel)
    if d and copy.is_file() and copy.stat().st_size == p.stat().st_size and sha(p) == d and sha(copy) == d:
        ok.append(p)
    else:
        skip.append(e)
print(f"{len(ok)} recordings have a matching copy in the backup; {len(skip)} don't (kept); {len(other)} other files (kept)")
if not a.go:
    print("dry run: nothing removed. Add --go to remove them.")
    sys.exit(0)
gone = 0
for p in ok:
    p.unlink(); gone += 1
os.sync()
left = sum(1 for e in os.listdir(inbox) if e.lower().endswith(".wav"))
print(f"removed {gone}; .wav left in the inbox: {left}")
