#!/usr/bin/env python3
"""
Puffs companion for your Mac.

Collects recordings from the Puffs keychain over your home Wi-Fi,
transcribes them locally with whisper.cpp, and writes Markdown into a
folder (for example inside your Obsidian vault). Nothing leaves your
network: no cloud transcription, no accounts.

    python3 puffs_sync.py --once          # one pass, then exit
    python3 puffs_sync.py                 # keep watching (every 60 s)

Settings come from ~/.config/puffs/config.json (see config.example.json),
and any command-line flag overrides the file.

Only the Python standard library is used.
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path
from zoneinfo import ZoneInfo

CONFIG_PATH = Path.home() / ".config" / "puffs" / "config.json"
DEFAULTS = {
    "device": "http://puffs.local",
    "token": "",
    # A dedicated Obsidian vault just for Puffs: open this folder in Obsidian
    # ("Open folder as vault"). Set "folder" to put everything in a subfolder
    # of an existing vault instead.
    "vault": str(Path.home() / "Documents" / "Puffs"),
    "folder": "",          # "" = straight into the vault root
    "audio_dir": str(Path.home() / "Puffs" / "audio"),
    "whisper_bin": "whisper-cli",
    "model": str(Path.home() / "Puffs" / "models" / "ggml-base.en.bin"),
    "language": "en",
    "interval": 60,
    "delete_after_sync": True,
    "summarize_cmd": "",           # optional local command instead of Claude
    # Meeting summaries for note-taking recordings: "claude" (default) or "off".
    "summarize": "claude",
    "summary_model": "claude-opus-5-5",
    "summary_min_words": 60,       # shorter notes are just kept as they are
}
# whisper.cpp prints these for silence or noise; treat as "nothing said"
NOTHING_SAID = "_(nothing intelligible was said)_"
NOISE_RE = re.compile(r"^\s*(\[[A-Z _]+\]|\([^)]*\)|\*[^*]*\*)\s*$", re.I)
NAME_RE = re.compile(r"^(?:(\d{8}T\d{6}Z)|boot\d+-\d+)_(note(?:_\d)?|amb)\.wav$")   # _note_2: a second one in the same second


LOG_FILE = Path.home() / "Library" / "Logs" / "puffs-bridge.log"   # a copy of what the Terminal shows
if "unittest" in sys.modules:   # the tests never write into the real log (11 Dec)
    LOG_FILE = Path(tempfile.gettempdir()) / "puffs-bridge-tests.log"


def log(msg: str) -> None:
    line = f"[{dt.datetime.now():%Y-%m-%d %H:%M:%S}] {msg}"   # dated (26 Dec: an undated line matched the wrong night)
    print(line, flush=True)
    try:
        with open(LOG_FILE, "a", encoding="utf-8") as f:
            f.write(line + "\n")
    except OSError:
        pass


# --------------------------------------------------------------------- device


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *a, **k):
        return None


_NO_REDIRECT = urllib.request.build_opener(_NoRedirect)

class Device:
    def __init__(self, base: str, token: str, timeout: float = 15):
        self.base = base.rstrip("/")
        self.token = token
        self.timeout = timeout

    def _req(self, method: str, path: str, query: dict | None = None):
        url = self.base + path
        if query:
            url += "?" + urllib.parse.urlencode(query)
        import puffs_away   # a single-use signature; the token itself stays on the Mac
        req = urllib.request.Request(url, method=method, headers=puffs_away.signed_headers(self.token, method, url))
        return _NO_REDIRECT.open(req, timeout=self.timeout)   # never follow the keychain to another host

    def json(self, method: str, path: str, query: dict | None = None):
        with self._req(method, path, query) as r:
            return json.loads(r.read() or b"{}")

    def post_json(self, path: str, body: dict) -> None:
        """A signed body, as the keychain asks of anything personal (sync.c sync_authorized_signed_only)."""
        import puffs_away
        url, data = self.base + path, json.dumps(body, separators=(",", ":")).encode()
        req = urllib.request.Request(url, data=data, method="POST", headers=puffs_away.signed_headers(
            self.token, "POST", url, data, {"Content-Type": "application/json"}))
        with _NO_REDIRECT.open(req, timeout=self.timeout) as r:
            r.read()

    def status(self):
        return self.json("GET", "/api/status")

    def files(self):
        return self.json("GET", "/api/files").get("files", [])

    def download(self, name: str, dest: Path, size: int | None = None) -> int:
        tmp = dest.with_suffix(dest.suffix + ".download")
        cap = (size or 512 * 1024 * 1024) + 64 * 1024   # never more than the listed size
        got = 0
        with self._req("GET", "/api/files/" + urllib.parse.quote(name)) as r, open(tmp, "wb") as f:
            while chunk := r.read(64 * 1024):
                got += len(chunk)
                if got > cap:
                    tmp.unlink(missing_ok=True)
                    raise OSError(f"{name}: device sent more than its listed size")
                f.write(chunk)
        tmp.replace(dest)
        return dest.stat().st_size

    def chat_history(self) -> bytes | None:
        """The keychain's Messages history (puffs/chat.txt), or None if it has none."""
        try:
            with self._req("GET", "/api/chat") as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return None   # no history yet, or older firmware
            raise

    def delete(self, name: str):
        return self.json("DELETE", "/api/files/" + urllib.parse.quote(name))

    def set_time(self):
        return self.json("POST", "/api/time", {"epoch": int(time.time())})

    def sync_state(self, state: str):
        try:
            self.json("POST", "/api/sync", {"state": state})
        except (urllib.error.URLError, OSError):
            pass


