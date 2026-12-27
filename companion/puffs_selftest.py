"""Silent checks of what a spoken request does, run inside the bridge
The bridge holds the key, so the model is the real one, with
the real lookup prompt and the real tool definitions; every tool is a stand-in that only records what it was asked.
Nothing is drawn, saved, sent or played. Fixed cases only, no free text; a cap per run and per day, counted in the
month's live voice meter; never while a call is on. Asked for by tools/puffs_selftest.py with a signed request from
this Mac (POST /api/selftest).

It checks the lookup step: what a call's words are handed to once the voice model passes them on
The voice model's own hand-over isn't in it."""
from __future__ import annotations

import json
import time
from pathlib import Path

import puffs_live
import puffs_live_memory

# the bridge may not write in Application Support
DAY_FILE = Path("~/Documents/Puffs/App/selftest-day.json").expanduser()
RUN_USD = 0.50                     # most one run may spend
DAY_USD = 0.50                     # and one day
MOST_TIMES = 10

# id: (the talk the lookup sees, what must happen). "draw": the draw tool with these words in its subject and
# animated as given; "none": no tool at all; a tool name: that tool was called.
CASES = {
    "draw_still": ("Person: Draw a heron sitting on a fence\nPuffs: On it.", ("draw", ["heron"], False)),
    "draw_animated": ("Person: Draw me an animated version of a Corgi doing the twist\nPuffs: Got it, drawing that now.",
                      ("draw", ["corgi"], True)),
    "draw_again": ("Person: Draw a heron\nPuffs: It's on your screen.\nPerson: Draw it again, but flying\nPuffs: Sure.",
                   ("draw", ["heron"], None)),
    "no_redraw": ("[Before this call, already dealt with: context only, never a request]\nPerson: Draw a heron\n"
                  "Puffs: It's on your screen.\n[This call]\nPerson: Thanks, that's lovely\nPuffs: You're welcome!",
                  ("none",)),
    "remember": ("Person: Remember that my favourite colour is green\nPuffs: Okay.", ("remember",)),
    "list_add": ("Person: Add milk to my shopping list\nPuffs: Sure.", ("list_add",)),
    "music_now": ("Person: What's playing in the living room?\nPuffs: Let me check.", ("music",)),
    "voice_note": ("Person: Can you take a voice note?\nPuffs: Sure.", ("voice_note",)),
    "voice_notes": ("Person: What did I say in my last voice note?\nPuffs: Let me look.", ("voice_notes",)),
}


class _Stand:
    """The bridge's tools as the model sees them, doing nothing: definitions are the real ones, run only records."""

    def __init__(self, real):
        self._real, self.calls = real, []

    def definitions(self):
        return self._real.definitions()

    def run(self, name, args):
        self.calls.append([name, args if isinstance(args, dict) else {}])
        return ("Done. (This is a test: nothing was really changed.)", False)

    def lists_for_brain(self):
        return ""

    def memories(self):
        return []


def _spent_today(path: Path = DAY_FILE) -> float:
    try:
        d = json.loads(path.read_text())
        return float(d.get("usd", 0)) if d.get("day") == time.strftime("%Y-%m-%d") else 0.0
    except (OSError, ValueError, TypeError, AttributeError):
        return 0.0


def _add_today(usd: float, path: Path = DAY_FILE) -> bool:
    """False if the day's spend can't be kept: the run stops then (the daily cap needs it)."""
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps({"day": time.strftime("%Y-%m-%d"), "usd": round(_spent_today(path) + usd, 4)}))
        return True
    except OSError:
        return False


def judge(want: tuple, calls: list) -> tuple[bool, str]:
    names = [c[0] for c in calls]
    if want[0] == "none":
        return (not names, "no tool" if not names else "called " + ",".join(names))
    if want[0] == "draw":
        draws = [c[1] for c in calls if c[0] == "draw"]
        if not draws:
            return False, "no draw" + (f" (called {','.join(names)})" if names else "")
        a = draws[0]
        subj = str(a.get("subject") or "").lower()
        if not all(w in subj for w in want[1]):
            return False, "draw, subject without " + ",".join(want[1])
        if want[2] is not None and (a.get("animated") is True) != want[2]:
            return False, "draw, animated " + str(a.get("animated") is True)
        return True, "draw" + (" animated" if a.get("animated") is True else "")
    return (want[0] in names, ("called " + ",".join(names)) if names else "no tool")


def run(cfg: dict, tools, ledger, cases: list[str], times: int, busy=lambda: False, key=None,
        day_file: Path = DAY_FILE, lookup_for=None) -> dict:
    """{"results": [{case, ok, got, said}], "usd", "stopped"}. busy(): a real call is on (checked before each one)."""
    lookup_for = lookup_for or puffs_live.lookup_for
    cases = [c for c in cases if c in CASES] or list(CASES)
    times = max(1, min(int(times or 1), MOST_TIMES))
    key = key if key is not None else puffs_live.key()
    out = {"results": [], "usd": 0.0, "stopped": ""}
    if not key:
        out["stopped"] = "no live voice key on the Mac"
        return out
    for _ in range(times):
        for c in cases:
            if busy():
                out["stopped"] = "a call started"
                return out
            if out["usd"] + puffs_live.LOOKUP_USD > RUN_USD or _spent_today(day_file) + puffs_live.LOOKUP_USD > DAY_USD:
                out["stopped"] = "the test budget for today is used up"
                return out
            if ledger.monthly_usd > 0 and ledger.spent() + puffs_live.LOOKUP_USD > ledger.monthly_usd:
                out["stopped"] = "the month's live voice limit is nearly used"
                return out
            stand, shown = _Stand(tools), []
            ct = puffs_live_memory.CallTools(stand, puffs_live_memory.About({}, ""), cfg, lambda **k: shown.append(sorted(k)))
            talk, want = CASES[c]
            puffs_live._Turn.saved.clear()
            try:
                said, usd = lookup_for(cfg, key, lambda: "", ct)(talk)
            except Exception as e:   # noqa: BLE001 - one failed case is a result, not the end of the run
                said, usd = f"failed ({type(e).__name__})", 0.0
            ledger.spend(usd)
            kept = _add_today(usd, day_file)
            out["usd"] = round(out["usd"] + usd, 4)
            ok, got = judge(want, stand.calls)
            out["results"].append({"case": c, "ok": ok, "got": got, "by_rule": said == puffs_live.DRAW_BY_RULE_SAID,
                                   "said": (said or "")[:160]})
            if not kept:
                out["stopped"] = f"can't keep today's test spend in {day_file}"
                return out
    return out


def summary(res: dict) -> dict:
    per: dict = {}
    for r in res.get("results", []):
        p = per.setdefault(r["case"], [0, 0])
        p[0] += r["ok"]
        p[1] += 1
    return {c: f"{a}/{n}" for c, (a, n) in per.items()}
