"""The camera notes the household keeps on Puffs ("Robin: takes the recycling out on Mondays"), copied here whenever
the Mac is on (owner, 22 Dec 8:54 AM). Puffs' list is the one: it's what they see, change and delete. The Mac only
uses it, for the clips' descriptions (puffs_cameras.describe) and for its own live calls.

~/.config/puffs/household.json, 0600: {"lines": [...]}
"""
from __future__ import annotations

import json
import os
import re
from pathlib import Path

FILE = Path.home() / ".config" / "puffs" / "household.json"
LINES, LINE_MAX = 30, 120             # house_notes_logic.h's (24 lasting, and the one-offs)
ONCE = "~ "                           # in front of a one-off, in the file and to and from Puffs: only Puffs needs it


def _tidy(line) -> str:
    line = " ".join(str(line).split())
    once = ONCE if line.startswith(ONCE) else ""
    return once + line[len(once):].encode()[:LINE_MAX].decode(errors="ignore").strip()


def lines(path: Path | None = None) -> list[str]:
    return [x.removeprefix(ONCE) for x in _kept(path)]


def _kept(path: Path | None = None) -> list[str]:
    try:
        return [str(x) for x in json.loads((path or FILE).read_text())["lines"]][:LINES]
    except (OSError, ValueError, KeyError, TypeError):
        return []


def _write(path: Path, obj: dict) -> None:
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    tmp = path.with_suffix(".tmp")
    with os.fdopen(os.open(tmp, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600), "w") as f:
        f.write(json.dumps(obj, indent=1, ensure_ascii=False))
    tmp.replace(path)


def _names(label: str, line: str) -> bool:
    return bool(re.search(rf"(?<!\w){re.escape(label)}(?!\w)", line, re.I))


def take(body: bytes, notes=None) -> tuple[int, bytes]:
    """Puffs' list, whole. The first time ever, or when Puffs has a new list (another SD card), what the Mac knew comes
    back to be added to it. notes: the Mac's own camera notes (puffs_cameras.Notes, from before this list): one whose
    line was deleted on Puffs goes too, unless it's a person's (it decides who still alerts: puffs_cameras.shown_people)."""
    try:
        got = json.loads(body)
        new = [t for t in map(_tidy, got["lines"]) if t][:LINES]
        assert isinstance(got["lines"], list)
    except (ValueError, KeyError, TypeError, AssertionError):
        return 400, b"{}"
    known, back = FILE.exists(), []
    if not known:                         # told to the Mac before there was a list on Puffs
        back = [_tidy(f"{n['label']}: {n['note']}") for n in reversed(notes.items)] if notes else []
    elif got.get("new") is True:
        back = _kept()
    elif notes:
        for line in set(lines()) - {x.removeprefix(ONCE) for x in new}:
            for n in [n for n in notes.items if not n.get("person") and _names(n["label"], line)
                      and not any(_names(n["label"], x) for x in new)]:
                notes.remove(n)
    have = {x.removeprefix(ONCE).lower() for x in new}
    back = [x for x in back if x.removeprefix(ONCE).lower() not in have][:max(0, LINES - len(new))]
    _write(FILE, {"lines": new + back})
    return 200, json.dumps({"lines": back} if back else {}, ensure_ascii=False).encode()


def for_call(cfg: dict) -> str:
    """For a live call through the Mac, when they allowed camera words in calls."""
    have = lines() if cfg.get("voice_personal") is True and cfg.get("voice_cameras") is True else []
    return ("What this household has told you about what their cameras see (use it when it helps, don't recite it): "
            + "; ".join(have) + ".") if have else ""
