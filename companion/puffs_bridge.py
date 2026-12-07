#!/usr/bin/env python3
"""
Puffs bridge: talk to Claude through the keychain (milestone 5).

Runs on your Mac. When you hold BOOT and speak, the keychain sends the
audio here. The bridge:

  1. transcribes it locally with whisper.cpp,
  2. asks Claude: by default straight through the Claude API (no Obsidian
     needed), or optionally through Claude Code so it can read and write
     files in a folder you choose, such as your Obsidian vault,
  3. turns the answer into speech with the Mac's built-in voice,
  4. streams that audio back to the keychain's speaker,
  5. logs the exchange to <vault>/Puffs/Conversations/YYYY-MM-DD.md
     ("vault" is just a folder; it defaults to ~/Documents/Puffs).

    python3 puffs_bridge.py

Settings come from ~/.config/puffs/config.json (the same file as
puffs_sync.py). See companion/README.md.
"""
from __future__ import annotations

import argparse
import hmac
import datetime as dt
import http.server
import io
import json
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_sync  # noqa: E402  (shared config + whisper helpers)
from puffs_sync import log  # noqa: E402

BRIDGE_DEFAULTS = {
    "bridge_port": 8765,
    "brain": "api",                # "api" (straight to Claude), "claude-code" (can edit files), or "command"
    "claude_bin": "claude",
    "claude_tools": "Read,Write,Edit,Glob,Grep",
    "api_model": "claude-opus-5-5",
    "brain_cmd": "",               # for brain = "command": reads prompt on stdin
    "tts": "say",                  # "say" (macOS voice) or "command"
    "voice": "",                   # e.g. "Samantha"; empty = system default
    "tts_cmd": "",                 # for tts = "command": text on stdin, writes WAV to {out}
    "memory_minutes": 15,          # keep conversation context this long between questions
    # Weather from Apple Weather, through a Shortcut on this Mac (see README).
    # {out} is a temporary file the Shortcut's output is written to. "" turns weather off.
    "weather_cmd": 'shortcuts run "Puffs Weather" --output-path {out}',
    "weather_minutes": 30,
    # Today's suggestion: your morning brief writes one line here (relative to vault).
    "suggestion_file": "Puffs/Today.md",
}
SAMPLE_RATE = 16000

VOICE_STYLE = (
    "You are Puffs, a small, friendly voice assistant living on the user's keychain. "
    "Your reply will be spoken aloud through a tiny speaker, so answer in one to three "
    "short, natural sentences. No markdown, lists, headings, code, URLs or emoji."
)
# Added only for brain = "claude-code", which works inside the folder.
FILES_STYLE = (
    " If you did something (like saving a note), say briefly what you did. "
    "The working folder holds the user's notes (it may be an Obsidian vault): when asked "
    "to save, back up, or remember something, write it as Markdown in Puffs/Inbox/ unless "
    "told otherwise."
)


# ---------------------------------------------------------------- weather

WEATHER_KINDS = [   # first match wins
    ("storm", ("thunder", "storm", "lightning")),
    ("snow", ("snow", "sleet", "flurr", "hail", "blizzard", "ice", "freezing")),
    ("rain", ("rain", "drizzle", "shower")),
    ("fog", ("fog", "haze", "hazy", "smok", "mist", "dust")),
    ("cloud", ("cloud", "overcast")),
    ("sun", ("clear", "sun", "fair", "hot")),
]


def weather_kind(condition: str) -> str:
    c = condition.lower()
    for kind, words in WEATHER_KINDS:
        if any(w in c for w in words):
            return kind
    return ""