# ---------------------------------------------------------------------- audio

def repair_wav(path: Path) -> float:
    """Fix the header of a recording cut short by power loss. Returns seconds."""
    with open(path, "r+b") as f:
        head = f.read(44)
        if len(head) < 44 or head[:4] != b"RIFF" or head[8:12] != b"WAVE":
            raise ValueError(f"{path.name} is not a WAV file")
        rate, = struct.unpack_from("<I", head, 24)
        block, = struct.unpack_from("<H", head, 32)
        size = path.stat().st_size
        data = size - 44
        if struct.unpack_from("<I", head, 40)[0] != data:
            f.seek(4)
            f.write(struct.pack("<I", 36 + data))
            f.seek(40)
            f.write(struct.pack("<I", data))
        return data / (rate * block) if rate and block else 0.0


def wav_header(data_bytes: int, rate: int = 16000) -> bytes:
    """44-byte header for 16-bit mono PCM."""
    return struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + data_bytes, b"WAVE", b"fmt ", 16, 1, 1,
                       rate, rate * 2, 2, 16, b"data", data_bytes)


# Words whisper should expect (owner, 11 Dec 6:41: it mishears a kid). The pals'
# names and the things kids ask; family names go only in the local, uncommitted
# ~/.config/puffs/word_hints.txt (one per line or comma-separated).
WORD_HINTS = ("Puffs, Ollie, Juniper, Finn, Pip, snow, rain, sunny, "
              "rainbow, weather, dinosaur, unicorn, Minecraft, Lego, puppy, kitty, favorite")
HINTS_FILE = Path("~/.config/puffs/word_hints.txt").expanduser()


def word_hints() -> str:
    extra = ""
    try:
        extra = ", ".join(w.strip() for w in re.split(r"[,\n]", HINTS_FILE.read_text()) if w.strip())
    except OSError:
        pass
    return WORD_HINTS + (", " + extra if extra else "")


# The asked question gets the bigger model (owner, 11 Dec 6:50: it mishears a kid);
# the live caption keeps the small, fast one. ~1.4 s for a 10 s ask on this Mac,
# and the small one takes over if it's missing, fails or runs past FINAL_TIMEOUT_S.
FINAL_MODEL = Path("~/Puffs/models/ggml-large-v3-turbo-q5_0.bin").expanduser()
FINAL_TIMEOUT_S = 4.0


def final_model(cfg: dict) -> str | None:
    m = Path(cfg.get("final_model") or FINAL_MODEL).expanduser()
    return str(m) if m.is_file() else None


def transcribe_final(cfg: dict, wav: Path) -> str:
    """The question itself: the bigger model, or the usual one if that can't answer in time."""
    m = final_model(cfg)
    if m:
        try:
            return transcribe(cfg, wav, model=m, timeout=FINAL_TIMEOUT_S)
        except (subprocess.SubprocessError, OSError):
            pass
    return transcribe(cfg, wav)


# What Puffs just said, so the next ask is heard in context (owner, 13 Dec: a
# child said "singer" right after Puffs talked about singing, and it came out
# "single" three times). Only for a few minutes; a new topic later starts fresh.
_context = ("", 0.0)
CONTEXT_S = 300


def set_context(reply: str) -> None:
    global _context
    _context = (reply.strip(), time.time())


def context_hint() -> str:
    text, at = _context
    if not text or time.time() - at > CONTEXT_S:
        return ""
    return text[-240:]   # whisper's prompt holds ~220 tokens; hints follow


def transcribe_note(cfg: dict, wav: Path) -> str:
    """A voice note or a meeting: the bigger model, however long it takes, and nothing of the chat as a hint."""
    m = final_model(cfg)
    if m:
        try:
            return transcribe(cfg, wav, model=m, context=False)
        except (subprocess.SubprocessError, OSError) as e:
            log(f"voice note: the bigger model didn't manage ({type(e).__name__}), using the usual one")
    return transcribe(cfg, wav, context=False)


def transcribe(cfg: dict, wav: Path, model: str | None = None, timeout: float | None = None,
               context: bool = True) -> str:
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "t"
        cmd = [cfg["whisper_bin"], "-m", model or cfg["model"], "-f", str(wav),
               "-l", cfg["language"], "-otxt", "-of", str(out), "-nt", "-np"]
        hints = ". ".join(x for x in (context_hint() if context else "", word_hints()) if x)
        if hints:
            cmd += ["--prompt", hints]
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=timeout)
        text = (out.with_suffix(".txt")).read_text(encoding="utf-8", errors="replace")
    lines = [ln.strip() for ln in text.splitlines()]
    lines = [ln for ln in lines if ln and not NOISE_RE.match(ln)]
    text = "\n".join(lines).strip()
    return "" if is_hallucination(text) else text


