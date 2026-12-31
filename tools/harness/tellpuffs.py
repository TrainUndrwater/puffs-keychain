"""Tell Puffs (Add context on a camera alert), followed from the press to the kept note. Every step needs its own trace:

started   Puffs' log: "camera player: Add context ...", or the Mac's record of a call says it was about an alert
heard     "live words: your turns heard N"; the voice strip says whether you spoke at all
shown     the same line: "shown N"
answered  the same line: "Puffs' turns N", or the Mac's count of replies
kept      a camera note with a time during or just after the call. Asking a question keeps none, so this is only counted

Only times and counts are read from the Mac's files: never what was said, who it was about, or the alert's words.
"""
import datetime as dt
import json
import re
from pathlib import Path

START = re.compile(r"camera player: Add context or a talk press, to Messages")
CALL = re.compile(r"live call: from \w+, .*?\bup (-?\d+) .*?lasted (\d+) s")
WORDS = re.compile(r"live words: your turns heard (\d+), shown (\d+).*?; Puffs' turns (\d+)")
TELL = re.compile(r"tell puffs: from \w+, spoke (\d+), heard \d+, shown \d+, answered \d+, stop (sent|hung up).*?, unsent at stop (-?\d+) ms")
CUT_MS = 300       # less than this left behind is the click of the button, not words
VOICED = 6         # bars of the voice strip with a voice in them: about half a second of talking
CALL_WITHIN_S = 90


def calls(evs):
    """-> every call Puffs logged: {e, up, lasted, voiced, heard, shown, turns}; None where that build didn't say."""
    out, got, boot = [], {}, None
    for e in evs:
        if e.boot != boot or e.text.startswith("vchat: record"):
            boot, got = e.boot, {}
        m = re.match(r"vstrip levels: \d+ pills, (\d+) voiced", e.text)
        if m:
            got["voiced"] = int(m[1])
        m = WORDS.match(e.text)
        if m:
            got.update(heard=int(m[1]), shown=int(m[2]), turns=int(m[3]))
        m = TELL.match(e.text)                           # one line for every call, from build 23aad23e on
        if m:
            said = {"spoke": int(m[1]), "stop": m[2], "unsent": int(m[3])}
            late = "heard" not in got and out and out[-1]["e"].boot == e.boot and (e.at - out[-1]["e"].at).total_seconds() <= 10
            (out[-1] if late else got).update(said)
        if out and e.text.startswith("live stop: ") and re.search(r"\((?:no answer 10 s|answer over 30 s)", e.text) and out[-1]["e"].boot == e.boot and (e.at - out[-1]["e"].at).total_seconds() <= 10:
            out[-1]["late"] = True
        m = CALL.match(e.text)
        if m:
            out.append({"voiced": None, "heard": None, "shown": None, "turns": None, "spoke": None, "stop": None, "unsent": None, "late": False, **got, "e": e, "up": int(m[1]), "lasted": int(m[2])})
            got = {}
    return out


def unheard(c):
    return c["heard"] == 0 and (c["spoke"] > 0 if c["spoke"] is not None else (c["voiced"] or 0) >= VOICED)


def cut_off(c):
    """Stop hung up with words still on Puffs: what was sent may have been heard, the rest is gone."""
    return c["stop"] == "hung up" and c["unsent"] > CUT_MS


def outcome(line):
    """-> what became of the note, by the Mac's own word: "kept", "question", "none", or None where it didn't say."""
    line = line if isinstance(line, str) else ""
    return next((o for o, words in (("kept", ("noted in the call", "kept after the call")), ("question", ("a question",)), ("none", ("no words heard",))) if any(w in line for w in words)), None)


def mac_files(logs, notes=Path("~/.config/puffs/camera-notes.json").expanduser()):
    """-> (the Mac's calls about an alert: [(ended, replies, the note)], when each camera note was kept). Local times."""
    about, kept = [], []
    f = Path(logs) / "live-calls.jsonl"
    for ln in f.read_text(errors="replace").splitlines() if f.exists() else []:
        try:
            d = json.loads(ln)
            if d.get("about"):
                about.append((dt.datetime.fromisoformat(d["at"]).replace(tzinfo=None), d.get("replies") or 0, outcome(d.get("tell_puffs"))))
        except (ValueError, KeyError, TypeError):
            continue
    try:
        d = json.loads(Path(notes).read_text())
        for n in d if isinstance(d, list) else d.get("notes") or d.get("items") or []:
            kept.append(dt.datetime.fromtimestamp(float(n["ts"])))
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass
    return about, sorted(kept)