def parse_weather(raw: str) -> dict | None:
    """Reads what the "Puffs Weather" Shortcut outputs: a dictionary (JSON),
    "key: value" lines, or plain text. Keys used: condition, temp, high, low,
    rain (chance of rain, in percent)."""
    raw = raw.strip()
    if not raw:
        return None
    data: dict = {}
    try:
        loaded = json.loads(raw)
        if isinstance(loaded, dict):
            data = {str(k).strip().lower(): v for k, v in loaded.items()}
    except ValueError:
        for line in raw.splitlines():
            if ":" in line:
                k, v = line.split(":", 1)
                data[k.strip().lower()] = v.strip()
    if not data:
        data = {"condition": raw.splitlines()[0][:40]}
    cond = str(data.get("condition", "")).strip()
    temp = str(data.get("temp", data.get("temperature", ""))).strip()
    if temp and not temp.endswith("°") and "°" not in temp:
        try:
            temp = f"{round(float(temp))}°"
        except ValueError:
            pass
    rain_txt = str(data.get("rain", data.get("precipitation chance", ""))).strip().rstrip("%")
    try:
        rain = int(float(rain_txt)) if rain_txt else None
        if rain is not None and rain <= 1 and "." in rain_txt:
            rain = int(float(rain_txt) * 100)   # 0.7 means 70%
    except ValueError:
        rain = None
    kind = weather_kind(cond)
    if rain is not None and rain >= 60 and kind not in ("storm", "snow"):
        kind = "rain"
    parts = [p for p in (temp, cond) if p]
    if rain is not None and rain >= 30 and "rain" not in cond.lower():
        parts.append(f"{rain}% rain")
    hi, lo = str(data.get("high", "")).strip(), str(data.get("low", "")).strip()
    text = ", ".join(parts)[:44]
    spoken = text + (f", high {hi}, low {lo}" if hi and lo else "")
    return {"kind": kind, "text": text, "spoken": spoken}


def echo_line(question: str, width: int = 60) -> str:
    """Whisper's transcript on one short line for the screen, minus filler."""
    text = re.sub(r",?\s*\b(um+|uh+|erm|you know)\b[,.]?", "", question, flags=re.I)
    text = re.sub(r"\s+", " ", text).strip(" ,.") or question.strip()
    text = text[:1].upper() + text[1:]
    text = device_text(text) or ""
    return text if len(text) <= width else text[:width - 3].rsplit(" ", 1)[0] + "..."


def device_text(text: str | None) -> str | None:
    """The keychain's fonts are plain ASCII, so tidy up what it shows."""
    if not text:
        return text
    for a, b in (("°F", "F"), ("°C", "C"), ("°", ""), ("’", "'"), ("‘", "'"), ("“", '"'), ("”", '"'),
                 ("–", "-"), ("—", "-"), ("…", "...")):
        text = text.replace(a, b)
    return text.encode("ascii", "ignore").decode()


WEATHER_WORDS = re.compile(r"\b(weather|rain\w*|umbrella|forecast|temperature|snow\w*|sunny|cold|warm|hot|jacket|coat)\b", re.I)


class Weather:
    """Asks Apple Weather (through the Shortcut) every weather_minutes."""

    def __init__(self, cfg: dict):
        self.cfg = cfg
        self.current: dict | None = None
        self.checked = 0.0
        self._lock = threading.Lock()

    def refresh(self) -> dict | None:
        cmd = self.cfg.get("weather_cmd") or ""
        if not cmd:
            return None
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "weather.txt"
            try:
                r = subprocess.run(cmd.replace("{out}", shlex.quote(str(out))), shell=True,
                                   capture_output=True, text=True, timeout=60)
            except subprocess.TimeoutExpired:
                log("weather: the Shortcut took too long")
                return self.current
            raw = out.read_text(errors="replace") if out.exists() else r.stdout
            if r.returncode != 0 and not raw.strip():
                log(f"weather: {r.stderr.strip()[-200:] or 'Shortcut failed'}")
                return self.current
        w = parse_weather(raw)
        with self._lock:
            self.current = w or self.current
            self.checked = time.time()
        return self.current

    def get(self) -> dict | None:
        """Cached weather; refreshes in the background when it's stale."""
        stale = time.time() - self.checked > self.cfg.get("weather_minutes", 30) * 60
        if stale and self.cfg.get("weather_cmd") and self._lock.acquire(blocking=False):
            self.checked = time.time()   # don't start two refreshes
            self._lock.release()
            threading.Thread(target=self.refresh, daemon=True).start()
        return self.current

    def for_device(self) -> dict | None:
        w = self.get()
        return {"kind": w["kind"], "text": device_text(w["text"])} if w else None

    def for_claude(self) -> str:
        w = self.get()
        return f" Current local weather (from Apple Weather on the user's Mac): {w['spoken']}." if w else ""


