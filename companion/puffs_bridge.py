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


# ---------------------------------------------------------------- brains

class Brain:
    """Remembers the conversation for `memory_minutes`, then starts fresh."""

    def __init__(self, cfg: dict):
        self.cfg = cfg
        self.last = 0.0
        self.session_id = None          # claude-code
        self.history: list[dict] = []   # api

    def _fresh(self) -> bool:
        return time.time() - self.last > self.cfg["memory_minutes"] * 60

    def ask(self, text: str) -> str:
        if self._fresh():
            self.session_id, self.history = None, []
        self.last = time.time()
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
               "--append-system-prompt", VOICE_STYLE + FILES_STYLE]
        if self.session_id:
            cmd += ["--resume", self.session_id]
        r = subprocess.run(cmd, cwd=self.cfg["vault"], capture_output=True, text=True, timeout=300)
        if r.returncode != 0:
            log(f"claude failed: {r.stderr.strip()[-300:]}")
            return "Sorry, Claude Code ran into a problem on the Mac."
        out = json.loads(r.stdout)
        self.session_id = out.get("session_id") or self.session_id
        return (out.get("result") or "").strip()

    def _api(self, text: str) -> str:
        import anthropic  # pip3 install anthropic

        client = anthropic.Anthropic()   # uses `ant auth login` or ANTHROPIC_API_KEY
        self.history.append({"role": "user", "content": text})
        resp = client.beta.messages.create(
            model=self.cfg["api_model"],
            max_tokens=2000,
            system=VOICE_STYLE,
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


# ------------------------------------------------------------------ server

def make_handler(cfg: dict, brain: Brain):
    lock = threading.Lock()   # one question at a time

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def _reply(self, code: int, body: bytes, ctype="text/plain"):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            if self.path != "/ask":
                return self._reply(404, b"not found")
            if self.headers.get("X-Puffs-Token") != cfg["token"]:
                return self._reply(401, b"bad token")
            body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
            with lock:
                t0 = time.time()
                try:
                    with tempfile.NamedTemporaryFile(suffix=".wav") as f:
                        f.write(body)
                        f.flush()
                        question = puffs_sync.transcribe(cfg, Path(f.name))
                    if not question:
                        answer = "Sorry, I didn't catch that."
                    else:
                        log(f"you: {question}")
                        answer = brain.ask(question) or "Hmm, I don't have an answer."
                        log_exchange(cfg, question, answer)
                    log(f"claude: {answer}  ({time.time() - t0:.1f}s)")
                    audio = synthesize(cfg, speakable(answer))
                except Exception as e:  # keep serving; tell the keychain it failed
                    log(f"error: {e}")
                    return self._reply(500, str(e).encode()[:200])
            self._reply(200, audio, "audio/wav")

    return Handler


def main(argv=None) -> int:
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

    srv = http.server.ThreadingHTTPServer(("0.0.0.0", cfg["bridge_port"]), make_handler(cfg, Brain(cfg)))
    log(f"bridge listening on port {cfg['bridge_port']}, brain = {cfg['brain']}, vault = {cfg['vault']}")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
