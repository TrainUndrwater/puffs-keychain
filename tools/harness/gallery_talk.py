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
The drawings in Messages, as each lands and as a call ends: drawing bubbles: 1 2 3, 0 lost
As a full view closes: drawing 2: full view closed, bubble bare 0 ms, small
Each drawing's wait and what came of it (firmware/main/draw_wait.c, draw.c; "bar back" more than 0, a bar at full before the
picture, another kind than was asked for, or a wait under 40 fps is a problem; the estimate against the real time is shown):
  drawing wait: 57.1 fps (512 frames in 8960 ms in view, the longest gap 40 ms); bar to 252 of 260 px, back 0 times
  drawing kind: a change of a still one, asked for still, came still
  drawing estimate: changed still, said 20.0 s, took 18.4 s, 136 KB in; its bar at 970 of 1000
Messages scrolled with drawings in it (firmware/main/ui_meas.c; under 20 fps is a problem: 31 Dec, small pictures enlarged as
they were drawn took it from 27-32 to 11):
  messages scroll: 28.4 fps, 210 kpx/fr (40 frames in ...
And the sent drawing's bubble (gallery_talk.c): gallery: your drawing's bubble made ahead in 21 ms, from 464 px; ...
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
BUBBLES = re.compile(r"(?:\+(\d+)s +)?drawing bubbles: ([\d ]+|none), (\d+) lost")
CLOSED = re.compile(r"drawing (\d+): full view closed, bubble bare (\d+) ms, (whole|small|black)")
BARE_MS = 300
MAC = re.compile(r"gtalk mac: c(\d+) e(\d+)/(\d+)/(\d+)/(\d+)")
WAIT = re.compile(r"drawing wait: (\d+\.\d) fps \((\d+) frames in (\d+) ms in view, the longest gap (\d+) ms\); bar to (\d+) of (\d+) px, back (\d+) times")
KIND = re.compile(r"drawing kind: (a|a practice) change of a (still|moving) one, asked for (still|moving), came (still|moving)")
EST = re.compile(r"drawing estimate: (new|changed) (still|moving), said (\d+\.\d) s, took (\d+\.\d) s, (\d+) KB in; its bar at (\d+) of 1000( \(practice, not counted\)| \(from its words, not counted\))?")
MINE = re.compile(r"gallery: your drawing's bubble (made ahead in|not made ahead,) (\d+) ms, from (\d+) px")
PRACTICE_START = "gtalk practice starts"
SCROLL = re.compile(r"messages scroll: (\d+\.\d) fps, \d+ kpx/fr \((\d+) frames in (\d+) ms")
SCROLL_FPS, SCROLL_MS = 20, 300   # (shorter: a nudge. By time, never by frames: the slow ones had four)
WAIT_FPS = 40     # the waiting bubble's floor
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


def bubbles(text: str) -> list[str]:
    """What's wrong with the drawings in Messages, from Puffs' "drawing bubbles: 1 2 3, 0 lost" (top to bottom, as each lands
    and as a call ends): one taken out, or one that changed places. Empty: every bubble kept its drawing and its place."""
    w, was, up, lost = [], [], 0, 0
    for t, ids, gone in BUBBLES.findall(text):
        now = [] if ids == "none" else [int(x) for x in ids.split()]
        if int(t or up) < up or int(gone) < lost:   # Puffs started again: its numbers too
            was, lost = [], 0
        up = int(t or up)
        if int(gone) > lost:
            w.append(f"{int(gone) - lost} drawing(s) taken out of Messages (had {was}, has {now})")
        stay = [i for i in was if i in now]
        if stay != [i for i in now if i in was] or (stay and now[:len(stay)] != stay):
            w.append(f"a drawing changed places in Messages (had {was}, has {now})")
        was, lost = now, int(gone)
    for n, ms, how in CLOSED.findall(text):   # full screen slid away: its bubble has a picture, the small one at least
        if int(ms) > BARE_MS or how == "black":
            w.append(f"drawing {n}'s bubble was black for {ms} ms after its full view closed (over {BARE_MS})")
    return w


def scrolls(text: str) -> list[float]:
    """Messages' scrolls while it had drawings in it, in frames a second."""
    out, has, up = [], False, 0
    for line in text.splitlines():
        t = re.search(r"\+(\d+)s ", line)
        if t:
            if int(t[1]) < up:   # started again: Messages is without its drawings
                has = False
            up = int(t[1])
        if m := BUBBLES.search(line):
            has = m[2] != "none"
        elif has and (m := SCROLL.search(line)) and int(m[3]) >= SCROLL_MS:
            out.append(float(m[1]))
    return out


def scroll_wrong(text: str) -> list[str]:
    s = scrolls(text)
    slow = [f for f in s if f < SCROLL_FPS]
    return [f"{len(slow)} of {len(s)} Messages scrolls with drawings in it ran under {SCROLL_FPS} fps (slowest {min(slow)})"] if slow else []


def look_wrong(text: str) -> list[str]:
    """What needs a look in the waits, the kinds and the bars."""
    w = []
    for fps, _, _, gap, at, full, back in WAIT.findall(text):
        if float(fps) < WAIT_FPS:
            w.append(f"a waiting bubble ran at {fps} fps (want {WAIT_FPS}; longest gap {gap} ms)")
        if int(back):
            w.append(f"a bar went backwards {back} time(s)")
        if int(at) >= int(full):
            w.append("a bar stood at full before the picture")
    for _, was, asked, came in KIND.findall(text):
        if asked != came:
            w.append(f"a change of a {was} drawing was asked for {asked} and came {came}")
    for *_, at, _note in EST.findall(text):
        if int(at) >= 1000:
            w.append("a bar was full before the picture")
    return w


def estimates(text: str) -> list[str]:
    """How near the estimate was, by kind; the practice's and those drawn from words left out."""
    by: dict[str, list[tuple[float, float]]] = {}
    for what, kind, said, took, _, _, note in EST.findall(text):
        if not note:
            by.setdefault(f"{what} {kind}", []).append((float(said), float(took)))
    return [f"{k}: {len(v)} drawn, said {v[-1][0]:.1f} s and took {v[-1][1]:.1f} s last, off by {sum(abs(a - b) for a, b in v) / len(v):.1f} s on average" for k, v in by.items()]


def practice_look(text: str, rounds: int = 3) -> tuple[bool, str]:
    """The last practice's waits, kinds, bars and sent pictures."""
    t = text[text.rfind(PRACTICE_START):] if PRACTICE_START in text else ""
    t = t.split("gtalk practice: ")[0]
    want = rounds * 2 * 5
    bad = look_wrong(t)
    waits, kinds = WAIT.findall(t), [k for k in KIND.findall(t) if k[0] == "a practice"]
    ests, mine = [e for e in EST.findall(t) if "practice" in e[6]], MINE.findall(t)
    for n, of, what in ((len(waits), want, "waits measured"), (len(kinds), want, "kinds"), (len(ests), want, "estimates"),
                        (sum(m[0] == "made ahead in" for m in mine), 2 * rounds, "sent pictures made ahead")):
        if n < of:
            bad.append(f"{n} of {of} {what}")
    if bad:
        return False, "; ".join(dict.fromkeys(bad))
    return True, (f"slowest wait {min(float(x[0]) for x in waits)} fps, bars never back and never full, {len(kinds)} of {len(kinds)} kinds right, "
                  f"sent pictures from {min(int(m[2]) for m in mine)} px in {max(int(m[1]) for m in mine)} ms at most")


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
    if s := scrolls(text)[-a.last:]:
        print(f"Messages scrolls with drawings in it: {len(s)}, {min(s)} to {max(s)} fps")
    for x in estimates(text):
        print(f"  estimate, {x}")
    for x in dict.fromkeys(bubbles(text) + scroll_wrong(text) + look_wrong(text)):
        bad += 1
        print(f"  look: {x}")
    if any(t["practice"] for t in ts):
        ok, why = practice_ok(ts, blocks(text))
        bad += not ok
        print(f"practice: {'passed' if ok else 'FAILED'}, {why}")
        ok, why = practice_look(text)
        bad += not ok
        print(f"practice's look: {'passed' if ok else 'FAILED'}, {why}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