# ------------------------------------------------------------ suggestion

def todays_suggestion(cfg: dict) -> str | None:
    """First real line of <vault>/Puffs/Today.md, if it was written today.
    Your morning brief in Claude writes it (see README), so nothing else is
    contacted."""
    rel = cfg.get("suggestion_file") or ""
    if not rel:
        return None
    path = Path(cfg["vault"]).expanduser() / rel
    try:
        if dt.date.fromtimestamp(path.stat().st_mtime) != dt.date.today():
            return None
        text = path.read_text(errors="replace")
    except OSError:
        return None
    if text.startswith("---"):          # skip YAML front matter
        end = text.find("\n---", 3)
        text = text[end + 4:] if end > 0 else ""
    for line in text.splitlines():
        if line.lstrip().startswith("#"):    # headings are titles, not the suggestion
            continue
        line = re.sub(r"^\s*([-*>]|\d+\.)\s*", "", line).strip()
        line = re.sub(r"[*_`]", "", line)
        if line:
            return line[:150]
    return None


# ---------------------------------------------------------------- brains

class Brain:
    """Remembers the conversation for `memory_minutes`, then starts fresh."""

    def __init__(self, cfg: dict, context=lambda: ""):
        self.cfg = cfg
        self.context = context          # extra facts for Claude, e.g. the weather
        self.last = 0.0
        self.session_id = None          # claude-code
        self.history: list[dict] = []   # api

    def _fresh(self) -> bool:
        return time.time() - self.last > self.cfg["memory_minutes"] * 60

    def ask(self, text: str) -> str:
        return " ".join(self.ask_stream(text)).strip()

    def ask_stream(self, text: str):
        """Yields the answer a sentence at a time, so speech can start early."""
        if self._fresh():
            self.session_id, self.history = None, []
        self.last = time.time()
        if self.cfg["brain"] == "api":
            yield from self._api_stream(text)
        else:
            yield from split_sentences(self._answer(text))

    def _answer(self, text: str) -> str:
        kind = self.cfg["brain"]
        if kind == "claude-code":
            return self._claude_code(text)
        if kind == "api":
            return self._api(text)
        if kind == "command":
            r = subprocess.run(self.cfg["brain_cmd"], shell=True, input=text,
                               capture_output=True, text=True, timeout=120)
            return r.stdout.strip() or "Sorry, I didn't get an answer."
        raise ValueError(f"unknown brain {kind!r}")

    def _claude_code(self, text: str) -> str:
        # Claude Code in headless mode, working inside your vault, with file
        # tools only (no shell). --resume keeps a short-term conversation.
        cmd = [self.cfg["claude_bin"], "-p", text, "--output-format", "json",
               "--permission-mode", "acceptEdits",
               "--allowedTools", self.cfg["claude_tools"],
               "--append-system-prompt", VOICE_STYLE + FILES_STYLE + self.context()]
        if self.session_id:
            cmd += ["--resume", self.session_id]
        r = subprocess.run(cmd, cwd=self.cfg["vault"], capture_output=True, text=True, timeout=300)
        if r.returncode != 0:
            log(f"claude failed: {r.stderr.strip()[-300:]}")
            return "Sorry, Claude Code ran into a problem on the Mac."
        out = json.loads(r.stdout)
        self.session_id = out.get("session_id") or self.session_id
        return (out.get("result") or "").strip()

    def _api_stream(self, text: str):
        import anthropic  # pip3 install anthropic

        client = anthropic.Anthropic()   # uses `ant auth login` or ANTHROPIC_API_KEY
        self.history.append({"role": "user", "content": text})
        pending = ""
        with client.beta.messages.stream(
            model=self.cfg["api_model"],
            max_tokens=2000,
            system=VOICE_STYLE + self.context(),
            messages=self.history,
            output_config={"effort": "low"},          # quick answers for voice
            betas=["server-side-fallback-2026-07-01"],
            fallbacks="default",
        ) as stream:
            for chunk in stream.text_stream:
                pending += chunk
                done, pending = take_sentences(pending)
                yield from done
            final = stream.get_final_message()
        if final.stop_reason == "refusal":
            self.history.pop()
            yield "Sorry, I can't help with that one."
            return
        if pending.strip():
            yield pending.strip()
        self.history.append({"role": "assistant", "content": final.content})

    def _api(self, text: str) -> str:
        import anthropic  # pip3 install anthropic

        client = anthropic.Anthropic()   # uses `ant auth login` or ANTHROPIC_API_KEY
        self.history.append({"role": "user", "content": text})
        resp = client.beta.messages.create(
            model=self.cfg["api_model"],
            max_tokens=2000,
            system=VOICE_STYLE + self.context(),
            messages=self.history,
            output_config={"effort": "low"},          # quick answers for voice
            betas=["server-side-fallback-2026-07-01"],
            fallbacks="default",                      # retried on another model if declined
        )
        if resp.stop_reason == "refusal":
            self.history.pop()
            return "Sorry, I can't help with that one."
        reply = "".join(b.text for b in resp.content if b.type == "text").strip()
        self.history.append({"role": "assistant", "content": resp.content})
        return reply


