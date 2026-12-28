"""Voice notes on the Mac: what Puffs recorded, written up as Markdown in <vault>/Notes.

The Markdown file is the only copy of what was written: its front matter has the recording's id, its "- [ ]" lines are
the to-dos. So a rename or an edit in Obsidian counts, and a note whose words are already here is never transcribed
twice: puffs_sync only sends it to Puffs again.

    recorded on Puffs -> POST /vnote/new wakes the bridge's recordings loop -> puffs_sync.sync_once: download,
    transcribe (local whisper), write_up (title, summary, to-dos), Markdown, POST /api/vnote, then the inbox copy goes
"""
from __future__ import annotations

import datetime as dt
import json
import re
import threading
import time
import urllib.error
from pathlib import Path

import puffs_sync

WAKE = threading.Event()      # a note waits on Puffs: the bridge's recordings loop sleeps until then
ID_RE = re.compile(r"^(?:\d{8}T\d{6}Z|boot\d+-\d+)_note(?:_\d)?$")   # firmware vnotes_logic.c vn_id_ok
TODO_RE = re.compile(r"^\s*- \[([ xX])\] +(.+?)\s*$")
SHORT_WORDS = 12              # under this the note is its own title
SUMMARY_WORDS = 60            # under this the summary would only say it again
MAX_TODOS = 12                # firmware vnotes.h VN_TODOS
TITLE_MAX, SUMMARY_MAX, TODO_MAX, TRANSCRIPT_MAX = 72, 1500, 200, 6000   # the page Puffs keeps; the Mac has it all


# ------------------------------------------------------------------ fetching what waits on Puffs

_fetch = {"busy": False, "fails": 0, "next": 0.0}
on_puffs: int | None = None   # how many wait there, as of its last check-in (None: it hasn't said yet)
FAILED: dict = {}             # a note's id -> tries at writing it up that failed (puffs_panel.py warns)


def waiting(n: str) -> None:
    """Every GET /status says how many notes wait on Puffs. So one saved while this Mac slept, or that a restart or bad
    Wi-Fi kept there, is fetched at the next check-in; nothing waiting, nothing done. After a try that got nothing: a
    minute's rest, five from the fourth on (by the clock, which runs on while this Mac sleeps)."""
    global on_puffs
    if n.isdigit():
        on_puffs = int(n)
        if not on_puffs:
            FAILED.clear()   # nothing waits, so nothing is stuck (one that failed may have been deleted there)
    if n.isdigit() and int(n) and not _fetch["busy"] and time.time() >= _fetch["next"]:
        WAKE.set()


def fetch(collect) -> None:
    """One try, by the bridge's own thread. A note saved meanwhile sets WAKE again, so it's never missed."""
    WAKE.clear()
    _fetch["busy"], n = True, 0
    try:
        n = collect()
        if n:
            puffs_sync.log(f"recordings: collected {n} from the keychain")
    except Exception as e:   # never take the bridge down for it
        puffs_sync.log(f"recordings: not collected ({type(e).__name__}: {e})")
    _fetch["fails"] = 0 if n else _fetch["fails"] + 1
    _fetch["next"] = 0.0 if n else time.time() + (60 if _fetch["fails"] <= 3 else 300)
    _fetch["busy"] = False


def retry() -> None:
    """Try again, in the Mac app: now, not after the rest."""
    _fetch["next"] = 0.0
    WAKE.set()


def folder(cfg: dict) -> Path:
    return Path(cfg["vault"]) / cfg.get("folder", "") / "Notes"


# ------------------------------------------------------------------ writing one up

def first_words(text: str, n: int = 6) -> str:
    """A title for a note too short to need one, or when Claude couldn't be asked."""
    words = text.split()
    t = " ".join(words[:n]).strip(" .,;:!?-")
    return (t[:1].upper() + t[1:] + ("..." if len(words) > n else "")) if t else ""


