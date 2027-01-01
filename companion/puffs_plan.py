"""What kind of plan a calendar entry is: children, two grown-ups, friends, work or unclear, by plan_kinds.inc alone, which Puffs has
built in too (firmware/main/notice_logic.c nt_plan; tests/host/test_plan_kinds.py: the same answer). Worked out here, never asked of
anyone: only WHO's fixed words go to OpenAI."""
import re
from pathlib import Path

_TABLE = (Path(__file__).with_name("plan_kinds.inc")).read_text()
NEW_WORDS = re.search(r"^#define PLAN_NEW_WORDS (\d)$", _TABLE, re.M)[1] == "1"     # 0: only children are said, nothing of the others
WHO = {k.lower(): w for k, w in re.findall(r'^PLAN_WHO\((\w+), "([^"]+)"\)$', _TABLE, re.M)}
ROWS = [(k.lower(), w) for k, w in re.findall(r'^PLAN\((\w+), "([^"]+)"\)$', _TABLE, re.M)]
KIDS_ONLY = re.findall(r'^PLAN_KIDS_ONLY\("([^"]+)"\)$', _TABLE, re.M)
TITLE = 63                                   # letters (bytes) of a title that Puffs keeps


def _is(w: str, row: str) -> bool:
    return w.startswith(row[:-1]) if row.endswith("*") else w in (row, row + "s")


def _first(text: bytes, rows: list[str]) -> int:
    """The first of the rows that is in it; -1: none."""
    ws = [w.decode()[:23] for w in re.findall(rb"[a-z0-9]+", re.sub(rb"'|\xe2\x80\x99", b"", text).lower())]
    for i, row in enumerate(rows):
        a, _, b = row.partition(" ")
        if any(_is(x, a) and _is(y, b) for x, y in zip(ws, ws[1:])) if b else any(_is(w, a) for w in ws):
            return i
    return -1


def kind(title: str) -> str:
    """kids, couple, friends, work, unclear; never: nothing to go out after."""
    i = _first(" ".join(str(title).split()).encode()[:TITLE], [w for _, w in ROWS])
    k = ROWS[i][0] if i >= 0 else "unclear"
    return k if NEW_WORDS or k in ("never", "kids") else "kids" if k == "unclear" else "couple"


def who(kind: str) -> str:
    """The fixed words for OpenAI; "": nothing is said of who comes."""
    return WHO[kind] if NEW_WORDS or kind == "kids" else ""


def in_request(kind: str) -> str:
    """The same as it stands in a search's request."""
    return f", for {who(kind)}" if who(kind) else ""


def fits(reason: str, kind: str) -> bool:
    """A reason to go somewhere, for this kind of plan ("kids menu" only with children)."""
    return kind == "kids" or _first(str(reason).encode(), KIDS_ONLY) < 0