# What whisper says to silence or noise (owner, 10 Dec: "Just, just, just, just"
# came back from a quiet ask). The whole text must be one of these to be dropped.
SILENCE_PHRASES = {
    "you", "bye", "thank you for watching", "thanks for watching", "thank you for watching bye",
    "please subscribe", "subscribe", "like and subscribe", "see you next time",
    "subtitles by the amaraorg community", "subtitles by", "transcribed by", "",
}


def is_hallucination(text: str) -> bool:
    words = re.findall(r"[a-z0-9']+", text.lower())
    if " ".join(re.findall(r"[a-z0-9]+", text.lower().replace(".", ""))) in SILENCE_PHRASES and len(words) <= 6:
        return bool(text.strip())
    if len(words) >= 4:   # one word over and over ("just, just, just, just")
        top = max(words.count(w) for w in set(words))
        if len(set(words)) <= 2 and top >= 0.75 * len(words):
            return True
    return False


SUMMARY_SCHEMA = {
    "type": "object",
    "properties": {
        "title": {"type": "string"},
        "summary": {"type": "array", "items": {"type": "string"}},
        "decisions": {"type": "array", "items": {"type": "string"}},
        "action_items": {
            "type": "array",
            "items": {
                "type": "object",
                "properties": {
                    "task": {"type": "string"},
                    "owner": {"type": "string"},
                    "due": {"type": "string"},
                },
                "required": ["task", "owner", "due"],
                "additionalProperties": False,
            },
        },
    },
    "required": ["title", "summary", "decisions", "action_items"],
    "additionalProperties": False,
}
SUMMARY_PROMPT = (
    "You turn a raw voice transcript (a meeting, a conversation or someone thinking out "
    "loud, recorded on a keychain) into clean notes. The transcript comes from speech "
    "recognition, so fix obvious mis-hearings from context, but never invent facts. "
    "title: 3 to 7 words naming what it was about. summary: 3 to 7 short bullet points. "
    "decisions: anything agreed or decided (empty if none). action_items: concrete "
    "follow-ups; owner is a name if one was said, otherwise empty; due is a date or "
    "time if one was said, otherwise empty."
)


def claude_summary(cfg: dict, text: str) -> dict | None:
    """Summary and action items from Claude. Only the transcript text is sent."""
    import anthropic  # pip3 install anthropic

    client = anthropic.Anthropic()   # uses `ant auth login` or ANTHROPIC_API_KEY
    resp = client.messages.create(
        model=cfg["summary_model"],
        max_tokens=4000,
        system=SUMMARY_PROMPT,
        messages=[{"role": "user", "content": text}],
        output_config={"effort": "medium",
                       "format": {"type": "json_schema", "schema": SUMMARY_SCHEMA}},
    )
    if resp.stop_reason == "refusal":
        return None
    raw = "".join(b.text for b in resp.content if b.type == "text")
    return json.loads(raw)


def render_summary(s: dict) -> str:
    out = ["## Summary"] + [f"- {b}" for b in s.get("summary", [])]
    if s.get("decisions"):
        out += ["", "## Decisions"] + [f"- {d}" for d in s["decisions"]]
    if s.get("action_items"):
        out += ["", "## Action items"]
        for a in s["action_items"]:
            extra = ", ".join(x for x in (a.get("owner"), f"due {a['due']}" if a.get("due") else "") if x)
            out.append(f"- [ ] {a['task']}" + (f" ({extra})" if extra else ""))
    return "\n".join(out)


def summarize(cfg: dict, text: str) -> tuple[str, str]:
    """Returns (title, Markdown sections) for a note-taking recording, or ("", "").
    Uses Claude by default; summarize_cmd (e.g. a local model) wins if set."""
    if not text:
        return "", ""
    if cfg.get("summarize_cmd"):
        r = subprocess.run(cfg["summarize_cmd"], shell=True, input=text, capture_output=True, text=True)
        return "", ("## Summary\n" + r.stdout.strip()) if r.returncode == 0 and r.stdout.strip() else ""
    if cfg.get("summarize") != "claude" or len(text.split()) < cfg.get("summary_min_words", 60):
        return "", ""
    try:
        s = claude_summary(cfg, text)
    except Exception as e:   # no network, not signed in...: keep the transcript anyway
        log(f"summary skipped: {e}")
        return "", ""
    if not s:
        return "", ""
    return s.get("title", "").strip(), render_summary(s)


# ------------------------------------------------------------------- markdown

def recorded_at(name: str, fallback: float) -> dt.datetime:
    m = NAME_RE.match(name)
    if m and m.group(1):
        t = dt.datetime.strptime(m.group(1), "%Y%m%dT%H%M%SZ").replace(tzinfo=dt.timezone.utc)
    else:  # device clock wasn't set yet: use when we collected it
        t = dt.datetime.fromtimestamp(fallback, dt.timezone.utc)
    return t.astimezone()  # your Mac's local time zone


def fmt_dur(s: float) -> str:
    s = int(round(s))
    return f"{s // 60}m {s % 60:02d}s" if s >= 60 else f"{s}s"


def fmt_time(t: dt.datetime) -> str:
    return t.strftime("%I:%M %p").lstrip("0")


def safe_title(title: str) -> str:
    title = re.sub(r'[\\/:*?"<>|#^\[\]]', "", title).strip()
    return title[:60] or "Voice note"