# ------------------------------------------------------------------ speech

_SENTENCE_END = re.compile(r"(?<=[.!?])\s+(?=[A-Z0-9\"'])")


def take_sentences(text: str, min_len: int = 24) -> tuple[list[str], str]:
    """Splits finished sentences off the front of streaming text. Short ones
    are kept together so the voice doesn't pause after every few words."""
    out, start = [], 0
    for m in _SENTENCE_END.finditer(text):
        if m.start() - start >= min_len:
            out.append(text[start:m.start()].strip())
            start = m.end()
    return out, text[start:]


def split_sentences(text: str) -> list[str]:
    done, rest = take_sentences(text)
    return done + ([rest.strip()] if rest.strip() else [])


def speakable(text: str) -> str:
    """Strip markdown that sounds silly when read aloud."""
    text = re.sub(r"```.*?```", " ", text, flags=re.S)
    text = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", text)     # [label](url) -> label
    text = re.sub(r"https?://\S+", "a link", text)
    text = re.sub(r"[*_`#>|]+", "", text)
    text = re.sub(r"^\s*[-•]\s+", "", text, flags=re.M)
    return re.sub(r"\s+", " ", text).strip()


def clean_wav(pcm: bytes) -> bytes:
    """Plain 44-byte-header WAV, 16 kHz mono 16-bit: what the keychain expects."""
    n = len(pcm)
    return (b"RIFF" + struct.pack("<I", 36 + n) + b"WAVEfmt " +
            struct.pack("<IHHIIHH", 16, 1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16) +
            b"data" + struct.pack("<I", n) + pcm)


def synthesize_pcm(cfg: dict, text: str) -> bytes:
    return synthesize(cfg, text)[44:]


def synthesize(cfg: dict, text: str) -> bytes:
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "reply.wav"
        if cfg["tts"] == "say":
            cmd = ["say", "-o", str(out), "--file-format=WAVE", f"--data-format=LEI16@{SAMPLE_RATE}"]
            if cfg.get("voice"):
                cmd += ["-v", cfg["voice"]]
            subprocess.run(cmd + [text], check=True, capture_output=True)
        else:
            subprocess.run(cfg["tts_cmd"].replace("{out}", shlex.quote(str(out))), shell=True,
                           input=text, text=True, check=True, capture_output=True)
        with wave.open(str(out), "rb") as w:
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (SAMPLE_RATE, 1, 2):
                raise RuntimeError("voice output must be 16 kHz mono 16-bit")
            return clean_wav(w.readframes(w.getnframes()))


