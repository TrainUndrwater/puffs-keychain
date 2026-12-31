#!/usr/bin/env python3
"""Talks about a drawing (press talk over an open Gallery drawing, change it turn by turn, email it): reads the one line
Puffs writes for each in battery.log, and the Mac's in puffs-bridge.log. Read only; the lines hold numbers, never words.

  python3 tools/harness/gallery_talk.py [battery.log] [--mac puffs-bridge.log] [--last 20]

Puffs' line (firmware/main/gallery_talk_logic.c gt_line):
  gtalk 12 still: hung-up t4 c3/2/1/0+0 e1/1/0/0 int 38/23 ps 454 bar 58 msgs 2.1
  the drawing, its kind ("practice" after it: the silent one), how it ended, turns, changes asked/made/drawn from words/
  failed+joined with another, emails asked/sent/drafted/failed by Puffs itself, lowest internal KB free/largest block,
  lowest PSRAM KB, the talking bar's frames a second, seconds from the press to Messages ("-": never, or not measured)
After each practice round, PSRAM's largest free piece on home before it and after it, in KB:
  gtalk round 1 still: ps block 720 to 716
The Mac's (companion/puffs_live_memory.py drawing_line): gtalk mac: c3 e1/1/0/0
"""
import argparse
import re
import sys
from pathlib import Path

LOG = Path("~/Documents/Puffs/Logs/puffs-battery.log").expanduser()
MAC_LOG = Path("~/Library/Logs/puffs-bridge.log").expanduser()
INT_KB, BLOCK_KB, FPS, MSGS_S = 20, 12, 30, 5.0   # the brief's memory floor; a bar and a wait worth a look
LINE = re.compile(r"gtalk (\d+) (still|moving)( practice)?: ([a-z-]+) t(\d+) c(\d+)/(\d+)/(\d+)/(\d+)\+(\d+) e(\d+)/(\d+)/(\d+)/(\d+) "
                  r"int (\d+)/(\d+) ps (\d+) bar (\d+|-) msgs (\d+\.\d|-)")
ROUND = re.compile(r"gtalk round (\d+) (?:still|moving): ps block (\d+) to (\d+)")
PS_LOSS_KB = 64   # what the largest PSRAM piece may be down by after a whole practice
MAC = re.compile(r"gtalk mac: c(\d+) e(\d+)/(\d+)/(\d+)/(\d+)")
KEYS = ("id", "kind", "practice", "end", "turns", "asked", "made", "words", "failed", "joined", "mails", "sent", "drafts", "mail_failed",
        "int_kb", "block_kb", "psram_kb", "fps", "msgs_s")


def talks(text: str) -> list[dict]:
    out = []
    for m in LINE.finditer(text):
        t = dict(zip(KEYS, m.groups()))
        for k, v in t.items():
            if k == "practice":
                t[k] = bool(v)
            elif k == "msgs_s":
                t[k] = None if v == "-" else float(v)
            elif k not in ("kind", "end"):
                t[k] = None if v == "-" else int(v)
        out.append(t)
    return out


def wrong(t: dict) -> list[str]:
    """What needs a look in one talk, in plain words; empty: nothing."""
    w = []
    if t["int_kb"] < INT_KB or t["block_kb"] < BLOCK_KB:
        w.append(f"internal memory fell to {t['int_kb']} KB free, {t['block_kb']} KB in one piece (want {INT_KB} and {BLOCK_KB})")
    if t["end"] in ("dropped", "no-memory", "error"):
        w.append(f"the talk ended by itself: {t['end']}")
    if t["failed"]:
        w.append(f"{t['failed']} change(s) failed")
    if t["words"]:
        w.append(f"{t['words']} change(s) drawn from words instead of the picture")
    left = t["asked"] - t["made"] - t["words"] - t["failed"] - t["joined"]
    if left > 0:
        w.append(f"{left} change(s) had not landed when the talk ended")   # they may still land after it
    if left < 0:
        w.append("more changes finished than were asked: the counting is wrong")
    if t["mail_failed"]:
        w.append(f"{t['mail_failed']} email(s) failed")
    if t["fps"] is not None and t["fps"] < FPS:
        w.append(f"the talking bar ran at {t['fps']} fps")
    if t["turns"] and t["msgs_s"] is None:
        w.append("words were said but Messages never opened with the drawing")
    if t["msgs_s"] is not None and t["msgs_s"] > MSGS_S and not t["practice"] and not t["turns"]:
        w.append(f"Messages opened after {t['msgs_s']} s with nothing said")
    return w