def write_up(cfg: dict, text: str) -> tuple[str, str]:
    """(title, Markdown sections). Every note with words gets a title; a long one gets a summary too."""
    n = len(text.split())
    if not n:
        return "", ""
    title = md = ""
    if n >= SHORT_WORDS:
        title, md = puffs_sync.summarize({**cfg, "summary_min_words": 0}, text)
        if n < cfg.get("summary_min_words", SUMMARY_WORDS):
            md = re.sub(r"\A## Summary\n(?:- .*(?:\n|\Z))*\n*", "", md)
    return title or first_words(text), md


# ------------------------------------------------------------------ reading them back

def parse(path: Path) -> dict | None:
    """One of our notes, or None for any other file."""
    try:
        raw = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None
    m = re.match(r"---\n(.*?)\n---\n", raw, re.S)
    if not m or "type: puffs-note" not in m.group(1):
        return None
    meta = dict(line.split(": ", 1) for line in m.group(1).splitlines() if ": " in line)
    parts, name = {"": []}, ""
    for line in raw[m.end():].splitlines():
        if line.startswith("## "):
            name = line[3:].strip().lower()
            parts[name] = []
        else:
            parts[name].append(line)
    head = next((x[2:] for x in parts[""] if x.startswith("# ")), "")
    title = re.sub(r", \w{3} \w{3} \d{1,2}, \d{1,2}:\d\d [AP]M$", "", head).strip()
    text = "\n".join(parts.get("transcript") or [x for x in parts[""] if not x.startswith("# ")]).strip()
    try:
        when = dt.datetime.fromisoformat(meta.get("recorded", "")).astimezone()
    except ValueError:
        return None
    todos = [{"t": t.group(2), "done": t.group(1) != " "} for t in map(TODO_RE.match, raw[m.end():].splitlines()) if t]
    return {"id": meta.get("id", ""), "path": path, "title": title, "when": when, "secs": int(meta.get("duration_s") or 0),
            "summary": "\n".join(x[2:] if x.startswith("- ") else x for x in parts.get("summary", [])).strip(),
            "decisions": [x[2:] for x in parts.get("decisions", []) if x.startswith("- ")],
            "todos": todos, "text": "" if text == puffs_sync.NOTHING_SAID else text}


def find(cfg: dict, note_id: str) -> Path | None:
    if not ID_RE.match(note_id or ""):
        return None
    for p in sorted(folder(cfg).glob("*.md"), reverse=True):
        try:
            with open(p, encoding="utf-8", errors="replace") as f:
                if f"\nid: {note_id}\n" in f.read(600):
                    return p
        except OSError:
            pass
    return None


def newest(cfg: dict, most: int = 200) -> list[dict]:
    got = [n for n in map(parse, sorted(folder(cfg).glob("*.md"), reverse=True)[:most]) if n]
    return sorted(got, key=lambda n: n["when"], reverse=True)


# ------------------------------------------------------------------ to Puffs

def _cut(text: str, n: int) -> str:
    if len(text) <= n:
        return text
    return text[:n].rsplit(" ", 1)[0].rstrip(" .,;:") + "..."


def page(note: dict, plain=lambda t: t) -> dict:
    """The note as Puffs shows it. plain: only the letters its fonts have (puffs_bridge.device_text)."""
    p = lambda t, n: _cut((plain(t) or "").strip(), n)
    text = p(note["text"], TRANSCRIPT_MAX)
    if len(note["text"]) > TRANSCRIPT_MAX:
        text += "\n\nThe rest is on your Mac."
    return {"id": note["id"], "state": "done" if note["text"] else "empty",
            "title": p(note["title"], TITLE_MAX) if note["text"] else "No words heard",
            "summary": p(note["summary"], SUMMARY_MAX), "transcript": text,
            "todos": [{"t": p(t["t"], TODO_MAX), "done": t["done"]} for t in note["todos"][:MAX_TODOS]],
            "at": int(note["when"].timestamp()), "secs": note["secs"]}