def write_note(cfg: dict, when: dt.datetime, dur: float, text: str, audio: Path, summary: str,
               title: str = "", note_id: str = "") -> Path:
    folder = Path(cfg["vault"]) / cfg["folder"] / "Notes"
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / f"{when:%Y-%m-%d %H%M%S} {safe_title(title)}.md"
    body = [
        "---",
        "type: puffs-note",
        *([f"id: {note_id}"] if note_id else []),   # what Puffs calls it (puffs_vnotes.py)
        f"recorded: {when.isoformat(timespec='seconds')}",
        f"duration_s: {round(dur)}",
        f'audio: "{audio}"',
        "tags: [puffs, voice-note]" if not summary else "tags: [puffs, voice-note, meeting]",
        "---",
        f"# {title or 'Voice note'}, {when:%a %b} {when.day}, {fmt_time(when)}",
        "",
    ]
    if summary:
        body += [summary, "", "## Transcript"]
    body.append(text or NOTHING_SAID)
    path.write_text("\n".join(body) + "\n", encoding="utf-8")
    return path


def append_daily(cfg: dict, when: dt.datetime, dur: float, text: str, audio: Path) -> Path | None:
    if not text:
        return None  # background noise only: keep the vault clean
    folder = Path(cfg["vault"]) / cfg["folder"] / "Daily"
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / f"{when:%Y-%m-%d}.md"
    if not path.exists():
        path.write_text(
            "---\ntype: puffs-daily\n"
            f"date: {when:%Y-%m-%d}\ntags: [puffs, transcript]\n---\n"
            f"# Heard on {when:%A, %B} {when.day}\n",
            encoding="utf-8",
        )
    with open(path, "a", encoding="utf-8") as f:
        f.write(f"\n## {fmt_time(when)} ({fmt_dur(dur)})\n\n{text}\n\n<sub>audio: {audio}</sub>\n")
    return path


def link_in_daily(cfg: dict, when: dt.datetime, dur: float, note: Path) -> None:
    """List each note-taking recording in that day's page too, so the day reads in one place."""
    folder = Path(cfg["vault"]) / cfg["folder"] / "Daily"
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / f"{when:%Y-%m-%d}.md"
    if not path.exists():
        path.write_text(
            "---\ntype: puffs-daily\n"
            f"date: {when:%Y-%m-%d}\ntags: [puffs, transcript]\n---\n"
            f"# Heard on {when:%A, %B} {when.day}\n",
            encoding="utf-8",
        )
    with open(path, "a", encoding="utf-8") as f:
        f.write(f"\n## {fmt_time(when)} ({fmt_dur(dur)}) note: [[{note.stem}]]\n")


# ----------------------------------------------------------------------- sync

def backup_chat(cfg: dict, dev: Device) -> Path | None:
    """Copies the Messages history (the one thing that lives only on the card)
    to <vault>/<folder>/Keychain/chat.txt; the previous copy stays as chat.prev.txt.
    tools/puffs_restore_card.py puts it back on a fresh card."""
    try:
        data = dev.chat_history()
    except (urllib.error.URLError, OSError) as e:
        log(f"chat history backup skipped ({e})")
        return None
    if not data:
        return None
    dest = Path(cfg["vault"]) / cfg["folder"] / "Keychain" / "chat.txt"
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        if dest.read_bytes() == data:
            return dest
        shutil.copy2(dest, dest.with_name("chat.prev.txt"))
    tmp = dest.with_name("chat.txt.part")
    tmp.write_bytes(data)
    os.replace(tmp, dest)
    log(f"chat history backed up ({len(data)} bytes) -> {dest}")
    return dest


def sync_once(cfg: dict, dev: Device) -> int:
    st = dev.status()
    log(f"connected: battery {st.get('battery_percent')}%, {st.get('files_waiting')} waiting, "
        f"{st.get('sd_free_mb')} MB free")
    dev.set_time()
    backup_chat(cfg, dev)
    files = dev.files()
    if not files:
        return 0
    dev.sync_state("begin")
    done, notes = 0, []
    try:
        for item in sorted(files, key=lambda x: x["name"]):
            name = item["name"]
            if not NAME_RE.match(name):
                log(f"skipping unexpected file {name}")
                continue
            is_note = NAME_RE.match(name).group(2) != "amb"
            if c_only_notes(cfg) and not is_note:
                if old_always_on(name):   # owner, 23 Dec 2:38 PM: "Always on listening clips should be able to be removed"
                    dev.delete(name)
                    log(f"{name}: old always-on clip removed from the keychain (a copy is in sd-backup/2026-12-23-1357)")
                    done += 1
                continue   # anything else that isn't a note waits on the keychain
            collected = time.time()
            when = recorded_at(name, collected)
            audio_dir = Path(cfg["audio_dir"]) / f"{when:%Y}" / f"{when:%m}"
            audio_dir.mkdir(parents=True, exist_ok=True)
            dest = audio_dir / name
            if cfg.get("copy_only") and dest.exists() and dest.stat().st_size == item.get("size"):
                continue   # already copied; waits on the keychain for transcription
            if is_note and dest.exists() and dest.stat().st_size == item.get("size"):
                notes.append((name, when, dest))   # here since a round that didn't get to finish
                continue
            size = dev.download(name, dest, item.get("size"))
            if size != item.get("size", size):
                log(f"{name}: size mismatch ({size} vs {item['size']}), will retry next time")
                dest.unlink(missing_ok=True)
                continue
            if cfg.get("copy_only"):
                log(f"{name}: copied to {dest} (kept on the keychain until it can be transcribed)")
                done += 1
                continue
            if is_note:
                notes.append((name, when, dest))   # written up below: a meeting takes minutes, and Puffs needn't wait
                continue
            dur = repair_wav(dest)
            out = append_daily(cfg, when, dur, transcribe(cfg, dest), dest)
            log(f"{name} ({fmt_dur(dur)}) -> {out or 'silence, no text'}")
            # Only remove from the device once audio AND text are safe on the Mac.
            if cfg.get("delete_after_sync", True):
                dev.delete(name)
            done += 1
    finally:
        dev.sync_state("end")
    told = [finish_note(cfg, dev, *n) for n in reversed(notes)]   # the newest first: it's the one being waited for
    if not all(told):
        raise ConnectionError("a voice note wasn't finished (its vnote-mac line says why); tried again next round")
    return done + len(told)