def blocks(text: str) -> list[tuple[int, int]]:
    """The last practice's largest PSRAM pieces, (before, after) a round."""
    out = []
    for n, a, b in ROUND.findall(text):
        if n == "1":
            out = []
        out.append((int(a), int(b)))
    return out


def practice_ok(ts: list[dict], ps: list[tuple[int, int]], rounds: int = 3) -> tuple[bool, str]:
    """The last practice: every round, still and moving, five changes and a mail each, memory above the floor and given back."""
    p = [t for t in ts if t["practice"]][-2 * rounds:]
    if len(p) < 2 * rounds:
        return False, f"{len(p)} of {2 * rounds} practice talks in the log"
    kinds = {k: sum(t["kind"] == k for t in p) for k in ("still", "moving")}
    if kinds["still"] != rounds or kinds["moving"] != rounds:
        return False, f"{kinds['still']} still and {kinds['moving']} moving, not {rounds} of each"
    for i, t in enumerate(p, 1):
        bad = wrong(t)
        if t["made"] != 5 or t["sent"] != 1:
            bad.append(f"{t['made']} of 5 changes, {t['sent']} of 1 email")
        if bad:
            return False, f"round {i} ({t['kind']}): " + "; ".join(bad)
    if len(ps) != 2 * rounds:
        return False, f"the largest PSRAM piece was logged for {len(ps)} of {2 * rounds} rounds"
    if ps[0][0] - ps[-1][1] > PS_LOSS_KB:
        return False, "the largest PSRAM piece went " + " ".join(f"{a}>{b}" for a, b in ps) + f" KB (may lose {PS_LOSS_KB})"
    return True, (f"PSRAM piece {ps[0][0]} KB before, {ps[-1][1]} KB after; {len(p)} of {len(p)} whole; lowest internal {min(t['int_kb'] for t in p)} KB, block {min(t['block_kb'] for t in p)} KB, "
                  f"PSRAM {min(t['psram_kb'] for t in p)} KB, slowest bar {min((t['fps'] for t in p if t['fps'] is not None), default='-')} fps")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("log", nargs="?", default=str(LOG))
    ap.add_argument("--mac", default=str(MAC_LOG))
    ap.add_argument("--last", type=int, default=20)
    a = ap.parse_args(argv)
    try:
        text = Path(a.log).read_text(errors="replace")
    except OSError as e:
        print(f"can't read the log: {e.strerror}")
        return 2
    ts = talks(text)
    real = [t for t in ts if not t["practice"]][-a.last:]
    print(f"{len(real)} talk(s) about a drawing")
    bad = 0
    for t in real:
        w = wrong(t)
        bad += bool(w)
        print(f"  drawing {t['id']} ({t['kind']}): {t['end']}, {t['turns']} turn(s), {t['made']} of {t['asked']} change(s)" + ("".join(f"\n    look: {x}" for x in w)))
    try:
        macs = [tuple(map(int, m)) for m in MAC.findall(Path(a.mac).read_text(errors="replace"))][-a.last:]
    except OSError:
        macs = []
    if macs:
        print(f"through the Mac: {len(macs)} talk(s), {sum(m[0] for m in macs)} change(s) passed on, emails {sum(m[1] for m in macs)} asked, "
              f"{sum(m[2] for m in macs)} sent, {sum(m[3] for m in macs)} drafted, {sum(m[4] for m in macs)} failed")
    if any(t["practice"] for t in ts):
        ok, why = practice_ok(ts, blocks(text))
        bad += not ok
        print(f"practice: {'passed' if ok else 'FAILED'}, {why}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