def check(evs, about, kept, r):
    """One hit for the first step that failed: what comes after it had no chance."""
    if not evs:
        return r
    all_calls, used, notes = calls(evs), set(), {}
    starts = [e for e in evs if START.match(e.text)]
    pairs = []
    for i, s in enumerate(starts):
        upto = starts[i + 1].at if i + 1 < len(starts) else dt.datetime.max
        c = next((c for c in all_calls if c["e"].boot == s.boot and s.at <= c["e"].at < upto
                  and (c["e"].at - s.at).total_seconds() - c["lasted"] < CALL_WITHIN_S), None)
        m = next((a for a in about if s.at <= a[0] < upto and (a[0] - s.at).total_seconds() < 600), None)
        pairs.append((s, c, m))
        used |= {id(c)}
    for a in about:                                      # Ask or Reply under an alert leaves no line of its own on Puffs
        c = next((c for c in all_calls if abs((c["e"].at - a[0]).total_seconds()) <= 15), None)
        if c and id(c) not in used:
            pairs.append((c["e"], c, a))
            used.add(id(c))
        elif not c and evs[0].at <= a[0] <= evs[-1].at and not any(p[2] is a or (p[1] and abs((p[1]["e"].at - a[0]).total_seconds()) <= 15) for p in pairs):
            pairs.append((max((e for e in evs if e.at <= a[0]), key=lambda e: e.at), None, a))      # Puffs restarted before its lines were kept (25 Dec 10:07 AM)
    for s, c, m in sorted(pairs, key=lambda p: p[0].at):
        if not c and not m and (evs[-1].at - s.at).total_seconds() < CALL_WITHIN_S + 60:
            continue                                     # still going on
        r.saw(s)
        end = c["e"].at if c else m[0] if m else s.at
        n = notes.setdefault(s.build, [0, 0])
        note = m[2] if m and len(m) > 2 else None
        n[0] += note != "question"
        n[1] += note == "kept" or note is None and any(s.at - dt.timedelta(seconds=c["lasted"] + 5 if c else 5) <= k <= end + dt.timedelta(seconds=90) for k in kept)
        if not c and not m:
            r.hit(s, "You went to tell Puffs about an alert, and it never started listening")
        elif c and c["up"] <= 0:
            r.hit(s, "You told Puffs about an alert, but the call never connected")
        elif c and unheard(c):
            r.hit(s, f"You told Puffs about an alert and it heard nothing: the call ended {max(0, round(c['lasted'] - c['up'] / 1000))} s after it connected")
        elif c and cut_off(c):
            r.hit(s, f"You told Puffs about an alert, and Stop cut off the last {c['unsent'] / 1000:.1f} s of it")
        elif c and c["heard"] and not c["shown"]:
            r.hit(s, "Puffs heard you about an alert, but your words never showed")
        elif (c and c["heard"] and not c["turns"]) or (m and not m[1] and (not c or c["heard"] is None)):
            r.hit(s, "You told Puffs about an alert and it never answered")
        elif c and c["late"]:
            r.hit(s, "You told Puffs about an alert, and after Stop the call closed before the answer was over")
    r.numbers = {b: f"a note was kept {k} of {n} times (a question keeps none)" for b, (n, k) in notes.items() if n}
    if about:                                            # the Mac's record goes back further than Puffs' log
        line = f"since {min(a[0] for a in about):%-d %b}, {sum(not n for _, n, *_ in about)} of {len(about)} calls about an alert ended with no answer"
        r.numbers[evs[-1].build] = "; ".join(x for x in (r.numbers.get(evs[-1].build), line) if x)
    return r


def any_unheard(evs, r):
    """The same trouble in any other call: you spoke, and nothing was heard."""
    for c in calls(evs):
        if c["heard"] is not None:
            r.saw(c["e"])
            if unheard(c):
                r.hit(c["e"], f"You spoke and Puffs heard nothing in a call of {c['lasted']} s")
    return r