def finish_note(cfg: dict, dev: Device, name: str, when: dt.datetime, dest: Path) -> bool:
    """A voice note whose sound is on the Mac: its words, its page on Puffs, and only then its place in the inbox.
    Already written up (Puffs went away before it could be told): only the telling is done again."""
    import puffs_vnotes
    note_id, t0 = name[:-4], time.time()
    path = puffs_vnotes.find(cfg, note_id)
    if not path:
        puffs_vnotes.send(dev, {"id": note_id, "state": "writing", "at": int(when.timestamp())})
        try:
            dur = repair_wav(dest)
            text = transcribe_note(cfg, dest)
            title, md = puffs_vnotes.write_up(cfg, text)
            path = write_note(cfg, when, dur, text, dest, md, title, note_id)
        except Exception as e:   # one bad note never holds up the rest; its sound stays, and it's tried again next round
            log(f"vnote-mac id={note_id} saved=no sent=no why={type(e).__name__} took_s={time.time() - t0:.0f}")
            puffs_vnotes.FAILED[note_id] = puffs_vnotes.FAILED.get(note_id, 0) + 1
            return False
        link_in_daily(cfg, when, dur, path)
    puffs_vnotes.FAILED.pop(note_id, None)
    note = puffs_vnotes.parse(path)
    told = puffs_vnotes.send(dev, puffs_vnotes.page(note, cfg.get("plain") or (lambda t: t)))
    # never its words: the numbers, and the same id as Puffs' own "vnote" line in battery.log
    log(f"vnote-mac id={note_id} rec_s={note['secs']} words={len(note['text'].split())} todos={len(note['todos'])} "
        f"title={'yes' if note['title'] else 'no'} summary={'yes' if note['summary'] else 'no'} saved=yes "
        f"sent={'yes' if told else 'no'} took_s={time.time() - t0:.0f}")
    if told:   # a note's DELETE only moves its sound to Puffs' notes/ (vnotes_keep_audio): always, whatever
        dev.delete(name)   # delete_after_sync says about clips
    return told


BATTERY_LOG = Path("~/Documents/Puffs/Logs/puffs-battery.log").expanduser()

INBOX_WARN = 100   # recordings waiting on the keychain before the bridge log warns (23 Dec: 3,766 piled up unseen)


def inbox_warning(waiting) -> str | None:
    """The bridge log's warning when recordings pile up on the keychain's card, else None."""
    try:
        n = int(waiting)
    except (TypeError, ValueError):
        return None
    if n < INBOX_WARN:
        return None
    return (f"WARNING recordings: {n}{'+' if n >= 500 else ''} waiting on the keychain's card (more than {INBOX_WARN}); "
            "they slow its start-up. The bridge collects them every 10 minutes; if this stays, check the log above")


def freeze_lines(text: str) -> set[str]:
    """The battery log's freeze-restart lines (written before the clock is set, so "-" in place of a time)."""
    return {line for line in text.splitlines() if "restarted after a freeze" in line}


ALWAYS_ON_ENDED = dt.datetime(2026, 12, 18, tzinfo=dt.timezone.utc)   # always-on listening compiled out 17 Dec


def old_always_on(name: str) -> bool:
    """An always-on (_amb) clip recorded before always-on listening was switched off; boot-numbered ones (no clock
    yet) and anything newer stay on the keychain."""
    m = NAME_RE.match(name)
    if not m or m.group(2) != "amb" or not m.group(1):
        return False
    t = dt.datetime.strptime(m.group(1), "%Y%m%dT%H%M%SZ").replace(tzinfo=dt.timezone.utc)
    return t < ALWAYS_ON_ENDED


def c_only_notes(cfg: dict) -> bool:
    return bool(cfg.get("only_notes"))