def log_exchange(cfg: dict, question: str, answer: str) -> None:
    now = dt.datetime.now().astimezone()
    folder = Path(cfg["vault"]) / cfg["folder"] / "Conversations"
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / f"{now:%Y-%m-%d}.md"
    if not path.exists():
        path.write_text(f"---\ntype: puffs-conversation\ndate: {now:%Y-%m-%d}\n"
                        f"tags: [puffs, claude]\n---\n# Talks with Claude, {now:%A, %B} {now.day}\n",
                        encoding="utf-8")
    with open(path, "a", encoding="utf-8") as f:
        f.write(f"\n**{puffs_sync.fmt_time(now)}, you:** {question}\n\n**Claude:** {answer}\n")


# ------------------------------------------------------------------ Mac jobs

class Jobs:
    """Background jobs on the Mac that the keychain shows as "working".

    Start one with  puffs_bridge.py run -- <command>  (or POST /task).
    Jobs that never report back are dropped after job_timeout_minutes.
    """

    def __init__(self, timeout_s: float = 6 * 3600):
        self._jobs: dict[str, dict] = {}
        self._lock = threading.Lock()
        self.timeout_s = timeout_s

    def start(self, job_id: str, name: str) -> None:
        with self._lock:
            self._jobs[job_id] = {"name": name[:40], "started": time.time()}

    def done(self, job_id: str) -> None:
        with self._lock:
            self._jobs.pop(job_id, None)

    def running(self) -> list[dict]:
        now = time.time()
        with self._lock:
            for k in [k for k, j in self._jobs.items() if now - j["started"] > self.timeout_s]:
                del self._jobs[k]
            jobs = sorted(self._jobs.values(), key=lambda j: j["started"])
        return [{"name": j["name"], "seconds": int(now - j["started"])} for j in jobs]


def status_payload(jobs: Jobs, extras: dict | None = None) -> dict:
    """What GET /status returns to the keychain. The suggestion is filled in
    by a later feature; the firmware already understands it."""
    out = {"tasks": jobs.running(), "weather": None, "suggestion": None}
    out.update(extras or {})
    return out


def run_job(cfg: dict, name: str, command: list[str]) -> int:
    """Run a command on the Mac and show it on the keychain while it runs."""
    import urllib.request
    import uuid
    base = f"http://127.0.0.1:{cfg['bridge_port']}/task"
    job_id = uuid.uuid4().hex[:12]

    def report(state: str) -> None:
        body = json.dumps({"id": job_id, "name": name, "state": state}).encode()
        req = urllib.request.Request(base, data=body, method="POST",
                                     headers={"X-Puffs-Token": cfg["token"], "Content-Type": "application/json"})
        try:
            urllib.request.urlopen(req, timeout=3).read()
        except OSError:
            pass   # bridge not running: still run the job

    report("start")
    try:
        return subprocess.call(command)
    finally:
        report("done")


# ------------------------------------------------------------------ server

