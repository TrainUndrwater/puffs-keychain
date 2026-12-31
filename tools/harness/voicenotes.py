"""Voice notes, followed from the recording on Puffs to the written note on the Mac. Both write a line with the same id:

Puffs   vnote id=20261226T191500Z_note from=app end=stop rec_s=12.3 pause_s=0.0 lost_ms=0 peak_db=-14 saved=yes
        (id=none: it never started. end=restart: written after Puffs came back)
Mac     vnote-mac id=... rec_s=12 words=88 todos=2 title=yes summary=yes saved=yes sent=yes took_s=9
        vnote-mac id=... saved=no sent=no why=ValueError took_s=3          it failed, and is tried again
        vnote-mac id=... todo=1 done=1 saved=yes          a to-do ticked on Puffs

Only ids, times, counts and yes or no are read: never what a note says.
"""
import datetime as dt
import re
from pathlib import Path

MAC_LOG = Path("~/Library/Logs/puffs-bridge.log").expanduser()
MAC_LINE = re.compile(r"\bvnote-mac (id=.*)")
MAC_WAIT_S = 15 * 60
REPEATS_FROM = dt.datetime(2026, 12, 26, 15, 0)      # the first note was written four times; fixed at 2:58 PM that day
SUMMARY_WORDS = 60                 # shorter notes get none, on purpose
QUIET_DB, HEARD_DB = -60, -40      # below the first the mic heard nothing; above the second somebody was near it


def fields(text):
    return dict(re.findall(r"(\w+)=(\S+)", text))


def num(d, k):
    try:
        return float(d[k])
    except (KeyError, ValueError):
        return None


def mac_notes(path=MAC_LOG):
    """-> ({id: the Mac's lines for it}, when the Mac last wrote to its log), or None when that log can't be read.
    Its lines have a time and no date, so only the ids tie them to Puffs' lines."""
    out = {}
    try:
        with open(path, errors="replace") as f:
            for ln in f:
                m = MAC_LINE.search(ln)
                if m:
                    d = fields(m[1])
                    out.setdefault(d.get("id"), []).append(d)
        return out, dt.datetime.fromtimestamp(Path(path).stat().st_mtime)
    except OSError:
        return None


def refused_drawings(path=MAC_LOG):
    """How many drawings the Mac refused as a repeat of the last one: right after "again", wrong for a change (29 Dec)."""
    try:
        with open(path, errors="replace") as f:
            return sum("Drawing not made: a repeat of the last one" in ln for ln in f)
    except OSError:
        return 0


def on_puffs(d):
    """-> what went wrong while recording, or ""."""
    if d.get("id") == "none":
        return "A voice note never started recording"
    if d.get("end") == "restart":                        # written at the next start; its loudness and lost sound are placeholders
        return "Puffs restarted in the middle of a voice note" + (", and nothing of it was kept" if d.get("saved") == "no" else "")
    if d.get("saved") == "no":
        return "A voice note wasn't saved on Puffs"
    if d.get("end") == "card":
        return "The memory card ended a voice note early"
    if d.get("end") == "off":
        return "Puffs turned off in the middle of a voice note"
    if (num(d, "lost_ms") or 0) > 0:
        return f"A voice note lost {num(d, 'lost_ms') / 1000:.1f} s of sound"
    if (num(d, "rec_s") or 0) > 5 and (num(d, "peak_db") or 0) < QUIET_DB:
        return "The microphone heard nothing during a voice note"
    return ""


def on_mac(d, lines):
    """-> what went wrong on the Mac's side of a note that Puffs saved, or "". lines: the Mac's, to-do ticks left out."""
    done = [x for x in lines if x.get("saved") == "yes"]                 # a failed try has no counts, and is tried again
    if not done:
        return "The Mac didn't save a voice note"
    last = done[-1]
    a, b = num(d, "rec_s"), num(last, "rec_s")
    if a is not None and b is not None and abs(a - b) > 1:
        return f"A voice note of {a:.0f} s was {b:.0f} s long on the Mac"
    if num(last, "words") == 0 and (num(d, "peak_db") or -99) > HEARD_DB:
        return "A voice note with a voice in it came back with no words"
    if (num(last, "words") or 0) > 0 and last.get("title") == "no":
        return "A voice note got no title"
    if (num(last, "words") or 0) >= SUMMARY_WORDS and last.get("summary") == "no":
        return "A long voice note got no summary"
    if not any(x.get("sent") == "yes" for x in lines):
        return "A written voice note never got back to Puffs"
    return ""


def repeats(lines):
    """How often the Mac took a note up again after it was finished and back on Puffs."""
    first = next((i for i, x in enumerate(lines) if x.get("sent") == "yes"), len(lines))
    return len(lines[first + 1:])


def check(evs, mac, r, repeats_from=REPEATS_FROM):
    """One hit a note: the first thing that failed."""
    lines, awake = mac or ({}, None)
    for e in evs:
        if e.text.startswith("vnote todo: "):
            r.saw(e)
            r.hit(e, "A to-do you ticked didn't reach the Mac")
        if not e.text.startswith("vnote id="):
            continue
        r.saw(e)
        d = fields(e.text)
        why = on_puffs(d)
        got = [x for x in lines.get(d.get("id"), []) if "todo" not in x]
        due = awake and (awake - e.at).total_seconds() > MAC_WAIT_S      # the Mac was up after that: it had its chance
        if not why and due:
            why = on_mac(d, got) if got else "The Mac hasn't collected a voice note yet"
        if not why and repeats(got) and e.at >= repeats_from:
            why = f"The Mac did a finished voice note again, {repeats(got)} more times"
        if why:
            r.hit(e, why)
        if any("todo" in x and x.get("saved") == "no" for x in lines.get(d.get("id"), [])):
            r.hit(e, "The Mac couldn't save a to-do you ticked")
    return r