def collect_recordings(cfg: dict) -> int:
    """One pass of collecting the keychain's recordings, run by the bridge when Puffs says a note waits
    sync service hadn't run since the bridge took over, and 3,766 clips sat on the card). Each file leaves the
    keychain only once its audio and text are on the Mac (sync_once); without Whisper the audio is only copied and
    stays on the keychain. Returns how many were collected; raises on a network error (the caller logs it)."""
    if not (cfg.get("device") and cfg.get("token")):
        return 0
    c = dict(cfg)
    problems = check_setup(c)
    if any(pr.startswith("token") for pr in problems):
        return 0
    if problems:
        c["copy_only"] = True
    c["only_notes"] = True   # the bridge collects notes only; old always-on (_amb) clips stay on the keychain (23 Dec)
    dev = Device(c["device"], c["token"], timeout=20)
    st = dev.status()
    warn = inbox_warning(st.get("files_waiting"))
    if warn:
        log(warn)
    if not st.get("files_waiting"):
        return 0
    return sync_once(c, dev)   # with the rest of Puffs (owner 20 Dec 8:34 AM)


def append_battery_log(data: bytes, path: Path | None = None) -> bool:
    """The keychain's own push (POST /batlog, 19 Dec): the lines it just wrote to its card, appended to the
    Mac's copy, so it's fresh while the keychain rests with Wi-Fi off. Whole lines of text only; the
    30-minute copy still replaces the file with the card's whole log when it can reach the keychain."""
    path = path or BATTERY_LOG
    if not data or len(data) > 16384 or not data.endswith(b"\n"):
        return False
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        return False
    if any(ch < " " and ch not in "\n\t" for ch in text):
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    new = text[batlog_overlap(_file_tail(path, 20000), text):]
    if new:
        with path.open("a", encoding="utf-8") as f:
            f.write(new)
    file_battery_days_safely(text, battery_days_dir(path))
    return True


def _file_tail(path: Path, n: int) -> str:
    try:
        with path.open("rb") as f:
            f.seek(max(0, f.seek(0, os.SEEK_END) - n))
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def batlog_overlap(tail: str, text: str) -> int:
    """How much of a post's front (whole lines) the Mac's copy already ends with. The keychain sends its lines
    again when it doesn't hear the bridge's "ok" (26 Dec: a boot block 5 times, each post the last one plus
    what came since): only what's new is appended. Lines carry their time and uptime, so a real line twice
    in a row doesn't happen."""
    best, i = 0, 0
    while (j := text.find("\n", i)) >= 0:
        k = j + 1
        if k <= len(tail) and tail.endswith(text[:k]) and (k == len(tail) or tail[-k - 1] == "\n"):
            best = k
        i = k
    return best


def fetch_text(cfg: dict, name: str) -> str:
    """One text file of the keychain's /puffs folder, "" if it isn't there. Raises if the keychain can't be reached."""
    if not (cfg.get("device") and cfg.get("token")):
        return ""
    tmp = BATTERY_LOG.with_name(f"puffs-{name}.part")
    tmp.parent.mkdir(parents=True, exist_ok=True)
    try:
        Device(cfg["device"], cfg["token"], timeout=20).download(name, tmp)
        return tmp.read_text("utf-8", "replace")
    except urllib.error.HTTPError as e:
        if e.code != 404:
            raise
        return ""
    finally:
        tmp.unlink(missing_ok=True)


def fetch_battery_log(cfg: dict) -> Path | None:
    """Copies the keychain's battery.log (and its older half) to ~/Documents/Puffs/Logs/puffs-battery.log,
    so the battery test can be read without the card (18 Dec). Best effort: None if unreachable."""
    if not (cfg.get("device") and cfg.get("token")):
        return None
    dev = Device(cfg["device"], cfg["token"], timeout=10)
    parts = []
    for name in ("battery.log.old", "battery.log"):
        tmp = BATTERY_LOG.with_name(f"puffs-{name}.part")   # beside it, inside the Puffs folder
        try:
            dev.download(name, tmp)
            parts.append(tmp.read_bytes())
        except urllib.error.HTTPError:
            pass   # not there yet (no .old until the log passes 512 KB)
        except (urllib.error.URLError, OSError):
            return None
        finally:
            tmp.unlink(missing_ok=True)
    if not parts:
        return None
    BATTERY_LOG.parent.mkdir(parents=True, exist_ok=True)
    data = b"".join(parts)
    BATTERY_LOG.write_bytes(data)
    file_battery_days_safely(data.decode("utf-8", "replace"), battery_days_dir(BATTERY_LOG))
    return BATTERY_LOG


# ---------------------------------------------------------------- battery log by day
# Beside puffs-battery.log (unchanged), battery-days/puffs-battery-YYYY-MM-DD.log keeps each Pacific day's
# lines once (27 Dec). Both copies feed it (the keychain's push and the 30-minute whole-log copy overlap), so a
# line already in its day file is skipped. Lines are "YYYY-MM-DD HH:MM:SS +Ns text" in local time; "-" lines
# (no clock yet) and "+0s" lines (the boot block, stamped in UTC) go with the next normally stamped line.
# At most DAYS_KEEP files / DAYS_MAX_BYTES; only the oldest puffs-battery-*.log go, raw-* files are never touched.

LA = ZoneInfo("America/Los_Angeles")
DAYS_KEEP = 60
DAYS_MAX_BYTES = 100 * 1024 * 1024
DAY_FILE_RE = re.compile(r"^puffs-battery-(\d{4}-\d{2}-\d{2})\.log$")
_STAMP_RE = re.compile(r"^(\d{4}-\d{2}-\d{2}) (\d{2}:\d{2}:\d{2}) \+(\d+)s(?: |$)")
_day_seen: dict[Path, tuple[tuple[int, int], set[bytes]]] = {}   # day file -> ((size, mtime_ns), line hashes)
_day_held: dict[Path, list[str]] = {}   # days dir -> trailing undated lines waiting for their next stamped line