def make_handler(cfg: dict, brain: Brain, jobs: Jobs | None = None, weather: Weather | None = None):
    lock = threading.Lock()   # one question at a time
    jobs = jobs or Jobs()

    class Handler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"   # needed to stream the answer in chunks
        def log_message(self, *a):
            pass

        def _reply(self, code: int, body: bytes, ctype="text/plain", headers: dict | None = None):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            for k, v in (headers or {}).items():
                self.send_header(k, v)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def _authorized(self) -> bool:
            tok = cfg["token"]
            return len(tok) >= 16 and hmac.compare_digest(self.headers.get("X-Puffs-Token", ""), tok)

        def do_GET(self):
            if self.path != "/status":
                return self._reply(404, b"not found")
            if not self._authorized():
                return self._reply(401, b"bad token")
            extras = {"suggestion": device_text(todays_suggestion(cfg))}
            if weather:
                extras["weather"] = weather.for_device()
            self._reply(200, json.dumps(status_payload(jobs, extras)).encode(), "application/json")

        def do_POST(self):
            if self.path == "/task":
                return self._task()
            if self.path != "/ask":
                return self._reply(404, b"not found")
            if not self._authorized():
                return self._reply(401, b"bad token")
            body = self._read_body()
            if body is None:
                return self._reply(400, b"bad upload")
            with lock:
                self._answer(body)

        def _read_body(self) -> bytes | None:
            """The keychain streams the question while you hold BOOT (chunked
            upload); a plain Content-Length body works too."""
            limit = 64 * 1024 * 1024
            if "chunked" not in self.headers.get("Transfer-Encoding", "").lower():
                n = int(self.headers.get("Content-Length", 0))
                return self.rfile.read(n) if n <= limit else None
            out = bytearray()
            while True:
                line = self.rfile.readline(64)
                try:
                    size = int(line.split(b";")[0].strip(), 16)
                except ValueError:
                    return None
                if size == 0:
                    while self.rfile.readline(1024) not in (b"\r\n", b"\n", b""):
                        pass   # trailers
                    return bytes(out)
                if len(out) + size > limit:
                    return None
                out += self.rfile.read(size)
                self.rfile.readline(4)   # CRLF after each chunk

        def _chunk(self, data: bytes):
            if data:
                self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))
                self.wfile.flush()

        def _frame(self, kind: bytes, payload: bytes):
            """Reply stream for the keychain: [type][3-byte length][payload].
            T = what you asked (the echo), A = audio, S = text to show at the
            end, C = reserved for a yes/no question (not sent yet)."""
            for i in range(0, len(payload), 0xFFFFFF) if payload else []:
                part = payload[i:i + 0xFFFFFF]
                self._chunk(kind + len(part).to_bytes(3, "little") + part)

        def _answer(self, body: bytes):
            """Transcribe, then stream the spoken answer a sentence at a time.
            The headers go out as soon as the question is transcribed, carrying
            what was heard, so the keychain can show it while Claude thinks."""
            t0 = time.time()
            try:
                with tempfile.NamedTemporaryFile(suffix=".wav") as f:
                    f.write(body)
                    f.flush()
                    question = puffs_sync.transcribe(cfg, Path(f.name))
            except Exception as e:  # keep serving; tell the keychain it failed
                log(f"error: {e}")
                return self._reply(500, str(e).encode()[:200])
            log(f"you: {question}  ({time.time() - t0:.1f}s to transcribe)")

            self.send_response(200)
            self.send_header("Content-Type", "application/x-puffs-frames")
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True
            if question:
                # the echo: what the Mac heard, on screen before Claude answers
                self._frame(b"T", echo_line(question).encode())

            spoken, first = [], True
            try:
                parts = brain.ask_stream(question) if question else iter(["Sorry, I didn't catch that."])
                for sentence in parts:
                    sentence = speakable(sentence)
                    if not sentence:
                        continue
                    spoken.append(sentence)
                    self._frame(b"A", synthesize_pcm(cfg, sentence))
                    if first:
                        log(f"first audio after {time.time() - t0:.1f}s")
                        first = False
                if not spoken:
                    spoken.append("Hmm, I don't have an answer.")
                    self._frame(b"A", synthesize_pcm(cfg, spoken[0]))
            except Exception as e:
                log(f"error: {e}")
                try:
                    self._frame(b"A", synthesize_pcm(cfg, "Sorry, something went wrong on the Mac."))
                except Exception:
                    pass
            if weather and question and WEATHER_WORDS.search(question):
                w = weather.for_device()
                if w:
                    self._frame(b"S", w["text"].encode())   # shown after the answer
            answer = " ".join(spoken)
            log(f"claude: {answer}  ({time.time() - t0:.1f}s)")
            if question:
                log_exchange(cfg, question, answer)
            try:
                self.wfile.write(b"0\r\n\r\n")
            except OSError:
                pass

        def _task(self):
            if not self._authorized():
                return self._reply(401, b"bad token")
            try:
                n = int(self.headers.get("Content-Length", 0))
                if n > 4096:
                    raise ValueError("too big")
                msg = json.loads(self.rfile.read(n))
                job_id, state = str(msg["id"])[:40], msg["state"]
            except (ValueError, KeyError, TypeError):
                return self._reply(400, b"expected {id, name, state}")
            if state == "start":
                jobs.start(job_id, str(msg.get("name") or "working"))
            elif state == "done":
                jobs.done(job_id)
            else:
                return self._reply(400, b"state must be start or done")
            self._reply(200, b"ok")

    return Handler