def send(dev, body: dict) -> bool:
    """False: Puffs couldn't be reached, so the recording stays there and this is tried again. A Puffs without voice
    notes (404), or one that won't have it, counts as told: the Mac has the note either way."""
    try:
        dev.post_json("/api/vnote", body)
        return True
    except urllib.error.HTTPError as e:
        return e.code < 500
    except (urllib.error.URLError, OSError):
        return False


def tick(cfg: dict, note_id: str, i: int, done: bool) -> bool:
    """A to-do ticked on Puffs: the i-th "- [ ]" line of the note."""
    p = find(cfg, note_id)
    if not p or i < 0:
        return False
    lines, k = p.read_text(encoding="utf-8").split("\n"), -1
    for n, line in enumerate(lines):
        if TODO_RE.match(line):
            k += 1
            if k == i:
                lines[n] = re.sub(r"- \[[ xX]\]", "- [x]" if done else "- [ ]", line, count=1)
                tmp = p.with_suffix(".md.part")
                tmp.write_text("\n".join(lines), encoding="utf-8")
                tmp.replace(p)
                return True
    return False


def heard(cfg: dict, path: str, query: dict) -> tuple[int, bytes]:
    """POST /vnote/new and /vnote/todo, from Puffs, and /vnote/retry, from the Mac app."""
    one = lambda k: (query.get(k) or [""])[0]
    if path == "/vnote/retry":   # the Mac app
        retry()
        return 200, b"ok"
    if not ID_RE.match(one("id")):
        return 400, b"which note?"
    if path == "/vnote/new":
        WAKE.set()
        return 200, b"ok"
    if path == "/vnote/todo" and one("i").isdigit():
        ok = tick(cfg, one("id"), int(one("i")), one("done") == "1")
        puffs_sync.log(f"vnote-mac id={one('id')} todo={one('i')} done={one('done')} saved={'yes' if ok else 'no'}")
        return (200, b"ok") if ok else (404, b"no such to-do")
    return 404, b"?"


# ------------------------------------------------------------------ asked about in chat

def told(cfg: dict, query: str = "") -> str:
    """For the voice_notes tool: the newest, or the ones with these words; the best one whole."""
    notes = [n for n in newest(cfg) if n["text"]]
    if not notes:
        return "They have no voice notes yet."
    words = [w for w in re.findall(r"[a-z0-9']{3,}", (query or "").lower())
             if w not in ("the", "voice", "note", "notes", "memo", "last", "latest", "newest", "recent", "about", "meeting", "what", "did", "say", "was")]
    if words:
        score = lambda n: sum((3 if w in n["title"].lower() else 0) + (1 if w in (n["summary"] + " " + n["text"]).lower() else 0) for w in words)
        hits = sorted((n for n in notes if score(n)), key=score, reverse=True)   # (stable: the newer first)
        if not hits:
            return f"No voice note mentions that. The newest: " + "; ".join(_line(n) for n in notes[:5])
        notes = hits
    best = notes[0]
    out = [_line(best)]
    if best["summary"]:
        out.append("Summary: " + best["summary"])
    if best["decisions"]:
        out.append("Decided: " + "; ".join(best["decisions"]))
    if best["todos"]:
        out.append("To do: " + "; ".join(("(done) " if t["done"] else "") + t["t"] for t in best["todos"]))
    out.append("What was said: " + _cut(best["text"], 6000))
    if notes[1:]:
        out.append("Others: " + "; ".join(_line(n) + (f", {left} to-dos left" if (left := sum(not t["done"] for t in n["todos"])) else "") for n in notes[1:6]))
    return "\n".join(out)


def _line(n: dict) -> str:
    return f"\"{n['title']}\", {n['when']:%A} {n['when'].day} {n['when']:%B}, {puffs_sync.fmt_time(n['when'])}, {puffs_sync.fmt_dur(n['secs'])}"