def battery_days_dir(log_path: Path | None = None) -> Path:
    return (log_path or BATTERY_LOG).parent / "battery-days"


def battery_line_day(line: str) -> str | None:
    """The day a normally stamped line belongs to; None for "-", "+0s" (UTC boot block) and unreadable lines."""
    m = _STAMP_RE.match(line)
    if not m or m.group(3) == "0":
        return None
    try:
        dt.date.fromisoformat(m.group(1))
    except ValueError:
        return None
    return m.group(1)


def _utc_line_day(line: str) -> str | None:
    """A "+0s" line's Pacific day, read from its UTC stamp (only for undated lines nothing follows)."""
    m = _STAMP_RE.match(line)
    if not m:
        return None
    try:
        t = dt.datetime.fromisoformat(f"{m.group(1)}T{m.group(2)}").replace(tzinfo=dt.timezone.utc)
    except ValueError:
        return None
    return t.astimezone(LA).date().isoformat()


def split_battery_days(lines: list[str]) -> tuple[dict[str, list[str]], list[str]]:
    """Lines grouped by day, in order; undated lines join the next stamped line's day. Returns (days, trailing
    undated lines with no stamped line after them)."""
    days: dict[str, list[str]] = {}
    pending: list[str] = []
    for line in lines:
        day = battery_line_day(line)
        if day is None:
            pending.append(line)
            continue
        days.setdefault(day, []).extend(pending)
        days[day].append(line)
        pending = []
    return days, pending


def _line_keys(lines: list[str]) -> list[bytes]:
    """A hash per line for spotting repeats. An undated line is keyed with the stamped line it's filed before,
    so a boot block's identical "- +0s ..." lines from two boots on one day are both kept, yet each once."""
    keys: list[bytes] = [b""] * len(lines)
    after = ""
    for i in range(len(lines) - 1, -1, -1):
        line = lines[i]
        if battery_line_day(line) is not None:
            after = line
            keys[i] = hashlib.blake2b(line.encode("utf-8", "replace"), digest_size=12).digest()
        else:
            keys[i] = hashlib.blake2b(f"{line}\0{after}".encode("utf-8", "replace"), digest_size=12).digest()
    return keys


def _day_known(path: Path) -> set[bytes]:
    """The hashes of a day file's lines, from memory unless the file changed on disk since."""
    try:
        st = path.stat()
    except FileNotFoundError:
        _day_seen.pop(path, None)
        return set()
    key = (st.st_size, st.st_mtime_ns)
    cached = _day_seen.get(path)
    if cached and cached[0] == key:
        return cached[1]
    with path.open("r", encoding="utf-8", errors="replace") as f:
        seen = set(_line_keys([l.rstrip("\n") for l in f]))
    _day_seen[path] = (key, seen)
    return seen


def _append_day(path: Path, lines: list[str]) -> int:
    seen = _day_known(path)
    new = []
    for line, h in zip(lines, _line_keys(lines)):
        if h not in seen:
            seen.add(h)
            new.append(line)
    if new:
        fd = os.open(path, os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o600)
        try:
            os.fchmod(fd, 0o600)
            os.write(fd, "".join(l + "\n" for l in new).encode("utf-8", "replace"))
        finally:
            os.close(fd)
    st = path.stat()
    _day_seen[path] = ((st.st_size, st.st_mtime_ns), seen)
    return len(new)


def prune_battery_days(days_dir: Path, keep: int = DAYS_KEEP, max_bytes: int = DAYS_MAX_BYTES) -> list[Path]:
    """Removes the oldest day files until at most `keep` remain and they total at most `max_bytes` (the newest
    always stays). Only puffs-battery-YYYY-MM-DD.log files count or go."""
    files = []
    for p in days_dir.iterdir():
        m = DAY_FILE_RE.match(p.name)
        if m and p.is_file():
            files.append((m.group(1), p, p.stat().st_size))
    files.sort()
    total = sum(f[2] for f in files)
    gone = []
    while len(files) > 1 and (len(files) > keep or total > max_bytes):
        _, p, size = files.pop(0)
        p.unlink(missing_ok=True)
        _day_seen.pop(p, None)
        total -= size
        gone.append(p)
    return gone


def file_battery_days(text: str, days_dir: Path | None = None, final: bool = False) -> dict[str, int]:
    """Adds a batch of battery-log lines to their day files, skipping lines a day file already has. Trailing
    undated lines wait in memory for the next batch; with final=True (seeding) they're filed now: under their
    UTC stamp's Pacific day, else the last stamped day. Returns new lines per day."""
    days_dir = days_dir or battery_days_dir()
    lines = text.split("\n")
    if lines and lines[-1] != "":
        lines = lines[:-1]   # a last line without its newline is still being written: the next copy has it whole
    lines = [l for l in lines if l.strip()]
    held = _day_held.pop(days_dir, [])
    if held:
        here = set(lines)
        lines = [l for l in held if l not in here] + lines
    days, pending = split_battery_days(lines)
    if pending:
        if final:
            day = next((d for d in map(_utc_line_day, pending) if d), None) \
                or (next(reversed(days)) if days else dt.datetime.now(LA).date().isoformat())
            days.setdefault(day, []).extend(pending)
        else:
            _day_held[days_dir] = pending[-2000:]
    if not days:
        return {}
    days_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
    added = {day: _append_day(days_dir / f"puffs-battery-{day}.log", ls) for day, ls in days.items()}
    prune_battery_days(days_dir)
    return added