def main(argv=None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    if argv[:1] == ["run"]:
        return run_main(argv[1:])
    p = argparse.ArgumentParser(description="Talk to Claude through the Puffs keychain.")
    p.add_argument("--config", default=str(puffs_sync.CONFIG_PATH))
    p.add_argument("--brain", choices=["claude-code", "api", "command"])
    p.add_argument("--port", type=int, dest="bridge_port")
    args = p.parse_args(argv)

    cfg = dict(BRIDGE_DEFAULTS)
    cfg.update(puffs_sync.load_config(argparse.Namespace(config=args.config)))
    path = Path(args.config).expanduser()
    if path.exists():
        cfg.update({k: v for k, v in json.loads(path.read_text()).items() if k in BRIDGE_DEFAULTS})
    for k in ("brain", "bridge_port"):
        if getattr(args, k):
            cfg[k] = getattr(args, k)

    problems = puffs_sync.check_setup(cfg)
    if cfg["brain"] == "api":
        try:
            import anthropic  # noqa: F401
        except ImportError:
            problems.append("Claude API library missing: run  pip3 install anthropic")
    if cfg["brain"] == "claude-code" and not shutil.which(cfg["claude_bin"]):
        problems.append("Claude Code not found: install it from https://claude.com/claude-code")
    if cfg["tts"] == "say" and not shutil.which("say"):
        problems.append("macOS 'say' not found (set tts to \"command\" on other systems)")
    Path(cfg["vault"]).mkdir(parents=True, exist_ok=True)   # plain folder is fine; Obsidian optional
    if problems:
        for pr in problems:
            log("setup: " + pr)
        return 2

    weather = Weather(cfg)
    if cfg["weather_cmd"].startswith("shortcuts ") and not shutil.which("shortcuts"):
        log("weather: the 'shortcuts' command needs macOS 12 or later; weather is off")
        cfg["weather_cmd"] = ""
    elif cfg["weather_cmd"]:
        w = weather.refresh()
        log("weather: " + (w["spoken"] if w else "no answer from the \"Puffs Weather\" Shortcut yet (see README)"))
    srv = http.server.ThreadingHTTPServer(("0.0.0.0", cfg["bridge_port"]),
                                          make_handler(cfg, Brain(cfg, weather.for_claude), Jobs(), weather))
    log(f"bridge listening on port {cfg['bridge_port']}, brain = {cfg['brain']}, vault = {cfg['vault']}")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


def run_main(argv: list[str]) -> int:
    """puffs_bridge.py run [--name NAME] -- command args..."""
    p = argparse.ArgumentParser(prog="puffs_bridge.py run",
                                description="Run a command and show it as 'working' on the keychain.")
    p.add_argument("--config", default=str(puffs_sync.CONFIG_PATH))
    p.add_argument("--name", help="short label for the keychain (default: the command name)")
    p.add_argument("command", nargs=argparse.REMAINDER)
    args = p.parse_args(argv)
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if not command:
        p.error("give a command after --")
    cfg = dict(BRIDGE_DEFAULTS)
    cfg.update(puffs_sync.load_config(argparse.Namespace(config=args.config)))
    path = Path(args.config).expanduser()
    if path.exists():
        cfg.update({k: v for k, v in json.loads(path.read_text()).items() if k in BRIDGE_DEFAULTS})
    return run_job(cfg, args.name or Path(command[0]).name, command)


if __name__ == "__main__":
    sys.exit(main())