def file_battery_days_safely(text: str, days_dir: Path) -> dict[str, int]:
    """file_battery_days for the copies: any failure is a short warning, never a stop."""
    try:
        return file_battery_days(text, days_dir)
    except Exception as e:   # disk full, permissions, a bad line: puffs-battery.log is already written
        log(f"WARNING battery days: not filed ({type(e).__name__}: {str(e)[:120]})")
        return {}


def seed_battery_days(raw: Path, days_dir: Path | None = None) -> dict[str, int]:
    """Fills the day files from a saved battery log (e.g. battery-days/raw-*.log). Lines already there are skipped."""
    return file_battery_days(Path(raw).read_text(encoding="utf-8", errors="replace"), days_dir, final=True)


def load_config(args) -> dict:
    cfg = dict(DEFAULTS)
    path = Path(args.config).expanduser()
    if path.exists():
        cfg.update(json.loads(path.read_text()))
    for k in DEFAULTS:
        v = getattr(args, k, None)
        if v is not None:
            cfg[k] = v
    cfg["token"] = os.environ.get("PUFFS_TOKEN", cfg["token"])
    for k in ("vault", "audio_dir", "model"):
        cfg[k] = str(Path(cfg[k]).expanduser())
    return cfg


def check_setup(cfg: dict) -> list[str]:
    problems = []
    tok = cfg["token"]
    if len(tok) < 16 or " " in tok or tok == "change-me":
        problems.append("token is missing or too short: put a random 16+ character token in config.json "
                        "(the same as CONFIG_PUFFS_SYNC_TOKEN)")
    if not shutil.which(cfg["whisper_bin"]):
        problems.append(f"'{cfg['whisper_bin']}' not found: run  brew install whisper-cpp")
    if not Path(cfg["model"]).exists():
        problems.append(f"whisper model not found at {cfg['model']} (see companion/README.md)")
    return problems


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description="Collect and transcribe Puffs recordings.")
    p.add_argument("--config", default=str(CONFIG_PATH))
    p.add_argument("--device")
    p.add_argument("--token")
    p.add_argument("--vault", help="folder to write Markdown into, e.g. your Obsidian vault")
    p.add_argument("--audio-dir", dest="audio_dir")
    p.add_argument("--model")
    p.add_argument("--whisper-bin", dest="whisper_bin")
    p.add_argument("--interval", type=int)
    p.add_argument("--keep-on-device", dest="delete_after_sync", action="store_const", const=False)
    p.add_argument("--once", action="store_true", help="sync once and exit")
    p.add_argument("--seed-days", dest="seed_days", metavar="FILE",
                   help="file a saved battery log into battery-days/puffs-battery-YYYY-MM-DD.log, then exit")
    p.add_argument("--days-dir", dest="days_dir", help="with --seed-days: the day files' folder")
    args = p.parse_args(argv)
    if args.seed_days:
        added = seed_battery_days(Path(args.seed_days).expanduser(),
                                  Path(args.days_dir).expanduser() if args.days_dir else None)
        for day, n in sorted(added.items()):
            print(f"{day}: {n} new line(s)")
        return 0
    cfg = load_config(args)

    problems = check_setup(cfg)
    # Without Whisper, still copy the audio over (nothing is deleted from the
    # keychain until it's transcribed); only a bad token stops everything
    if any(pr.startswith("token") for pr in problems):
        for pr in problems:
            log("setup: " + pr)
        return 2
    if problems:
        for pr in problems:
            log("setup: " + pr)
        log("copying audio only: transcription starts once Whisper is set up")
        cfg["copy_only"] = True

    dev = Device(cfg["device"], cfg["token"])
    log(f"writing Markdown to {Path(cfg['vault']) / cfg['folder']}")
    misses = 0
    while True:
        try:
            n = sync_once(cfg, dev)
            misses = 0
            if n:
                log(f"synced {n} recording(s)")
        except urllib.error.HTTPError as e:
            log(f"device said {e.code}: {e.reason}" + (" (check the token)" if e.code == 401 else ""))
        except (urllib.error.URLError, OSError) as e:
            # A dropped connection mid-pass (Wi-Fi hiccup, the keychain
            # restarting) is retried; finished files are already off the
            # keychain, so the next pass resumes where this one stopped.
            misses += 1
            if misses <= 5:
                log(f"device not reachable ({e}); retrying in 15 s ({misses}/5)")
                time.sleep(15)
                continue
            log(f"device not reachable ({e}). Is it plugged in and on Wi-Fi?")
            misses = 0
        except subprocess.CalledProcessError as e:
            log(f"whisper failed: {e.stderr.decode(errors='replace')[-400:]}")
        if args.once:
            return 0
        time.sleep(cfg["interval"])


if __name__ == "__main__":
    sys.exit(main())
