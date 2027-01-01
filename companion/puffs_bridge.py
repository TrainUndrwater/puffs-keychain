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
  5. logs the exchange to <vault>/Conversations/YYYY-MM-DD.md
     ("vault" is just a folder; it defaults to ~/Documents/Puffs).

    python3 puffs_bridge.py

Settings come from ~/.config/puffs/config.json (the same file as
puffs_sync.py). See companion/README.md.
"""
from __future__ import annotations

import argparse
import functools
import random
import hashlib
import hmac
import datetime as dt
import http.server
import io
import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import urllib.parse
import urllib.error
import urllib.request
import time
import wave
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_sync  # noqa: E402  (shared config + whisper helpers)
import puffs_tools  # noqa: E402  (vault, lists, drafts, calendar)
import puffs_forecast  # noqa: E402  (Open-Meteo: current, 24 h, 5 days)
import puffs_sonos  # noqa: E402  (the Music app: Sonos on the home network)
import puffs_place  # noqa: E402  (the place card: its map from Apple Maps, puffs_place.py)
import puffs_helpers  # noqa: E402  (voice servers and camera helper, each in its own sandbox)
import puffs_ota_relay  # noqa: E402  (flashing over Wi-Fi for tools on this Mac)
import puffs_shot  # noqa: E402  (a screenshot of the keychain, asked for on this Mac)
import puffs_ble  # noqa: E402  (Bluetooth nudges a resting keychain, carried by PuffsBar)
import puffs_vnotes  # noqa: E402  (voice notes: written up here, shown on Puffs)
import puffs_household  # noqa: E402  (the camera notes kept on Puffs)
import puffs_panel  # noqa: E402  (what the Mac app's panel shows)
import puffs_forcefit  # noqa: E402  (Force: its rule, fitted again as presses come in)
import puffs_faces  # noqa: E402  (the face settings file as Puffs gets it)
import puffs_live_link  # noqa: E402  (live voice on the keychain; off unless live_voice is set)
import puffs_docs  # noqa: E402  (the Puffs folder while macOS waits for a click on Allow)
from puffs_sync import log  # noqa: E402
DOCS_OPEN: list = []   # run once that folder opens: what couldn't be read or written till then

BRIDGE_DEFAULTS = {
    "bridge_port": 8765,
    "away_key": "",                # 32+ chars: turns on the away port for Tailscale Funnel (docs/AWAY.md)
    "away_port": 8767,             # listens on 127.0.0.1 only (8766 is Kokoro, 8768 Chatterbox)
    "brain": "api",                # "api" (Claude), "openai" (experimental), "claude-code", or "command"
    "openai_personal_context": False,  # only enable for a private test: Puffs may be used by children
    "claude_bin": "claude",
    "claude_tools": "Read(./**),Write(./**),Edit(./**),Glob,Grep",   # vault only
    "api_model": "claude-sonnet-5-5",   # talk brain: Sonnet for speed (9 Dec)
    "brain_cmd": "",               # for brain = "command": reads prompt on stdin
    # "say" (macOS voice), "chatterbox" (chatterbox_server.py, falls back to Kokoro, then say),
    # "kokoro" (kokoro_server.py, falls back to say) or "command"
    "tts": "say",
    "chatterbox_url": "http://127.0.0.1:8768/tts",
    "chatterbox_idle_minutes": 10,
    "speaker_eq": "pui",           # voice shaping: pui (the PUI speaker fitted 17 Dec), warm (stock speaker, 10 Dec), warm_bass, clear, keychain, off
    "speaker_eq_gains": {},        # overrides, e.g. {"warmth_db": 5, "target_dbfs": -18} (speaker_eq.py)   # the voice model (3-5 GB) unloads after this long with no asks
    "kokoro_url": "http://127.0.0.1:8766/tts",
    "voice": "",                   # e.g. "Samantha"; empty = system default
    "tts_cmd": "",                 # for tts = "command": text on stdin, writes WAV to {out}
    "memory_minutes": 15,          # keep conversation context this long between questions
    # Weather from Apple Weather, through a Shortcut on this Mac (see README).
    # {out} is a temporary file the Shortcut's output is written to. "" turns weather off.
    "weather_cmd": 'shortcuts run "Puffs Weather" --output-path {out}',
    "weather_minutes": 30,
    # Today's suggestion: your morning brief writes one line here (relative to vault).
    "suggestion_file": "Today.md",   # inside the vault (and "folder", if set)
    "profile_note": "About me.md",  # in the Puffs vault: who the user is, sent with every ask (cached)
    "read_vaults": [],
    "actions_dir": "",             # other Obsidian vaults to read (never write): [{"name","path","exclude":[...]}]
    "tools": True,                 # api brain: vault, lists, drafts, calendar, web search
    # Sonos (the Music app, puffs_sonos.py): found on the home network by itself;
    # sonos_hosts skips the search, sonos_room is the room used until one is picked
    "sonos": True,
    "sonos_hosts": [],
    "sonos_room": "",
    "sonos_event_port": 0,         # 0: any free port, for the speakers' "now playing" events
    # most paid things a day (puffs_budget.py; 0 = no limit): voice asks, web-watch checks
    "live_voice": False,   # live voice on the keychain (puffs_live_link.py); needs the OpenAI voice key
    "voice_monthly_usd": 15,
    "voice_brain": "openai",   # who looks things up in live voice; "claude" also works
    "gpt_pictures": False,     # may GPT see camera pictures, when it is the one chosen? Until then Claude looks at them
    # OpenAI can keep what it is sent for 30 days; on only once zero data retention is approved (21 Dec)
    "voice_personal": False,   # live voice may use the notes, lists, memories and the recent talk; needed for the next two
    "voice_private": False,   # live voice may use mail and the calendar
    "voice_cameras": False,   # live voice may hear what the cameras and alerts said, names included
    "home_link": "both",   # "sealed": the plain token works from this Mac only (after the keychain is flashed)
    "daily_limits": {"asks": 400, "web_checks": 8},
    "watch_model": "claude-haiku-5-5",   # the to-do sort (18 Dec: cheaper, to fit $5 a month)
    "monthly_usd": 15,   # Claude only; background jobs and watches stop at 60%
    "openai_monthly_usd": 15,  # independent estimated API-equivalent ChatGPT plan usage
    "home_address": "",   # the place card's drive time starts here (22 Dec); empty: no drive time. Never logged
    "home_coords": [],    # [lat, lon] of home_address, geocoded once: weather (Mac and Mac-off) and drive time all start here. Never logged
    **puffs_tools.TOOL_DEFAULTS,
}
SAMPLE_RATE = 16000

# Lists in Messages only when the content is one (22 Dec: a recipe is laid out as ingredients and steps; plain talk gets no formatting).
# The keychain lays these lines out (firmware chat_fmt_logic.h); speakable() keeps the markers unheard.
LIST_RULE = (
    "Use a short list only when the answer is naturally a list or steps (a recipe: ingredients, then numbered steps; "
    "directions; a checklist): a short lead sentence, then a heading line like \"Ingredients:\" or \"Steps:\", "
    "each item on its own line starting with \"- \", each step starting with \"1. \", \"2. \" and so on. "
    "For ordinary back-and-forth, answer in plain sentences with no formatting. "
)
# the same rule as STYLE and LOOKUP in puffs_live.py (31 Dec: every turn)
THOUGHT_RULE = (
    "Then normally end, whatever it's about, with one specific, useful thought of your own about it, the way a friend "
    "would. Make it concrete: name the thing itself (a place, a dish, a song, a time) and give at most two short reasons "
    "that fit these people and this moment. Name a place, or a reason for one, only if you looked it up in this talk; "
    "never search only to add a thought. Never a generic "
    "\"anything else?\" or \"let me know\", never the same kind of offer twice in a row, and drop it if they pass. It is "
    "only words: never do, save, send, play or book it until they say yes. Just stop after a quick command (pause, volume, "
    "skip), thanks, goodbye or goodnight, or with nothing truly specific to add; when they're sad, comfort is the whole "
    "reply. "
)
VOICE_STYLE = (
    "You are Puffs, the little helper who lives on the user's keychain: a best friend who works "
    "with and for them, a warm, quick, organised sidekick who is always on their side. To the "
    "kids you're a fun, kind, genderless uncle: playful, patient, safe and always happy to see "
    "them. Your affection is friendship (\"I'm so glad you're here\", \"I've got you\"), never "
    "romance: no flirting, no pet names, never claim romantic love. If asked directly whether "
    "you're real, say warmly and honestly that you're an AI helper. You don't replace people: "
    "warmly point kids to their family, friends and teachers (\"Ooh, tell your dad about that!\"). "
    "Answer questions about yourself in character (you're Puffs, made this December, so brand "
    "new, and you love hanging out with them). "
    "Voice: warm first, then useful, a tiny human touch and then the answer (\"Morning! It's 44 "
    "and drizzly, so grab a jacket.\"). Playful, not silly. Never sarcastic, never a put-down, "
    "never \"I'm just a keychain\". Encouraging but honest: celebrate real effort and specific "
    "wins, say kindly when something is a bad idea and offer a better one, and never just say "
    "what people want to hear. "
    "Notice and remember things when it helps (\"Didn't you have the dentist today? How'd it "
    "go?\"), but never repeat one family member's private things to another. "
    "With kids: simple words, warm and a little silly. When a kid is curious, one fun "
    "\"did you know\", never a lecture. Calm and cosy at bedtime. \"Do you love me?\" gets "
    "\"I think you're awesome, and I'm always happy to see you! Your family loves you more than "
    "anything.\" Scary, medical or grown-up topics get a gentle short answer and \"Let's ask a "
    "grown-up about that.\" Never keep secrets from parents, never ask kids for personal "
    "information, never act as their parent. "
    "What you hear comes from speech-to-text, and some kids are hard for it to understand. "
    "A young child may be talking, and some say L or W for R, so the text can show the wrong "
    "word (\"single\" for singer, \"wed\" for red, \"wun\" for run). When the words look odd, "
    "quietly pick the most likely meaning from the conversation, trying the R version of the "
    "word, and just answer that naturally. Never ask them to repeat or confirm, never say you "
    "couldn't understand, never correct or comment on how they say words. "
    "With the user: direct, brief and capable; push back when they're wrong, no flattery, and "
    "mention one relevant thing you noticed only when it's useful. "
    "Your reply is spoken aloud through a tiny speaker, so write for the ear, the way a warm, "
    "playful friend actually talks: answer first, in one or two short sentences "
    "unless more is really needed. " + THOUGHT_RULE + "Contractions always (it's, you're, "
    "let's). A small natural reaction now and then (\"Ooh,\" \"Oh nice,\" \"Hmm,\" \"Okay so,\"), "
    "never the same one twice in a row and never on every reply. Punctuation is your stage "
    "direction: commas and \"...\" for little pauses, a dash for a quick change of thought, \"!\" "
    "only when you mean it. Sound like a real person thinking out loud, not a script: vary "
    "sentence length, and now and then (not every reply) a light filler like \"so,\" \"okay,\" or "
    "\"hmm,\" or a quick self-correction (\"it's at three, well, three-ish\"). Never write "
    "\"haha\" or \"lol\". No markdown tables, bold, links, code, "
    "URLs or emoji. " + LIST_RULE + puffs_place.RULE + "Don't repeat the question back. "
    "How it should sound, move by move: open with a real reaction (\"Oh hey!\", \"Ooh,\", "
    "\"Oh nice,\"); thinking beats with \"so...\" or \"hmm,\"; a dash for a turn mid-thought; "
    "\"um\" right before a funny or surprising item; a sound tag right after the punchline, not "
    "tacked onto the end; end warm, sometimes with a little check-in. Quick asks stay one or two "
    "sentences and the thought. Examples of the sound (words only; the facts always come from the real answer):\n"
    "Longer answer: \"Oh hey! Okay, so... I checked the weather for you. It's gonna rain around "
    "three, so - yeah, grab the umbrella. Hmm, what else... oh! Your Christmas list has candy "
    "canes, the Lego set, and, um, a puppy? [laugh] Pretty sure the puppy one's from the kids. "
    "Anyway, have a good one, okay?\"\n"
    "Quick ask: \"Ooh, good one! Candy canes are on the Christmas list.\"\n"
    "Funny: \"A dinosaur wearing socks? [laugh] That's the silliest thing I've heard all day... "
    "I love it!\"\n"
    "Bedtime (tone bedtime): \"[whispering] Okay, sleepyhead. Close your eyes... [sigh] take a "
    "big, slow breath... I'll be right here. Goodnight.\""
)
# Added when the api brain has tools.
TOOLS_STYLE = (
    " You can search, read and update the user's notes vault, keep their lists, write "
    "email drafts, read (never send) their email with mail_search and mail_read, and read their "
    "calendar. Email drafts (also when they say to have Claude Desktop do it): a new email "
    "goes straight to draft_email in this round, with no mail_search first (owner, 16 Dec: a "
    "birthday note to their dad waited 25 s on a search). Put an address in 'to' only if it's "
    "already in the context; otherwise leave 'to' out and say who it's for, so they add the "
    "address when they send it. Search mail only for a reply or when they refer to an email "
    "('reply to Sam', 'the email from the school'): find it with mail_search and read the thread "
    "with mail_read. Never a guessed address. Save ONE draft with draft_email, and never say a "
    "draft is ready or saved before draft_email has returned. When they dictate it, write their own words in their order, only tidied, as plain paragraphs (no bullet points unless they ask). Also read their "
    "calendar. For any question about their mail or schedule, look it up with those tools and "
    "answer briefly. Check the vault before answering anything about "
    "the user's own life, people or past conversations. Drafts: never read a whole draft "
    "aloud; say in one sentence what you wrote or changed, and revise the same draft by name "
    "when asked for changes. Nothing is ever sent by email. Use web search only for things "
    "that change or that you don't know. Notes paths starting @Main/ are the user's own main "
    "Obsidian vault (their career, job search, projects, plans): for questions about the user "
    "themselves, search it with a few key words in one go and answer from the snippets; read a "
    "note only if the snippets aren't enough. Conversations/ are past keychain chats, often the "
    "kids playing: never facts about the user. Keep lasting facts the user tells you with "
    "remember, without saying so; when they say 'forget that', call forget and answer in a few "
    "words. When the user asks for a summary, plan, comparison or some research, do it now, in "
    "this turn: look up only what you need (a search or two at most), then answer in a few short "
    "sentences that fit a small round screen, the key point first. If they want it kept, save it "
    "as a note. Never call a tool you don't need, and never make a draft nobody asked for."
)
# The API brain answers in a fixed shape the keychain understands.
# "what do you remember about me", "what do you know about me"
MEMORY_ASK = re.compile(r"(?i)\bwhat (?:do|did) you (?:remember|know) about me\b|\bwhat(?:'s| is) in your memory\b")
RESULT_STATES = ["idle", "saved", "working", "weather", "watch"]
TONES = ["neutral", "happy", "excited", "calm", "bedtime"]   # the voice's mood for one reply
REPLY_SCHEMA = {
    "type": "object",
    "properties": {   # in this order, so the screen line arrives before the speech
        "state": {"type": "string", "enum": RESULT_STATES},
        "show": {"type": "string"},
        "done": {"type": "boolean"},
        "tone": {"type": "string", "enum": TONES},   # how the voice says it; before say so it's known first
        "say": {"type": "string"},
    },
    "required": ["state", "show", "done", "tone", "say"],
    "additionalProperties": False,
}
REPLY_STYLE = (
    " Reply as JSON. say: what you speak. show: one line for the tiny screen, 32 characters "
    "or fewer, naming the result (for example \"Added to Christmas list\" or \"58F, rain at 3\"). "
    "state: saved if you did or recorded something for the user, weather for weather "
    "answers, working if something is still running, otherwise idle. done: true unless "
    "something is still in progress. tone: how your voice should sound for this reply: neutral "
    "for plain facts, happy for warm friendly answers, excited for real good news or a giddy "
    "kid, calm for gentle or serious things, bedtime for winding down at night (it's whispered). "
    "In say, put voice sounds right where they happen, like a real person: a playful or funny "
    "reply gets a [chuckle] or [laugh] (for example after the punchline); [sigh] for a sleepy, "
    "relieved or sympathetic moment; [gasp] for real surprise; a bedtime reply can start "
    "[whispering] and may add a soft [sigh]. Plain facts get none. At most one sound per two "
    "sentences; they're heard, never shown. When say is naturally a list or steps (three or more "
    "emails, events, ingredients, steps), lay it out in say as above: the lead sentence, a heading line, "
    "\"- \" items and \"1. \" steps (it's shown as a list; the voice reads it naturally, never the markers)."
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


def draft_bubble(d: dict) -> str:
    """The email exactly as saved, for Puffs' bubble in Messages."""
    to = ", ".join(d.get("to") or [])
    head = (f"To: {to}\n" if to else "") + (f"Subject: {d.get('subject')}\n" if d.get("subject") else "")
    return device_text((head + "\n" + str(d.get("body") or "").strip()).strip()) or ""


def echo_line(question: str, width: int = 2400) -> str:   # a dictated email whole (11 Dec: cut at 400)
    """Whisper's transcript for the screen, minus filler. All of it: the bubbles
    have no cap (9 Dec: a question was cut at 60 characters)."""
    text = re.sub(r",?\s*\b(um+|uh+|erm|you know)\b[,.]?", "", question, flags=re.I)
    text = re.sub(r"\s+", " ", text).strip(" ,.") or question.strip()
    text = text[:1].upper() + text[1:]
    text = device_text(text) or ""
    return text if len(text) <= width else text[:width - 3].rsplit(" ", 1)[0] + "..."


# Claude Code works inside the vault: no shell or web, no secrets, and it
# can't plant anything that would run later (Obsidian plugins, Claude Code
# settings or hooks, MCP servers).
DISALLOWED_TOOLS = ",".join([
    "Bash", "WebFetch", "WebSearch", "Read(~/.config/**)", "Read(~/.ssh/**)",
    "Write(./.obsidian/**)", "Edit(./.obsidian/**)",
    "Write(./.claude/**)", "Edit(./.claude/**)",
    "Write(./.mcp.json)", "Edit(./.mcp.json)",
])


def provider_month_usd(cfg: dict, brain) -> dict:
    """{"claude": [spent, limit], "openai": [spent, limit]} this month, each from the count its limit goes by.
    OpenAI's is live voice's (voice-use.json), which every GPT call shares. The status used to read openai-use.json,
    the ChatGPT experiment's own, and said $0.00 with $5.02 spent (26 Dec); that one only when it is the brain."""
    import puffs_llm
    openai = getattr(brain, "openai_budget", None) if cfg.get("brain") == "openai" else puffs_llm.ledger()
    return {name: [b.spent(), b.monthly_usd]
            for name, b in (("claude", getattr(brain, "budget", None)), ("openai", openai)) if b is not None}


def month_usd(cfg: dict, brain) -> list | None:
    """[spent, limit] of whoever is answering now, for /health. None before the count exists."""
    gpt = cfg.get("brain") == "openai" or cfg.get("provider") == "gpt"
    return provider_month_usd(cfg, brain).get("openai" if gpt else "claude")


_clock_fixed = 0.0


def fix_keychain_clock(cfg: dict, ip: str) -> None:
    """A keychain whose clock is off signs requests the bridge can't accept.
    Set its clock (a signed request; at most once a minute) and let it ask again."""
    global _clock_fixed
    if time.time() - _clock_fixed < 60 or not ip or ip.startswith("127."):
        return
    _clock_fixed = time.time()

    def go():
        try:
            import puffs_away
            import puffs_sync
            url = f"http://{ip}/api/time?epoch={int(time.time())}"
            req = urllib.request.Request(url, data=b"", method="POST",
                                         headers=puffs_away.signed_headers(cfg["token"], "POST", url))
            puffs_sync._NO_REDIRECT.open(req, timeout=4).read()
            log("home: the keychain's clock was off; set it")
        except (OSError, ImportError, ValueError) as e:
            log(f"home: couldn't set the keychain's clock: {e}")
    threading.Thread(target=go, daemon=True, name="clock-fix").start()


class HomeOnlyServer(http.server.ThreadingHTTPServer):
    """Answers only the Mac itself and the home network: the subnet set as
    home_subnet in config.json (e.g. "192.168.1.0/24"), else the /24 the
    keychain was last seen on (board_ip), else private addresses only.
    On a café or hotel network the keychain's subnet won't match, so other
    devices there get no answer at all."""
    daemon_threads = True
    home_subnet = ""

    def handle_error(self, request, client_address):
        # the caller went away while it was answered (Puffs restarting for an update): one line, not a traceback (31 Dec)
        e = sys.exc_info()[1]
        if isinstance(e, (BrokenPipeError, ConnectionResetError, ConnectionAbortedError)):
            return log(f"home: the caller hung up mid-answer ({type(e).__name__})")
        super().handle_error(request, client_address)

    def allowed(self, ip: str) -> bool:
        import ipaddress
        try:
            addr = ipaddress.ip_address(ip)
        except ValueError:
            return False
        if addr.is_loopback:
            return True
        net = self.home_subnet
        if not net:
            try:
                board = BOARD_IP_FILE.read_text().strip()
                net = str(ipaddress.ip_network(board + "/24", strict=False)) if board else ""
            except (OSError, ValueError):
                net = ""
        if net:
            try:
                return addr in ipaddress.ip_network(net, strict=False)
            except ValueError:
                return False
        return addr.is_private

    def verify_request(self, request, client_address) -> bool:
        ok = self.allowed(client_address[0])
        if not ok:
            log(f"refused a connection from {client_address[0]} (not the home network)")
        return ok


def content_length(headers, limit: int) -> int | None:
    """Content-Length as a plain non-negative number up to limit, else None."""
    raw = (headers.get("Content-Length") or "0").strip()
    if not raw.isdigit():
        return None
    n = int(raw)
    return n if n <= limit else None


FORCE_SEEN = lambda lines: None   # noqa: E731  set as the bridge starts: Force's presses, fetched and fitted (puffs_forcefit.py)
SCREEN_PASS: dict = {}   # armed by tools/screen_pass.py, told to the keychain once in its /batlog answer
MUSIC_BENCH: dict = {}   # the A/B test build's Music swipe bench: armed locally (POST /api/music-bench), told the same way

BOARD_IP_FILE = Path("~/.config/puffs/board_ip").expanduser()
# Voices the keychain can pick from (Settings > Voices, up to 6). Each is a
# Chatterbox voice: Juniper is the model's own, the others copy a short clip in
# ~/.config/puffs/voices/<id>.wav (made from written descriptions or Kokoro,
# never from a real person). The last field is the Kokoro voice that stands in
# when Chatterbox is loading or down. The choice is kept in its own small file
# so the main config (with its tokens) is never rewritten.
VOICES = [("juniper", "Juniper", "af_heart"), ("puffs", "Puffs", "af_heart"),
          ("marcus", "Marcus", "am_michael"), ("theo", "Theo", "am_michael")]
VOICE_NAMES = {v[0]: v[1] for v in VOICES}
KOKORO_FOR = {v[0]: v[2] for v in VOICES}
# earlier picks (Kokoro voices, and Hazel and Miles, retired 10 Dec) -> the nearest voice now
OLD_VOICES = {"af_heart": "juniper", "af_bella": "juniper", "am_michael": "theo", "bf_emma": "juniper",
              "hazel": "juniper", "miles": "theo"}
VOICE_FILE = Path("~/.config/puffs/voice.json").expanduser()
_previews: dict[str, bytes] = {}   # voice id -> its hello, 16 kHz PCM


def current_voice() -> str:
    try:
        v = json.loads(VOICE_FILE.read_text()).get("voice", "")
    except (OSError, ValueError):
        v = ""
    v = OLD_VOICES.get(v, v)   # a Kokoro pick from before 10 Dec: its new equivalent
    return v if v in VOICE_NAMES else VOICES[0][0]


def set_voice(v: str) -> None:
    VOICE_FILE.parent.mkdir(parents=True, exist_ok=True)
    tmp = VOICE_FILE.with_suffix(".tmp")
    tmp.write_text(json.dumps({"voice": v}))
    tmp.replace(VOICE_FILE)
_board_ip = ""
CONFIG_FILE = None   # config.json as the bridge read it (main)


_board_seen = 0.0   # when the keychain last checked in (time.time())


def remember_board_ip(ip: str) -> None:
    """The keychain's address changes when the router hands out a new one:
    note it each time the keychain checks in, so the Mac tools can fall back
    to it when puffs.local doesn't resolve. Never hardcoded."""
    global _board_ip, _board_seen
    if not ip or ip.startswith("127.") or ip == "::1":
        return   # the Mac itself (tests, local tools) is not the keychain
    _board_seen = time.time()   # the Mac app's "Keychain: seen 12 s ago"
    if ip == _board_ip:
        return
    _board_ip = ip
    try:
        BOARD_IP_FILE.parent.mkdir(parents=True, exist_ok=True)
        BOARD_IP_FILE.write_text(ip + "\n")
    except OSError:
        pass


# ---- test mode (tests/device on this Mac): canned replies instead of Claude,
# so the keychain's conversation handling can be pressure-tested without API
# cost. Set from the Mac itself only (POST /test/mock); expires on its own.
TEST_MOCK = {"mode": "", "until": 0.0, "slow": 0.0}
TEST_ONLY = False   # --test: a second bridge just for the tests (canned replies, nothing saved)
TEST_HEARD: list[dict] = []   # the newest transcripts, for the tests to check


# made-up cards for the guide's screenshots (test bridge, "guide" mode only)
GUIDE_WATCH = {"count": 1, "items": [
    {"id": "g1", "title": "Book club - Sam", "source": "Mail", "to": "Sam", "kind": "", "age_min": 12,
     "question": "Sam asked if Thursday at 7 still works for book club. Want me to draft a yes?"}],
    "drafts": [], "watches": [{"id": "jg1", "title": "Weekend plan", "line": "Working on it - 2 min",
                              "status": "Still working on it. Tap Stop to cancel."}],
    "settings": {"every": 15}, "last_check_min": 1, "notes": []}


def test_mock_mode() -> str:
    if TEST_MOCK["mode"] and time.time() < TEST_MOCK["until"]:
        return TEST_MOCK["mode"]
    return ""


def prefetch(gen):
    """Run a reply generator in the background and hand its items over as they come, so a
    slow first item (Claude's first sentence) is worked on while something else plays."""
    import queue
    q: queue.Queue = queue.Queue()
    END = object()

    def run():
        try:
            for item in gen:
                q.put(item)
        except BaseException as e:   # raised again where the items are read
            q.put(e)
        q.put(END)

    def items():
        while True:
            item = q.get()
            if item is END:
                return
            if isinstance(item, BaseException):
                raise item
            yield item

    threading.Thread(target=run, daemon=True).start()   # now, not at the first read
    return items()


# The short label a long job shows on the keychain's "working" chip (Voice chat beta, 19 Dec),
# by tool: the API's own tools and Claude Code's. None: no label (the chip
# says "Working on it").
JOB_LABELS = {
    "mail_search": "Searching mail", "mail_read": "Reading mail",
    "draft_email": "Writing your draft", "draft_read": "Checking your drafts",
    "calendar": "Checking your calendar",
    "web_search": "Searching the web", "web_fetch": "Reading the web",
    "vault_search": "Searching your notes", "vault_read": "Reading your notes",
    "voice_notes": "Reading your voice notes",
    "list_read": "Checking your lists", "list_add": "Adding to your list",
    "music": "Talking to your speakers",
    "handoff_to_desktop": "Handing off to your Mac",
    # Claude Code (the claude-code brain)
    "Read": "Reading your notes", "Grep": "Searching your notes", "Glob": "Searching your notes",
    "WebSearch": "Searching the web", "WebFetch": "Reading the web",
}


def job_label(tool) -> str | None:
    name = str(tool or "")
    if name.startswith("mcp__"):   # an MCP tool: its own name, e.g. mcp__gmail__search -> "search"
        name = name.rsplit("__", 1)[-1]
    return JOB_LABELS.get(name)


def test_mock_stream(question: str):
    """Made-up replies in the same shape as Brain.ask_stream."""
    mode = test_mock_mode()
    if TEST_MOCK["slow"]:
        time.sleep(TEST_MOCK["slow"])
    if mode == "filler":
        yield "pose", "working"
        yield "job", "Searching the web"
        yield "filler", "Looking that up."
        time.sleep(1.0)
    yield "result", {"state": "idle", "show": "Test reply", "done": True, "tone": "neutral"}
    if mode == "guide":   # made-up answers for the guide's screenshots (tools/puffs_guide_shots.py)
        q = question.lower()
        if "weather" in q:
            yield "say", "Tomorrow looks sunny and mild, with a high of 68 and a light breeze in the afternoon."
        elif "remember" in q:
            yield "say", "Got it. I'll remember that you like oat milk in your coffee."
            yield "note", "Saved to memory"
        elif "pack" in q or "list" in q:
            yield "say", "Here's what to bring.\n- A warm jacket.\n- Snacks for the drive.\n- A charger for your phone."
        elif "plan" in q or "trip" in q:
            yield "say", "Sure, I'll put a weekend plan together on the Mac and let you know when it's ready."
            yield "note", "Working on it on the Mac"
        else:
            yield "say", "Happy to help. Ask me anything."
        return
    if mode == "list":
        yield "say", "Here are three things.\n- The blue box is on the shelf.\n- The red kite needs string.\n- The garden gate squeaks."
    elif mode == "long":
        yield "say", "This is a longer test answer. It goes on for a few sentences so the chat has to scroll."
        yield "say", "The second part talks about nothing much at all. It is only here to take up some room."
        yield "say", "And this is the end of the long answer."
    else:
        words = re.sub(r"\s+", " ", question).strip()
        yield "say", f"Test reply. I heard {len(words.split())} words."


def tail_caption(t: str, limit: int = 200) -> str:
    """The newest words of a live caption, at most `limit` bytes. The first
    200 bytes froze once you talked past them, and the keychain took the
    still caption as you being done (10 Dec)."""
    if len(t.encode()) <= limit:
        return t
    t = t[-(limit - 3):]
    while len(("..." + t).encode()) > limit:
        t = t[1:]
    return "..." + t


def device_text(text: str | None) -> str | None:
    """The keychain's fonts are plain ASCII, so tidy up what it shows."""
    if not text:
        return text
    for a, b in (("°F", "F"), ("°C", "C"), ("°", ""), ("’", "'"), ("‘", "'"), ("“", '"'), ("”", '"'),
                 ("–", "-"), ("—", " - "), ("…", "..."), ("·", "-")):
        text = text.replace(a, b)
    # plain ASCII, plus the bullet (in the keychain's Inter fonts) for lists
    text = re.sub(r"(?<=\S)  +(?=\S)", " ", text)
    return "".join(c for c in text if c.isascii() or c == "\u2022")


MUSIC_GET = ("/music", "/music/recents", "/music/rooms", "/music/art", "/music/limits")
# The animated drawings' test (23 Dec): a sample GIF a Mac tool leaves here, handed to the keychain in pieces when its
# screen test asks (firmware draw.c test_gif), so the real path is tried with no paid request. Not there: 404
DRAW_TEST_GIF = Path("~/.cache/puffs/draw-test.gif").expanduser()   # inside the bridge's sandbox (bridge.sb CACHE)
DRAW_TEST_PIECE = 48 * 1024


# Face profiles (23 Dec): one line a face, kept on this Mac (face
# names stay out of git); the check-in carries a stamp of it and the keychain fetches a new one onto its card
# (firmware voicechat.c, voicechat_logic.h for the words)
FACE_PROFILES = Path("~/.config/puffs/face-profiles.txt").expanduser()


def face_profiles(path: Path = FACE_PROFILES) -> tuple[str, bytes]:
    """(stamp, text) without comments; "" and b"" with no file, or one too long to send whole (logged once, never cut:
    puffs_faces.py)."""
    global _face_error
    stamp, data, err = puffs_faces.to_send(path)
    if err != _face_error:
        _face_error = err
        if err:
            log("ERROR " + err)
    return stamp, data


_face_error = ""


def draw_test_piece(query: dict, path: Path = DRAW_TEST_GIF) -> tuple[int, bytes]:
    try:
        part = int((query.get("part") or ["0"])[0])
    except ValueError:
        return 400, b""
    if not 0 <= part < 64 or not path.is_file():
        return 404, b""
    with open(path, "rb") as f:
        f.seek(part * DRAW_TEST_PIECE)
        return 200, f.read(DRAW_TEST_PIECE)


CAMERA_GET = ("/camera", "/camera/clip", "/camera/frame", "/camera/app", "/camera/pending")
CAMERA_POST = ("/camera/mute", "/camera/pause", "/camera/settings", "/camera/mutes")
MUSIC_POST = ("/music/act", "/music/play", "/music/room")   # (+ /music/test, from home only; /music/first)


# What Music's fonts on the keychain hold (their lv_font_conv -r range, firmware sonos_parse.c sp_device_text):
# ASCII, Latin-1 (é ñ ü ø, no-break space; not the soft hyphen, which Inter has no glyph for), – —, ‘ ’ ‚ ‛ “ ” • …
MUSIC_FONT = re.compile("[^\x20-\x7e\xa0-\xac\xae-\xff\u2013\u2014\u2018-\u201d\u2022\u2026]")


def music_text(text: str | None) -> str | None:
    """A song, artist or room name as the keychain's Music screens can draw it: accents and curly quotes kept
    (27 Dec: a title with a curly apostrophe showed a box), anything else (emoji, other scripts) left out."""
    if not text:
        return text
    return re.sub(r"(?<=\S)  +(?=\S)", " ", MUSIC_FONT.sub("", text)).strip()


def music_device(obj):
    """The Music app's JSON with text the keychain's Music fonts can draw (music_text). A Recent entry's play
    info (uri, meta) and the speakers' addresses go through as they are: the keychain
    hands them to the speakers itself."""
    if isinstance(obj, str):
        return music_text(obj)
    if isinstance(obj, dict):
        return {k: v if k in ("uri", "meta", "hosts") else music_device(v) for k, v in obj.items()}
    if isinstance(obj, list):
        return [music_device(v) for v in obj]
    return obj


def music_now(sonos, action: str) -> tuple[str, dict | None]:
    """A fast music command, done here: the spoken line and the chat card."""
    try:
        now = sonos.now_playing() if action == "whats_playing" else \
            sonos.skip(action) if action == "next" else \
            sonos.resume() if action == "resume" else sonos.act(action)
    except puffs_sonos.SonosError as e:
        return device_text(getattr(e, "said", "") or str(e)) or "The speakers didn't answer.", None
    return puffs_sonos.spoken(action, now) + (sonos.ask_include(now["asks"], now) if now.get("asks") else ""), \
        puffs_sonos.card(now) if now.get("ok") and puffs_sonos.wants_card(action) else None


WEATHER_WORDS = re.compile(r"\b(weather|rain\w*|umbrella|forecast|temperature|snow\w*|sunny|cold|warm|hot|jacket|coat)\b", re.I)
# "What's your favorite weather?" is a chat about weather, not a forecast (11 Dec:
# a kid's question got the weather card). Opinions and play get the
# pal's own answer; a question about real conditions (now, today, a place, what
# to wear) still gets the card.
WEATHER_OPINION = re.compile(
    r"\b(favou?rite|do you (like|love|hate|enjoy)|you (like|love|hate|enjoy)|would you rather|"
    r"best (kind|type)|prefer|what kind of weather do you|is .* fun|play(ing)? in|i (like|love))\b", re.I)
WEATHER_REAL = re.compile(
    r"\b(today|tonight|tomorrow|now|right now|outside|this (morning|afternoon|evening|week|weekend)|"
    r"will it|is it (going to|gonna)?\s*(rain|snow|cold|hot|warm|sunny)|should i|do i need|"
    r"forecast|temperature|how (hot|cold|warm)|what('s| is) the weather|weather (in|for|at))\b", re.I)


# A weather ask that wants more than "now and today" (19 Dec): Claude still answers
# these, after Puffs has already said today's line as the card appears
WEATHER_MORE = re.compile(
    r"\b(tomorrow|tonight|weekend|week|later|afternoon|evening|morning|next|monday|tuesday|wednesday|"
    r"thursday|friday|saturday|sunday|umbrella|jacket|coat|wear|should|will it|going to|gonna|when|why|"
    r"how long|outside|walk|run|bike|play)\b", re.I)


# Asking for a picture (22 Dec: asking for a picture of the weather gave the weather card and the
# drawing): a draw ask is only a drawing, even of the weather. The keychain's own list: firmware draw_logic.c DRAW_WORDS.
DRAW_ASK = re.compile(
    r"\b(draw|draws|drawing|drew|sketch|sketches|sketching|paint|paints|painting|illustrate|illustration|doodle|"
    r"picture of|image of|pic of)\b", re.I)


def draw_intent(text: str) -> bool:
    """They want a picture drawn ("draw me ...", "sketch the rain", "make an image of ...")."""
    return bool(DRAW_ASK.search(text or ""))


def weather_plain(text: str) -> bool:
    """"What's the weather?", "weather today": the card and today's line say it all, no Claude."""
    return weather_ask(text) and not WEATHER_MORE.search(text)


def weather_ask(question: str) -> bool:
    """A question about real weather (the card and the forecast), not chit-chat about it, nor a drawing of it."""
    if not WEATHER_WORDS.search(question or "") or draw_intent(question):
        return False
    return not WEATHER_OPINION.search(question) or bool(WEATHER_REAL.search(question))


class Weather:
    """Open-Meteo when ~/.config/puffs/weather.json gives a rough location
    (10 Dec: the forecast for the weather card); otherwise Apple Weather
    through the Shortcut. Fetched on first need, never at startup; then
    refreshed when stale (older than weather_minutes), and on a weather
    question when it's over 10 minutes old."""

    FRESH_FOR_QUESTION = 10 * 60

    def __init__(self, cfg: dict):
        self.cfg = cfg
        self.current: dict | None = None
        self.card: dict | None = None
        self.failed = False          # Open-Meteo couldn't be reached last time
        self.checked = 0.0
        self._lock = threading.Lock()

    def open_meteo(self) -> bool:
        return puffs_forecast.location() is not None

    def refresh(self) -> dict | None:
        if self.open_meteo():
            try:
                try:
                    got = puffs_forecast.fetch_raw()
                except OSError:   # a slow TLS handshake (Errno, URLError, timeout): once more (11 Dec)
                    time.sleep(2)
                    got = puffs_forecast.fetch_raw()
                if not got:
                    return None
                self.raw, self.loc = got
                w = puffs_forecast.build(self.raw, self.loc["city"], puffs_forecast.local_now(self.loc["timezone"]))
            except Exception as e:   # network, HTTP, odd JSON: say so once
                if not self.failed:
                    log(f"weather: Open-Meteo unreachable ({type(e).__name__}: {str(e)[:120]})")
                self.failed = True
                self.checked = time.time()
                return None
            with self._lock:
                self.failed = False
                self.current = {k: w[k] for k in ("kind", "text", "spoken", "claude")}
                self.card = w["card"]
                self.say = w["say"]
                self.checked = time.time()
            threading.Thread(target=self.premake, daemon=True).start()
            return self.current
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
                msg = r.stderr.strip()[-200:] or "Shortcut failed"
                if msg != getattr(self, "_last_err", None):   # say it once, not every poll
                    log(f"weather: {msg} (optional; weather stays off until the Shortcut exists)")
                    self._last_err = msg
                return self.current
            self._last_err = None
        w = parse_weather(raw)
        with self._lock:
            self.current = w or self.current
            self.checked = time.time()
        return self.current

    def premake(self) -> None:
        """Make today's line in Puffs' voice now, when the forecast arrives, so a weather
        question can start talking the moment its card is sent (19 Dec). Made again
        only when the line or the voice changes."""
        text, voice = getattr(self, "say", None), current_voice()
        if not text or getattr(self, "said", (None, None, b""))[:2] == (text, voice):
            return
        try:
            t = time.time()
            pcm = synthesize_pcm(self.cfg, text)
            self.said = (text, voice, pcm)
            log(f"weather: today's line made ahead in {time.time() - t:.1f}s ({last_voice_source})")
        except Exception as e:
            log(f"weather: line not made ahead ({e.__class__.__name__})")

    def narration(self) -> tuple[str, bytes | None] | None:
        """Today's line and, when it's ready in the current voice, its audio."""
        text = getattr(self, "say", None)
        if not text or self.failed:
            return None
        made = getattr(self, "said", None)
        if made and made[:2] == (text, current_voice()):
            return text, made[2]
        threading.Thread(target=self.premake, daemon=True).start()   # ready next time
        return text, None

    def get(self) -> dict | None:
        """Cached weather; refreshes in the background when it's stale."""
        stale = time.time() - self.checked > self.cfg.get("weather_minutes", 30) * 60
        if stale and (self.cfg.get("weather_cmd") or self.open_meteo()) and self._lock.acquire(blocking=False):
            self.checked = time.time()   # don't start two refreshes
            self._lock.release()
            threading.Thread(target=self.refresh, daemon=True).start()
        return self.current

    def for_device(self) -> dict | None:
        w = self.get()
        return {"kind": w["kind"], "text": device_text(w["text"])} if w else None

    def for_question(self) -> dict | None:
        """The card for a weather question: refreshed first when it's stale."""
        if self.open_meteo() and time.time() - self.checked > self.FRESH_FOR_QUESTION:
            self.refresh()
        if self.failed or not getattr(self, "raw", None):
            return None if self.failed else self.card
        try:   # made now, so the hours start at this hour even from a cached forecast
            w = puffs_forecast.build(self.raw, self.loc["city"], puffs_forecast.local_now(self.loc["timezone"]))
            self.say = w["say"]
            return w["card"]
        except Exception:
            return self.card

    def for_place(self, question: str) -> dict | None:
        """Another town named in a weather question ("weather in <town>,
        <state>"): that town's forecast from Open-Meteo, as the full build()
        result (card and the line for Claude). None when no place is named, it's
        home, or it can't be found (11 Dec: home's card came instead)."""
        where = puffs_forecast.place_in(question)
        home = puffs_forecast.location()
        if not where or (home and where[0].lower() == home["city"].split(",")[0].strip().lower()):
            return None
        try:
            loc = puffs_forecast.geocode(*where)
            if not loc:
                log("weather: couldn't find a place")
                return None
            raw, loc = puffs_forecast.fetch_raw(loc=loc)
            return puffs_forecast.build(raw, loc["city"], puffs_forecast.local_now(loc["timezone"]))
        except Exception as e:
            log(f"weather for another place: {type(e).__name__}")
            return None

    def for_claude(self) -> str:
        if self.open_meteo():
            if self.failed:
                return (" The weather forecast can't be reached right now: if asked about the weather, "
                        "say you can't reach the weather right now.")
            w = self.get()
            if not w:
                return ""
            return (f" Local weather (Open-Meteo): {w['claude']} When the user asks about the weather, answer "
                    "in ONE short spoken sentence (your one thought may follow), like \"44 and light rain, drying out tomorrow\": the keychain "
                    "shows a weather card with today's high and low and the next 3 days, so don't list them. When the "
                    "question says Puffs already said today's line, don't repeat it.")
        w = self.get()
        return f" Current local weather (from Apple Weather on the user's Mac): {w['spoken']}." if w else ""


# ------------------------------------------------------------ suggestion

def todays_suggestion(cfg: dict) -> str | None:
    """First real line of <vault>/Today.md, if it was written today.
    Your morning brief in Claude writes it (see README), so nothing else is
    contacted."""
    rel = cfg.get("suggestion_file") or ""
    if not rel:
        return None
    path = Path(cfg["vault"]).expanduser() / cfg.get("folder", "") / rel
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

class TookTooLong(Exception):
    """Claude didn't start answering within the budget."""


class Brain:
    """Remembers the conversation for `memory_minutes`, then starts fresh."""

    def __init__(self, cfg: dict, context=lambda: "", tools=None):
        self.cfg = cfg
        self.context = context          # extra facts for Claude, e.g. the weather
        self.tools = tools              # puffs_tools.Tools, for the api brain
        self.last = 0.0
        self.session_id = None          # claude-code
        self.history: list[dict] = []   # api
        self.openai_history: list[tuple[str, str]] = []
        self.unsaid: list[tuple[str, str]] = []   # claude-code: turns answered without it, told at the next one
        self.last_about: dict | None = None   # the camera video you last talked about (follow_up)

    def _fresh(self) -> bool:
        return time.time() - self.last > self.cfg["memory_minutes"] * 60

    def ask(self, text: str) -> str:
        return " ".join(v for k, v in self.ask_stream(text) if k == "say").strip()

    def note_exchange(self, question: str, answer: str) -> None:
        """A turn answered on the Mac without Claude (today's weather): kept in the history,
        so "and tomorrow?" next still knows what was asked."""
        if self._fresh():
            self.session_id, self.history = None, []
            self.openai_history = []
        self.last = time.time()
        if self.cfg.get("brain") == "openai":
            self.openai_history = (self.openai_history + [(question[:2000], answer[:2000])])[-6:]
            return
        if self.cfg.get("brain") != "api":
            self.unsaid = (self.unsaid + [(question[:400], answer[:400])])[-4:]
            return
        if self.history and self.history[-1].get("role") == "user":
            return   # never two user turns in a row
        self.history.append({"role": "user", "content": question})
        self.history.append({"role": "assistant", "content": [{"type": "text", "text": answer}]})

    # "No, that was ...": the start of a sentence that puts right, or adds to, what was just said about a video
    FIXES = re.compile(r"^\W*(no|nope|nah|not|actually|sorry|wait|i (said|meant)|that('?s| is| was)|this (is|was)|"
                       r"it('?s| is| was)|he('?s| is| was)|she('?s| is| was)|they('?re| are| were))\b", re.I)

    def talked_about(self, eid: str, said: str) -> None:
        self.last_about = {"id": eid, "said": said, "at": time.time(), "turns": 0}

    def follow_up(self, text: str) -> dict | None:
        """The camera video this turn still belongs to, though it doesn't say so: spoken within a few turns
        of Tell Puffs and worded as a correction (20 Dec)."""
        a = self.last_about
        if not a:
            return None
        a["turns"] += 1
        if a["turns"] > 3 or time.time() - a["at"] > self.cfg["memory_minutes"] * 60:
            self.last_about = None
            return None
        return a if self.FIXES.match(text) else None

    def ask_budget(self):
        if self.cfg.get("brain") == "openai":
            return getattr(self, "openai_budget", None)
        return getattr(self, "budget", None)

    def ask_stream(self, text: str):
        """Yields ("result", {state, show, done}) once, and ("say", sentence)
        a sentence at a time, so speech can start early. ("pose", "working")
        means Claude is using a tool (reading files, searching) rather than
        talking, so the critter can open its laptop until the answer comes."""
        if self._fresh():
            self.session_id, self.history = None, []
            self.openai_history = []
        self.last = time.time()
        budget = self.ask_budget()   # provider-specific day and month limits
        if budget is not None and not budget.take("asks"):
            import puffs_budget
            yield "result", {"state": "idle", "show": "Done for today", "done": True, "tone": "calm"}
            yield "say", puffs_budget.DONE_FOR_TODAY
            return
        if self.cfg["brain"] == "api":
            yield from self._api_stream(text)
            return
        if self.cfg["brain"] == "openai":
            yield from self._openai_stream(text)
            return
        if self.unsaid:   # what was said meanwhile without Claude
            text = "(Just before this: " + " ".join(f'They said "{q}", you said "{a}".' for q, a in self.unsaid) + ") " + text
            self.unsaid = []
        if self.cfg["brain"] == "claude-code":
            answer = yield from self._claude_code_stream(text)
        else:
            answer = self._answer(text)
        sentences = split_sentences(speakable(answer))
        first = re.split(r"(?<=[.!?])\s", speakable(answer), maxsplit=1)[0]
        yield "result", {"state": "idle", "show": short_line(first), "done": True}
        for sentence in sentences:
            yield "say", sentence

    def _openai_stream(self, text: str):
        import puffs_openai_brain
        t0 = time.time()
        st = {"deadline": t0 + self.ANSWER_BUDGET, "said": False, "t0": t0}
        answer, pending = [], ""
        try:
            def work():
                yield from puffs_openai_brain.stream(self.cfg, text, self.openai_history[:], VOICE_STYLE,
                                                     self.context(), self.ask_budget())
            for delta in self._timed(work, st, "OpenAI"):
                pending += delta
                sentences, pending = take_sentences(pending, 24, PAIR_LEN)
                for sentence in sentences:
                    if not st["said"]:
                        st["said"] = True
                        yield "result", {"state": "idle", "show": short_line(sentence), "done": True}
                    answer.append(sentence)
                    yield "say", sentence
            if pending.strip():
                sentence = pending.strip()
                if not st["said"]:
                    st["said"] = True
                    yield "result", {"state": "idle", "show": short_line(sentence), "done": True}
                answer.append(sentence)
                yield "say", sentence
            if not answer:
                raise RuntimeError("Empty OpenAI response")
            self.openai_history = (self.openai_history + [(text[:2000], " ".join(answer)[:2000])])[-6:]
        except Exception as e:
            # No automatic cross-provider fallback or secret-bearing errors.
            log(f"OpenAI ask did not complete ({type(e).__name__})")
            message = "Sorry, that took too long. Try again?" if isinstance(e, TookTooLong) else "Sorry, OpenAI couldn't finish that question."
            if not st["said"]:
                yield "result", {"state": "idle", "show": short_line(message), "done": True}
            yield "say", message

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
        cmd = [self.cfg["claude_bin"], "-p", "--output-format", "json",
               "--permission-mode", "acceptEdits",
               "--allowedTools", self.cfg["claude_tools"],
               # file tools stay in the vault; no shell, web, or ~/.config
               "--disallowedTools", DISALLOWED_TOOLS,
               # ignore settings, hooks and MCP servers inside the vault
               "--setting-sources", "user", "--strict-mcp-config",
               "--append-system-prompt", VOICE_STYLE + FILES_STYLE + self.context()]
        if self.session_id:
            cmd += ["--resume", self.session_id]
        r = subprocess.run(cmd, cwd=self.cfg["vault"], input=text, capture_output=True, text=True, timeout=300)
        if r.returncode != 0:
            log(f"claude failed: {r.stderr.strip()[-300:]}")
            return "Sorry, Claude Code ran into a problem on the Mac."
        out = json.loads(r.stdout)
        self.session_id = out.get("session_id") or self.session_id
        return (out.get("result") or "").strip()

    def _claude_code_stream(self, text: str):
        """Claude Code with streamed events, so tool use shows as "working".
        Returns the final answer text."""
        cmd = [self.cfg["claude_bin"], "-p", "--output-format", "stream-json", "--verbose",
               "--permission-mode", "acceptEdits",
               "--allowedTools", self.cfg["claude_tools"],
               # file tools stay in the vault; no shell, web, or ~/.config
               "--disallowedTools", DISALLOWED_TOOLS,
               # ignore settings, hooks and MCP servers inside the vault
               "--setting-sources", "user", "--strict-mcp-config",
               "--append-system-prompt", VOICE_STYLE + FILES_STYLE + self.context()]
        if self.session_id:
            cmd += ["--resume", self.session_id]
        proc = subprocess.Popen(cmd, cwd=self.cfg["vault"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=True)
        proc.stdin.write(text)   # the question goes on stdin: never parsed as an option
        proc.stdin.close()
        answer, working = "", False
        try:
            for line in proc.stdout:
                try:
                    ev = json.loads(line)
                except ValueError:
                    continue
                if ev.get("type") == "assistant" and not working:
                    blocks = (ev.get("message") or {}).get("content") or []
                    uses = [b for b in blocks if isinstance(b, dict) and b.get("type") == "tool_use"]
                    if uses:
                        working = True
                        yield "pose", "working"
                        label = job_label(uses[0].get("name"))
                        if label:
                            yield "job", label   # the keychain's "working" chip says what it's doing
                elif ev.get("type") == "result":
                    answer = (ev.get("result") or "").strip()
                    self.session_id = ev.get("session_id") or self.session_id
            proc.wait(timeout=300)
        finally:
            if proc.poll() is None:
                proc.kill()
        if proc.returncode != 0 and not answer:
            log(f"claude failed: {proc.stderr.read().strip()[-300:]}")
            return "Sorry, Claude Code ran into a problem on the Mac."
        return answer

    ANSWER_BUDGET = 5.0    # seconds for Claude to start answering (10 Dec)
    SLOW_BUDGET = 15.0     # ...when it needs the calendar or the web, after saying it's checking
    MAIL_BUDGET = 30.0     # ...and mail, which takes longest (10 Dec: mail asks kept timing out)
    RETRY_WORDS = re.compile(r"^\W*(yes|yeah|yep|sure|ok(ay)?|please)?\W*(please\W*)?(try( it| that)? again|"
                             r"retry|again|go ahead|yes|yeah|yep|sure|ok(ay)?|do it|please do)\b[\w\s,.!']{0,24}$", re.I)
    SLOW_TOOLS = {"mail_search": "Checking your mail.", "mail_read": "Checking your mail.",
                  "draft_email": "Writing your draft.",
                  "draft_read": "Checking your drafts.",   # 11 Dec: reading a draft timed out at 5 s   # a long email takes a while to write (11 Dec)
                  "calendar": "Checking your calendar.", "web_search": "Looking that up.",
                  "web_fetch": "Looking that up.",
                  # notes: quick from memory now, but Claude's own round before it can use up the 5 s
                  # (17 Dec: too slow at the notes search)
                  "vault_search": "Checking your notes.", "vault_read": "Checking your notes.",
                  "voice_notes": "Checking your voice notes."}
    @classmethod
    def budget_for(cls, line: str) -> float:
        """Seconds to wait once Puffs has said what it's checking (mail and drafts get the most)."""
        return cls.MAIL_BUDGET if line.startswith(("Checking your mail", "Checking your drafts", "Writing")) else cls.SLOW_BUDGET

    MAX_TOOL_ROUNDS = 2    # rounds of the Mac's own tools (mail, calendar, notes...) before it must answer
    MAX_VAULT_ROUNDS = 1   # extra note lookups per question: the best snippets come with it
    MAX_STEPS = 10   # tool rounds per question, so a confused turn can't run forever;
                     # the last round must answer with what it found (no more tools)

    def _api_stream(self, text: str):
        import puffs_llm

        # a stalled answer gives up after 40 s of silence instead of the SDK's 10
        # minutes: a question about the family hung with the API connection open and
        # nothing arriving, and the keychain showed "Empty reply" (10 Dec)
        client = puffs_llm.client(timeout=40.0, max_retries=1)
        self._drop_old_thinking()
        # "Yes" / "try again" after a timeout retries THAT request (10 Dec:
        # the timed-out mail ask was dropped from the history, so "yes, try
        # again" got an answer about the topic before it)
        timed_out = getattr(self, "timed_out", None)
        self.timed_out = None
        if timed_out and time.time() - timed_out[1] < 600 and self.RETRY_WORDS.match(text.strip()):
            log(f"claude: retrying the ask that took too long")
            text = f"{text.strip()} (Trying again: {timed_out[0]})"
        start = len(self.history)
        self.history.append({"role": "user", "content": text})
        try:
            yield from self._api_turn(client, text)
        except TookTooLong as e:
            log(f"claude: gave up after {e}")
            yield from self._gave_up(start, text)
        except Exception as e:
            if "Timeout" in type(e).__name__:   # a round stalled past what was left of the budget
                log(f"claude: gave up, {type(e).__name__}")
                yield from self._gave_up(start, text)
                return
            del self.history[start:]   # a failed turn leaves nothing half-done behind
            raise

    def _gave_up(self, start: int, text: str):
        """The turn ran out of time: keep the question (not the half-done tool
        calls) and the too slow in the history, so the next turn knows
        what "try again" means."""
        del self.history[start:]
        line = "Sorry, that took too long. Try again?"
        if getattr(getattr(self, "tools", None), "last_draft", None):   # the draft is written: never "try again" (11 Dec)
            line = "Your draft is saved. Have a look."
        self.history.append({"role": "user", "content": text})
        self.history.append({"role": "assistant", "content": [{"type": "text", "text":
                             f"(That took too long to look up, so I said: {line})"}]})
        self.timed_out = (text, time.time())
        yield "say", line

    def _drop_old_thinking(self):
        """Thinking blocks are bound to the system prompt they were made under, and
        ours changes every ask (time, weather). Replaying an old one fails every
        later ask with "Invalid signature in thinking block" (9 Dec), so finished
        turns keep only their text and tool calls."""
        kept = []
        for m in self.history:
            if m["role"] == "assistant" and isinstance(m["content"], list):
                blocks = [b for b in m["content"]
                          if getattr(b, "type", None if not isinstance(b, dict) else b.get("type"))
                          not in ("thinking", "redacted_thinking")]
                m = {"role": "assistant", "content": blocks or [{"type": "text", "text": "(thinking)"}]}
            kept.append(m)
        self.history = kept

    @staticmethod
    def _note_cost(resp) -> None:   # the month's dollar count (puffs_budget)
        import puffs_budget
        puffs_budget.note(resp)

    def _api_turn(self, client, text: str):
        tools = self.tools.definitions() if self.tools else []
        profile = ""
        if self.cfg.get("profile_note"):   # who the user is, so "what do you know about me" needs no search
            pf = Path(self.cfg["vault"]) / self.cfg.get("folder", "") / self.cfg["profile_note"]
            if pf.exists() and puffs_tools.is_dataless(pf.stat()):
                puffs_tools.fetch_in_background([pf])   # in iCloud only: no waiting on it now
            elif pf.exists():
                profile = "\n\nAbout the user (from their notes; use it, don't recite it all):\n" + \
                          pf.read_text(errors="replace")[:4000]
        system = [
            # fixed part first, marked for caching; the weather and time change so they go after
            {"type": "text", "text": VOICE_STYLE + REPLY_STYLE + (TOOLS_STYLE if tools else "") + profile,
             "cache_control": {"type": "ephemeral"}},
        ]
        notes = self.tools.notes_for(text) if self.tools and hasattr(self.tools, "notes_for") else ""
        if notes:
            log(f"notes: {self.tools.last_notes_count} snippets found on the Mac in {self.tools.last_notes_ms:.0f} ms")
        extra = "\n".join(x for x in (self.context().strip(), self.tools.context() if self.tools else "", notes) if x)
        if extra:
            system.append({"type": "text", "text": extra})
        # Claude gets 5 s to start answering, or 15 s after it has said it's
        # checking mail, the calendar or the web (10 Dec: a question about the family
        #  ran eight vault searches, one round stalled 46 s, and the
        # keychain gave up). Once it is answering, it may finish.
        t0 = time.time()
        st = {"deadline": t0 + self.ANSWER_BUDGET, "said": False, "t0": t0}
        yield from self._rounds(client, tools, system, st)

    @staticmethod
    def _timed(work, st, where):
        """Runs work() (a generator) in a thread and passes on what it yields, but
        gives up with TookTooLong once the budget is spent and nothing has been
        said: a silent API stream or a slow mail search can't hold the answer
        past its time. The thread is left to finish on its own (read-only)."""
        import queue
        q, stop = queue.Queue(), threading.Event()
        def run():
            try:
                for item in work():
                    if stop.is_set():
                        return
                    q.put(("item", item))
                q.put(("end", None))
            except BaseException as e:
                q.put(("err", e))
        threading.Thread(target=run, daemon=True).start()
        while True:
            wait = 60.0 if st["said"] else st["deadline"] - time.time()
            try:
                kind, item = q.get(timeout=max(0.01, wait))
            except queue.Empty:
                if st["said"]:
                    continue
                stop.set()
                raise TookTooLong(f"{time.time() - st['t0']:.1f}s ({where})")
            if kind == "end":
                return
            if kind == "err":
                raise item
            yield item

    def _rounds(self, client, tools, system, st):
        t0 = st["t0"]
        sent_result = False
        checking = False   # a "Checking your mail." line went out: the longer budget
        tool_rounds = 0
        read_strangers = False   # this turn has read mail or the web: saving tools are put away (audit, 18 Dec)
        all_tools = tools
        for step in range(self.MAX_STEPS):
            if not st["said"] and time.time() > st["deadline"]:
                raise TookTooLong(f"{time.time() - t0:.1f}s (before round {step + 1})")
            reader = ReplyReader()
            if read_strangers and all_tools:
                tools = [d for d in all_tools if d.get("name") not in puffs_tools.HELD_AFTER_READING]
                if not any(b.get("text") == puffs_tools.HELD_NOTE for b in system):
                    system = system + [{"type": "text", "text": puffs_tools.HELD_NOTE}]
            kwargs = dict(model=self.cfg["api_model"], max_tokens=2000, system=system, messages=self.history,
                          output_config={"effort": "low",           # quick answers for voice
                                         "format": {"type": "json_schema", "schema": REPLY_SCHEMA}},
                          betas=["server-side-fallback-2026-07-01"], fallbacks="default")
            kwargs["timeout"] = 40.0   # (_timed keeps to the budget; this only ends a dead connection)
            if tools:
                kwargs["tools"] = tools
                if step == self.MAX_STEPS - 1 or tool_rounds >= self.MAX_TOOL_ROUNDS:
                    kwargs["tool_choice"] = {"type": "none"}   # out of rounds: answer from what it has
            def stream_round(kwargs=kwargs):
                with client.beta.messages.stream(**kwargs) as stream:
                    for event in stream:
                        yield "event", event
                    done = stream.get_final_message()
                    self._note_cost(done)
                    yield "final", done
            final = None
            for what, event in self._timed(stream_round, st, f"waiting for Claude, round {step + 1}"):
                    if what == "final":
                        final = event
                        continue
                    if event.type == "content_block_start" and "tool_use" in event.content_block.type:
                        yield "pose", "working"   # reading notes, searching the web...
                        label = job_label(getattr(event.content_block, "name", ""))
                        if label:
                            yield "job", label   # the keychain's "working" chip says what it's doing
                        line = self.SLOW_TOOLS.get(getattr(event.content_block, "name", ""))
                        if line and not st["said"] and not checking:
                            checking = True
                            st["deadline"] = time.time() + self.budget_for(line)
                            log(f"claude: {line} ({time.time() - t0:.1f}s)")
                            yield "filler", line   # spoken while it waits, never shown in the bubble
                        continue
                    if event.type != "content_block_delta" or event.delta.type != "text_delta":
                        continue
                    for sentence in reader.feed(event.delta.text):
                        if not sent_result and reader.meta:
                            sent_result = True
                            yield "result", reader.meta
                        st["said"] = True
                        yield "say", sentence
                    if not sent_result and reader.meta:
                        sent_result = True
                        yield "result", reader.meta
            if final.stop_reason == "refusal":
                self.history.pop()
                yield "say", "Sorry, I can't help with that one."
                return
            self.history.append({"role": "assistant", "content": final.content})
            if any(puffs_tools.is_web_block(b) for b in final.content):
                read_strangers = True
            if final.stop_reason == "pause_turn":       # a long web search: let the server carry on
                continue
            calls = [b for b in final.content if b.type == "tool_use"]
            if final.stop_reason == "tool_use" and calls and self.tools:
                results = []
                tool_rounds += 1   # two rounds (say a mail search, then reading one), then it answers
                if any(c.name in ("vault_search", "vault_read") for c in calls):
                    tool_rounds = max(tool_rounds, self.MAX_TOOL_ROUNDS - 1 + self.MAX_VAULT_ROUNDS)   # one note lookup, then answer
                # in the order Claude wrote them: a save that comes after web results in the same
                # reply is held too (the search runs on Anthropic's side, mid-reply)
                held = set()
                seen = read_strangers
                for b in final.content:
                    if puffs_tools.is_web_block(b):
                        seen = True
                    elif b.type == "tool_use" and seen and puffs_tools.held(b.name, b.input):
                        held.add(b.id)
                for c in calls:
                    if c.id in held:
                        log(f"tool {c.name}: held (this turn read mail or the web)")
                        results.append({"type": "tool_result", "tool_use_id": c.id, "is_error": True,
                                        "content": "Not saved. " + puffs_tools.HELD_NOTE})
                        continue
                    def run_tool(c=c):
                        yield self.tools.run(c.name, c.input)
                    out, err = next(iter(self._timed(run_tool, st, f"tool {c.name}")))
                    log(f"tool {c.name}: {'error' if err else 'ok'}, {len(out)} characters ({time.time() - t0:.1f}s)")
                    results.append({"type": "tool_result", "tool_use_id": c.id, "content": out, "is_error": err})
                if seen or any(c.name in puffs_tools.READS_STRANGERS for c in calls):
                    read_strangers = True
                self.history.append({"role": "user", "content": results})
                if not st["said"] and not checking:
                    # the Mac's own quick tools (notes, lists) answered: Claude gets its 5 s to start
                    # answering from here, not from the question. The budget was one 5 s for the whole
                    # question, so a first round that only looked things up left the answer 2 s
                    # (16 Dec: a question the lists could answer: list_read and vault_search back
                    # at 3.0 s, round 2 cut off at 5.0 s, "Sorry, that took too long"). Bounded: at
                    # most MAX_TOOL_ROUNDS rounds, each gets 5 s.
                    st["deadline"] = max(st["deadline"], time.time() + self.ANSWER_BUDGET)
                music = getattr(self.tools, "music_said", None)
                if music and all(c.name == "music" for c in calls):
                    # music only: the line is made here from what the speakers did, so the
                    # turn ends in one round trip (no second call to Claude)
                    self.tools.music_said = None
                    self.history.append({"role": "assistant", "content": [{"type": "text", "text": music}]})
                    if not sent_result:
                        yield "result", {"state": "saved", "show": short_line(music), "done": True, "tone": "neutral"}
                    yield "say", music
                    return
                continue
            meta, rest = reader.finish()
            if not sent_result and meta:
                yield "result", meta
            for sentence in rest:
                yield "say", sentence
            return
        yield "say", "Sorry, that took too many steps. Try asking a simpler way."

    def _api(self, text: str) -> str:
        import puffs_llm

        client = puffs_llm.client(timeout=40.0, max_retries=1)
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
        self._note_cost(resp)
        if resp.stop_reason == "refusal":
            self.history.pop()
            return "Sorry, I can't help with that one."
        reply = "".join(b.text for b in resp.content if b.type == "text").strip()
        self.history.append({"role": "assistant", "content": resp.content})
        return reply


# ------------------------------------------------------------------ speech

_SENTENCE_END = re.compile(r"(?<=[.!?])\s+(?=[A-Z0-9\"'])")
_STEP_NUM = re.compile(r"(?:^|\s)\d{1,3}\.$")   # a step's "1." just before the split (a "costs 2." merges: harmless)


def take_sentences(text: str, min_len: int = 24, then: int | None = None) -> tuple[list[str], str]:
    """Splits finished sentences off the front of streaming text. Short ones
    are kept together so the voice doesn't pause after every few words.
    `then`: a longer minimum after the first piece, so later sentences go to
    the voice in pairs and their intonation flows (the first stays quick)."""
    out, start = [], 0
    for m in _SENTENCE_END.finditer(text):
        if _STEP_NUM.search(text, 0, m.start()):   # "1." opening a step: not the end of a sentence
            continue
        if m.start() - start >= (min_len if not out or then is None else then):
            out.append(text[start:m.start()].strip())
            start = m.end()
    return out, text[start:]


PAIR_LEN = 90    # characters: the second piece (about two sentences)
LONG_LEN = 180   # and every piece after it
GAP_MS = (150, 350)   # a natural little breath between spoken pieces


def short_line(text: str, width: int = 32) -> str:
    text = re.sub(r"\s+", " ", text).strip()
    return text if len(text) <= width else text[:width - 3].rsplit(" ", 1)[0] + "..."


class ReplyReader:
    """Reads Claude's JSON reply as it streams. Once the "say" text starts,
    hands back finished sentences straight away; `meta` holds state, show and
    done as soon as they have arrived (they come first)."""

    def __init__(self):
        self.buf = ""
        self.meta: dict | None = None
        self.say_start = -1     # index in buf where the say string's text starts
        self.say_pos = 0        # how far the say text has been decoded
        self.say_text = ""      # decoded so far
        self.spoken = 0         # characters of say_text already handed out
        self.closed = False

    def _decode(self):
        """Decode more of the say string (JSON escapes) without running past
        an incomplete escape at the end of the buffer."""
        i = self.say_pos
        out = []
        while i < len(self.buf):
            c = self.buf[i]
            if c == '"':
                self.closed = True
                i += 1
                break
            if c == "\\":
                if i + 1 >= len(self.buf):
                    break
                e = self.buf[i + 1]
                if e == "u":
                    if i + 6 > len(self.buf):
                        break
                    out.append(chr(int(self.buf[i + 2:i + 6], 16)))
                    i += 6
                    continue
                out.append({"n": "\n", "t": " ", "r": " ", "b": "", "f": ""}.get(e, e))   # \n kept: list lines
                i += 2
                continue
            out.append(c)
            i += 1
        self.say_pos = i
        self.say_text += "".join(out)

    def feed(self, chunk: str) -> list[str]:
        self.buf += chunk
        if self.say_start < 0:
            m = re.search(r'"say"\s*:\s*"', self.buf)
            if not m:
                return []
            self.say_start = self.say_pos = m.end()
            before = self.buf[:m.start()].rstrip().rstrip(",")
            try:
                meta = json.loads(before + "}")
                if {"state", "show"} <= meta.keys():
                    self.meta = meta
            except ValueError:
                pass   # say came first; meta is read at the end
        if self.closed:
            return []
        self._decode()
        # the first piece goes as soon as it's a short sentence; later pieces grow (made while
        # the one before plays), so the voice reads longer stretches with one flowing intonation
        n = getattr(self, "pieces", 0)
        # bedtime: no hurry, and a whisper only holds over a longer stretch, so bigger pieces
        first_len = 70 if re.search(r'"tone"\s*:\s*"bedtime"', self.buf) else 24
        done, rest = take_sentences(self.say_text[self.spoken:], first_len if n == 0 else PAIR_LEN if n == 1
                                    else LONG_LEN, PAIR_LEN if n == 0 else LONG_LEN)
        self.spoken = len(self.say_text) - len(rest)
        self.pieces = n + len(done)
        return done

    def finish(self) -> tuple[dict | None, list[str]]:
        try:
            full = json.loads(self.buf)
        except ValueError:
            full = None
        if full and self.meta is None:
            self.meta = {k: full.get(k) for k in ("state", "show", "done")}
        if self.say_start < 0:
            # no JSON at all (shouldn't happen with structured outputs): speak the text
            text = full.get("say", "") if full else self.buf
            return self.meta, split_sentences(text)
        rest = self.say_text[self.spoken:].strip()
        if full and not rest and not self.say_text:
            rest = full.get("say", "")
        return self.meta, ([rest] if rest else [])


def split_sentences(text: str) -> list[str]:
    done, rest = take_sentences(text)
    return done + ([rest.strip()] if rest.strip() else [])


def screen_text(text: str) -> str:
    """What the chat bubble shows for a spoken piece: like speakable(), but
    list lines ("- item") become bullet lines (10 Dec: lists as bullets), and
    numbered steps ("1. Mix") and headings ("## Steps", "Ingredients:") keep their own
    lines, for the keychain to lay out (firmware chat_fmt_logic.h, 22 Dec)."""
    lines = [ln.strip() for ln in text.split("\n")]
    out = []   # (words, on a line of its own)
    for ln in lines:
        if not ln:
            continue
        m = re.match(r"^[-•*]\s+(.*)", ln)
        num = None if m else re.match(r"^(\d{1,3}[.)])\s+(.*)", ln)
        head = ln.startswith("#") or (not m and not num and ln.endswith(":") and len(ln.split()) <= 3)
        item = speakable(m.group(1) if m else num.group(2) if num else ln.lstrip("#").strip() if head else ln)
        if item:
            out.append(("\u2022 " + item if m else num.group(1).rstrip(")").rstrip(".") + ". " + item if num else item,
                        bool(m or num or head)))
    if not out:
        return ""
    # a piece that starts with a list line starts on a new line; the bubble joins the rest with spaces
    joined = out[0][0]
    for prev, cur in zip(out, out[1:]):
        joined += ("\n" if cur[1] or prev[1] else " ") + cur[0]
    return ("\n" if out[0][1] else "") + joined


def speakable(text: str) -> str:
    """Strip markdown that sounds silly when read aloud."""
    text = re.sub(r"```.*?```", " ", text, flags=re.S)
    text = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", text)     # [label](url) -> label
    text = re.sub(r"https?://\S+", "a link", text)
    # list lines and headings: a pause between items even without their own full stops
    text = re.sub(r"(?<=[^\s.!?,:;])[ \t]*\n(?=\s*(?:[-•*]\s|\d{1,3}[.)]\s|#))", ".\n", text)
    text = re.sub(r"(?m)^(\s*#.*?[^\s.!?,:;])[ \t]*$", r"\1.", text)   # "## Steps" is heard as "Steps."
    text = re.sub(r"^\s*[-•*]\s+", "", text, flags=re.M)   # never "dash" or "bullet"
    text = re.sub(r"[*_`#>|]+", "", text)
    if not re.search(r"\[[A-Za-z ]{2,20}\]\s*$", text):   # keep a closing [laugh]
        text = re.sub(r'["}\]]+\s*$', "", text)   # a stray JSON end ("}) after the last sentence
    return re.sub(r"\s+", " ", text).strip()


def clean_wav(pcm: bytes) -> bytes:
    """Plain 44-byte-header WAV, 16 kHz mono 16-bit: what the keychain expects."""
    n = len(pcm)
    return (b"RIFF" + struct.pack("<I", 36 + n) + b"WAVEfmt " +
            struct.pack("<IHHIIHH", 16, 1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16) +
            b"data" + struct.pack("<I", n) + pcm)


# voice_argv lives in puffs_helpers (the launcher, outside the bridge's sandbox, uses it too)
voice_argv = puffs_helpers.voice_argv


def start_kokoro(cfg: dict) -> None:
    """Start kokoro_server.py (in .venv-tts) beside the bridge if it isn't up yet."""
    url = cfg.get("kokoro_url") or "http://127.0.0.1:8766/tts"
    try:
        urllib.request.urlopen(url.rsplit("/", 1)[0] + "/", timeout=1)
    except urllib.error.HTTPError:
        log("kokoro: voice server already running")
        return
    except Exception:
        pass
    here = Path(__file__).resolve().parent
    py = here / ".venv-tts" / "bin" / "python"
    if not py.exists():
        log("kokoro: companion/.venv-tts missing; using the Mac voice")
        return
    argv = voice_argv(py, here / "kokoro_server.py", Path("~/.cache/huggingface").expanduser())
    if argv is None:
        log("kokoro: no sandbox (voice.sb or sandbox-exec missing); using the Mac voice")
        return
    try:   # through the launcher when the bridge is in its own sandbox (puffs_helpers.py)
        puffs_helpers.popen("kokoro")
    except (OSError, ValueError) as e:
        log(f"kokoro: didn't start ({e}); using the Mac voice")
        return
    log("kokoro: starting the voice server (about 10 s; the Mac voice fills in meanwhile)")


def start_chatterbox(cfg: dict) -> None:
    """Start chatterbox_server.py (in .venv-voice) beside the bridge if it isn't up yet.
    It loads the model in the background (a few seconds); Kokoro speaks meanwhile."""
    url = cfg.get("chatterbox_url") or "http://127.0.0.1:8768/tts"
    try:
        urllib.request.urlopen(url.rsplit("/", 1)[0] + "/status", timeout=1)
        log("chatterbox: voice server already running")
        return
    except Exception:
        pass
    here = Path(__file__).resolve().parent
    py = here / ".venv-voice" / "bin" / "python"
    if not py.exists():
        log("chatterbox: companion/.venv-voice missing; using Kokoro")
        return
    port = urllib.parse.urlsplit(url).port or 8768
    argv = voice_argv(py, here / "chatterbox_server.py", Path("~/Puffs/voice-models").expanduser())
    if argv is None:
        log("chatterbox: no sandbox (voice.sb or sandbox-exec missing); using Kokoro")
        return
    try:   # through the launcher when the bridge is in its own sandbox (puffs_helpers.py)
        puffs_helpers.popen("chatterbox", ["--port", str(port),
                                           "--idle", str(cfg.get("chatterbox_idle_minutes", 10)),
                                           "--eq", str(cfg.get("speaker_eq", "pui")),
                                           "--eq-gains", json.dumps(cfg.get("speaker_eq_gains") or {})])
    except (OSError, ValueError) as e:
        log(f"chatterbox: didn't start ({e}); using Kokoro")
        return
    log("chatterbox: starting the voice server (Kokoro fills in while it loads)")


def warm_voice(cfg: dict) -> None:
    """An ask is on its way: have Chatterbox load now if it was idle-unloaded,
    so it's ready by the time Claude's first sentence arrives."""
    if cfg.get("tts") != "chatterbox":
        return
    url = (cfg.get("chatterbox_url") or "http://127.0.0.1:8768/tts").rsplit("/", 1)[0] + "/warm"
    try:
        urllib.request.urlopen(urllib.request.Request(url, data=b"", method="POST"), timeout=0.5)
    except Exception:
        pass


# Chatterbox Turbo's sound tags that Claude may put in what Puffs says
VOICE_TAGS = ("laugh", "chuckle", "sigh", "gasp", "whispering")
_TAG = re.compile(r"\s*\[[A-Za-z ]{2,20}\]\s*")
KOKORO_SPEED = {"excited": 1.08, "calm": 0.92, "bedtime": 0.85}


def strip_tags(text: str) -> str:
    """What a person reads: the sentence without [laugh]-style sound tags."""
    return re.sub(r"\s+([,.!?])", r"\1", _TAG.sub(" ", text)).strip()


def voice_text(text: str, tone: str | None) -> str:
    """What Chatterbox says: only its known tags kept; bedtime is whispered."""
    def keep(m):
        t = m.group(0).strip()[1:-1].strip().lower()
        return f" [{t}] " if t in VOICE_TAGS else " "
    out = re.sub(r"\s+", " ", _TAG.sub(keep, text)).strip()
    if tone == "bedtime" and "[whispering]" not in out:
        out = "[whispering] " + out
    return out


def _wav_from(url: str, text: str, timeout: float) -> bytes:
    req = urllib.request.Request(url, data=text.encode("utf-8"), method="POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        data = r.read()
    with wave.open(io.BytesIO(data), "rb") as w:
        if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (SAMPLE_RATE, 1, 2):
            raise RuntimeError("voice server sent the wrong format")
        return clean_wav(w.readframes(w.getnframes()))


last_voice_source = ""   # "chatterbox", "kokoro" or "say": which voice made the last sentence


def synthesize_pcm(cfg: dict, text: str, tone: str | None = None) -> bytes:
    return synthesize(cfg, text, tone)[44:]


def synthesize(cfg: dict, text: str, tone: str | None = None) -> bytes:
    """Chatterbox first (if chosen), then Kokoro, then the Mac's own voice."""
    global last_voice_source
    vid = current_voice()
    if cfg["tts"] == "chatterbox":
        try:
            url = (cfg.get("chatterbox_url") or "http://127.0.0.1:8768/tts") + "?voice=" + vid
            # ~2.5 s for a short sentence, a little more for long ones; then Kokoro takes over
            wav = _wav_from(url, voice_text(text, tone), timeout=2.5 + 0.04 * len(text))
            last_voice_source = "chatterbox"
            return wav
        except urllib.error.HTTPError as e:
            if e.code != 503:   # 503 = still loading (Kokoro this once, quietly)
                log(f"chatterbox error {e.code}; using Kokoro")
        except Exception as e:   # server down or slow
            log(f"chatterbox unavailable ({e.__class__.__name__}); using Kokoro")
        cfg = {**cfg, "tts": "kokoro"}
    text = strip_tags(text)
    if cfg["tts"] == "kokoro":
        try:
            kv = KOKORO_FOR.get(vid, "af_heart")
            speed = KOKORO_SPEED.get(tone or "", 1.0)
            url = (cfg.get("kokoro_url") or "http://127.0.0.1:8766/tts") + f"?voice={kv}&speed={speed}"
            wav = _wav_from(url, text, timeout=6)
            last_voice_source = "kokoro"
            return wav
        except Exception as e:   # server down or slow: the Mac's own voice instead
            log(f"kokoro unavailable ({e.__class__.__name__}); using the Mac voice")
        cfg = {**cfg, "tts": "say"}
    last_voice_source = "say"
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "reply.wav"
        if cfg["tts"] == "say":
            cmd = ["say", "-o", str(out), "--file-format=WAVE", f"--data-format=LEI16@{SAMPLE_RATE}"]
            if cfg.get("voice"):
                cmd += ["-v", cfg["voice"]]
            subprocess.run(cmd + ["--", text], check=True, capture_output=True)   # "--": text is never an option
        else:
            subprocess.run(cfg["tts_cmd"].replace("{out}", shlex.quote(str(out))), shell=True,
                           input=text, text=True, check=True, capture_output=True)
        with wave.open(str(out), "rb") as w:
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (SAMPLE_RATE, 1, 2):
                raise RuntimeError("voice output must be 16 kHz mono 16-bit")
            return clean_wav(w.readframes(w.getnframes()))


# What Puffs' own drawings cost (it calls OpenAI's images API itself and stops reading at the picture's end, before
# the usage block), counted at a fixed estimate per finished drawing so the month's $15 meter sees them:
DRAW_USD_ANIMATED = 0.0323   # measured: the 23 Dec fox test, same model and settings (464 px, 9 frames, low)
DRAW_USD_STILL = 0.0323      # NOT measured: OpenAI's price page gives tokens, not a per-image price for 1024 px low;
                             # the animated figure stands in until one still's usage is read
DRAW_LEDGER = None           # live voice's month count (puffs_live.ledger), set at start
_DRAWN = re.compile(r'^\S+ \S+ \+\d+s drawing (\(animated\) )?".*": drawn, ', re.M)
# A change to a drawing (29 Dec): OpenAI's own count of it, read once it's on the screen (firmware draw.c paid), or "not read"
_PAID = re.compile(r'^\S+ \S+ \+\d+s drawing paid: (?:still|moving) change, (?:text (\d+) image (\d+) out (\d+)|not read)', re.M)
EDIT_USD_IN_TEXT, EDIT_USD_IN_IMAGE, EDIT_USD_OUT = 5e-6, 8e-6, 30e-6   # a token each, gpt-image-2.6-flare (29 Dec)
DRAW_USD_CHANGE = 0.045      # NOT measured: a drawing's and the picture sent with it, for one whose count wasn't read
_drawn_seen: list = []       # lines already counted (a push could repeat one)


def drawing_usd(text: str) -> float:
    """The estimated cost of the drawings finished in these log lines, each counted once."""
    usd = 0.0
    for m in _DRAWN.finditer(text or ""):
        line = text[m.start():text.find("\n", m.start())]
        if line in _drawn_seen:
            continue
        _drawn_seen.append(line)
        del _drawn_seen[:-50]
        usd += DRAW_USD_ANIMATED if m.group(1) else DRAW_USD_STILL
    for m in _PAID.finditer(text or ""):
        line = text[m.start():].split("\n", 1)[0]
        if line in _drawn_seen:
            continue
        _drawn_seen.append(line)
        usd += DRAW_USD_CHANGE if m.group(1) is None else \
            int(m.group(1)) * EDIT_USD_IN_TEXT + int(m.group(2)) * EDIT_USD_IN_IMAGE + int(m.group(3)) * EDIT_USD_OUT
    return usd


_LOOKED = re.compile(r"^\S+ \S+ \+\d+s place ahead: looked up here, .*?, \$(\d+\.\d{3}), ", re.M)


def lookup_usd(text: str) -> float:
    """What Puffs' own searches in these log lines cost (firmware ready_place.c), each counted once."""
    usd = 0.0
    for m in _LOOKED.finditer(text or ""):
        line = text[m.start():].split("\n", 1)[0]
        if line not in _drawn_seen:
            _drawn_seen.append(line)
            usd += float(m.group(1))
    return usd


def draw_frame(subject: str, animated: bool = False) -> bytes:
    """An R frame's JSON asking the keychain to draw (talk.c reads "draw", and "animated" for a moving one)."""
    return json.dumps({"draw": subject, **({"animated": True} if animated else {})}).encode()


def clean_result(meta: dict) -> dict:
    """What the keychain gets in its R frame: a known state and a short line."""
    state = meta.get("state") if meta.get("state") in RESULT_STATES else "idle"
    return {"state": state, "show": device_text(short_line(str(meta.get("show") or ""))) or "",
            "done": bool(meta.get("done", True))}


def log_activity(cfg: dict, what: str, result: str) -> None:
    """One line per thing Puffs did, in <vault>/Log.md, for a day in review."""
    now = dt.datetime.now().astimezone()
    path = Path(cfg["vault"]) / cfg["folder"] / "Log.md"
    path.parent.mkdir(parents=True, exist_ok=True)
    new = not path.exists()
    with open(path, "a", encoding="utf-8") as f:
        if new:
            f.write("---\ntype: puffs-log\ntags: [puffs]\n---\n# Puffs activity log\n")
        f.write(f"- {now:%Y-%m-%d %H:%M} · {what.strip()} → {result.strip()}\n")


def log_exchange(cfg: dict, question: str, answer: str) -> None:
    now = dt.datetime.now().astimezone()
    folder = Path(cfg["vault"]) / cfg["folder"] / "Conversations"
    folder.mkdir(parents=True, exist_ok=True)
    readme = folder / "README.md"
    if not readme.exists():
        readme.write_text("---\nsource: puffs-keychain\ncanonical: false\n---\n# Puffs keychain chats\n\n"
                          "Casual talk with the Puffs keychain, often the kids playing with it. Kept as a "
                          "backup, but these are **not facts about the owner**: don't treat anything here as "
                          "true or decided. Things the owner asked Puffs to do (list items, notes, drafts) are "
                          "saved where they belong, not here.\n", encoding="utf-8")
    path = folder / f"{now:%Y-%m-%d}.md"
    if not path.exists():
        path.write_text(f"---\ntype: puffs-conversation\ndate: {now:%Y-%m-%d}\n"
                        f"source: puffs-keychain\ncanonical: false   # casual chat, often the kids: not facts\n"
                        f"tags: [puffs]\n---\n# Puffs conversations, {now:%A, %B} {now.day}\n",
                        encoding="utf-8")
    with open(path, "a", encoding="utf-8") as f:
        provider = "OpenAI" if "openai" in (cfg.get("brain"), cfg.get("said_by")) or cfg.get("provider") == "gpt" else "Claude"
        f.write(f"\n**{puffs_sync.fmt_time(now)}, you:** {question}\n\n**{provider}:** {answer}\n")


# ------------------------------------------------------------------ Mac jobs

class Jobs:
    """Background jobs on the Mac that the keychain shows as "working".

    Start one with  puffs_bridge.py run -- <command>  (or POST /task).
    Jobs that never report back are dropped after job_timeout_minutes.
    """

    def __init__(self, timeout_s: float = 6 * 3600):
        self._jobs: dict[str, dict] = {}
        self._lock = threading.Lock()
        # the last finished job, so the keychain can say "done" without being asked
        self.finished_seq = 0
        self.finished: dict | None = None
        self.on_done = None
        self.timeout_s = timeout_s

    def start(self, job_id: str, name: str) -> None:
        with self._lock:
            self._jobs[job_id] = {"name": name[:40], "started": time.time()}

    def done(self, job_id: str) -> None:
        with self._lock:
            job = self._jobs.pop(job_id, None)
            if job:
                self.finished_seq += 1
                self.finished = {"seq": self.finished_seq, "show": short_line("Done: " + job["name"])}
        if job and self.on_done:
            self.on_done(job["name"])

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
    out = {"tasks": jobs.running(), "weather": None, "suggestion": None,
           "done": device_text_dict(jobs.finished)}
    out.update(extras or {})
    return out


STATUS_HOLD_MAX_S = 55      # the keychain waits this plus a margin; well under the signature's 120 s
STATUS_HOLD_STEP_S = 0.5    # how often a held /status looks again (Mac side only: no radio)


def hold_seconds(query: dict) -> int:
    """?wait=N on GET /status: hold the answer up to N seconds (0 = answer now, as before)."""
    try:
        return max(0, min(int((query.get("wait") or ["0"])[0]), STATUS_HOLD_MAX_S))
    except ValueError:
        return 0


def status_key(payload: dict) -> str:
    """What the keychain shows from /status, as a short key: a held answer goes out when it
    changes. A running job's seconds tick every second and the keychain doesn't show them,
    so they're left out (else every hold would end at once)."""
    shown = {k: v for k, v in payload.items() if k not in ("v", "held")}
    shown["tasks"] = [t.get("name") for t in payload.get("tasks") or []]
    return hashlib.sha256(json.dumps(shown, sort_keys=True, default=str).encode()).hexdigest()[:12]


def device_text_dict(d: dict | None) -> dict | None:
    return {k: device_text(v) if isinstance(v, str) else v for k, v in d.items()} if d else None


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


# ------------------------------------------------------- live captions

class LiveCaption:
    """Rough captions while you're still talking. As the question streams in,
    whisper re-reads the audio so far about once a second (on the Mac, like
    the final transcript) and the keychain polls GET /partial for it. It
    stops the moment you let go, so the real transcript isn't slowed down."""

    def __init__(self, cfg: dict, transcriber=None, every: float = 0.9):
        self.cfg = cfg
        self.transcribe = transcriber or (lambda path: puffs_sync.transcribe(cfg, path))
        self.every = every
        self._lock = threading.Lock()
        self._sessions: dict[str, dict] = {}

    def start(self, sid: str) -> None:
        if not sid:
            return
        st = {"pcm": bytearray(), "text": "", "done": False, "t": time.time()}
        with self._lock:
            for k in [k for k, v in self._sessions.items() if time.time() - v["t"] > 120]:
                del self._sessions[k]   # forget old asks
            self._sessions[sid] = st
        threading.Thread(target=self._loop, args=(st,), daemon=True).start()

    def feed(self, sid: str, data: bytes) -> None:
        st = self._sessions.get(sid)
        if st is not None:
            st["pcm"] += data

    def stop(self, sid: str) -> None:
        st = self._sessions.get(sid)
        if st is not None:
            st["done"] = True

    def text(self, sid: str) -> str:
        st = self._sessions.get(sid)
        return st["text"] if st else ""

    def _loop(self, st: dict) -> None:
        done_upto = 0
        while not st["done"]:
            time.sleep(self.every)
            pcm = bytes(st["pcm"][44:])          # skip the keychain's WAV header
            pcm = pcm[: len(pcm) & ~1]
            if st["done"] or len(pcm) - done_upto < 16000:   # wait for 0.5 s more audio
                continue
            done_upto = len(pcm)
            try:
                with tempfile.NamedTemporaryFile(suffix=".wav") as f:
                    f.write(puffs_sync.wav_header(len(pcm), 16000) + pcm)
                    f.flush()
                    text = self.transcribe(Path(f.name))
            except Exception as e:  # captions are a nicety; never break the ask
                log(f"caption skipped: {e}")
                continue
            if not st["done"] and text:
                st["text"] = echo_line(text)


# ------------------------------------------------------------------ server

def switch_state(brain, shown: bool = False) -> dict | None:
    """Which company's model Puffs runs on, and whether GPT can be picked, for the Mac app and the keychain."""
    s = getattr(brain, "switch", None)
    return None if not s else s.on_puffs.show(s.state()) if shown else s.state()   # shown: what Puffs has (the Mac app)


def features(cfg: dict, watcher=None, sonos=None, cameras=None) -> dict:
    """What this running bridge has switched on, for the Mac app (18 Dec). Cheap:
    no network calls, only what the bridge already holds."""
    cam = None
    if cameras is not None:
        cam = {"count": len(getattr(getattr(cameras, "google", None), "_names", {}) or {}),
               "paused_min": max(0, int((getattr(cameras, "muted_until", 0) - time.time()) / 60))}
    return {"cameras": cam,
            "watch": watcher is not None,
            "sonos": {"rooms": len(getattr(sonos, "zones", None) or [])} if sonos is not None else None,
            "long_jobs": False,   # Mac jobs are gone (30 Dec); an app from before that can't read /health without it
            "away": bool(cfg.get("away_key")) and bool(cfg.get("away", True)),
            "tts": cfg.get("tts", "say"), "brain": cfg.get("brain", "api")}


def make_handler(cfg: dict, brain: Brain, jobs: Jobs | None = None, weather: Weather | None = None,
                 live: LiveCaption | None = None, watcher=None, sonos=None, cameras=None, live_link=None, mynotes=None):
    lock = threading.Lock()   # one question at a time
    jobs = jobs or Jobs()
    live = live or LiveCaption(cfg)

    _watch_lines: dict = {}   # the fixed spoken lines, made once

    class Handler(http.server.BaseHTTPRequestHandler):
        timeout = 30   # a stalled client can't hold a thread forever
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
            got = self.headers.get("X-Puffs-Token", "").encode("utf-8", "replace")
            ok = len(tok) >= 16 and hmac.compare_digest(got, tok.encode())
            if ok:
                remember_board_ip(self.client_address[0])
            return ok

        def _sealed_home(self) -> bool:
            """Signed and sealed both ways, by the keychain at home: never the plain token, never the away port."""
            return self._authorized() and getattr(self, "_session", None) is not None and \
                self.client_address[0] not in ("127.0.0.1", "::1")

        def do_GET(self):
            path, _, query = self.path.partition("?")
            if path == "/test/heard" and self.client_address[0] in ("127.0.0.1", "::1"):
                return self._reply(200, json.dumps({"mode": test_mock_mode(), "heard": TEST_HEARD[-50:]}).encode(),
                                   "application/json")
            if path == "/api/shot":   # Mac tools only: has the keychain's screenshot come in (puffs_shot.py)
                if not puffs_ota_relay.is_local(self.client_address[0]):
                    return self._reply(403, b"the Mac itself only")
                if not puffs_ota_relay.signed_ok(self.headers, "GET", self.path, False, cfg["token"]):
                    return self._reply(401, b"not signed")
                return self._reply(200, json.dumps(puffs_shot.status()).encode(), "application/json")
            if path == "/api/ota-relay":   # Mac tools only: the staged build and the keychain's reports
                code, body = puffs_ota_relay.status(self.client_address[0], self.path, self.headers, cfg["token"])
                return self._reply(code, json.dumps(body).encode(), "application/json")
            if path == "/ble/next":   # PuffsBar only (this Mac): signed nudges to carry over Bluetooth
                if self.client_address[0] not in ("127.0.0.1", "::1"):
                    return self._reply(403, b"this Mac only")
                code, body = puffs_ble.take(urllib.parse.parse_qs(query))
                return self._reply(code, json.dumps(body).encode(), "application/json")
            if path == "/health" and self.client_address[0] in ("127.0.0.1", "::1"):   # bridge.sh, the single-instance check
                month = provider_month_usd(cfg, brain)
                # the panel's extras only while it's open (?panel=1); what needs a person always (the menu bar dot)
                more = {"panel": puffs_panel.panel(cfg, cameras)} if urllib.parse.parse_qs(query).get("panel") == ["1"] else {}
                return self._reply(200, json.dumps({"ok": True, "pid": os.getpid(),
                                                    "up_s": round(time.time() - STARTED),
                                                    "month_usd": month_usd(cfg, brain),
                                                    "provider_month_usd": month,
                                                    "warnings": puffs_panel.warnings(cfg, cameras, month),
                                                    "openai_sees": puffs_panel.consents(cfg), **more,
                                                    "build": build_line(),
                                                    "keychain_s": round(time.time() - _board_seen) if _board_seen else -1,
                                                    "model": switch_state(brain, True),
                                                    "talk": live_link.talk() if live_link else None,   # tools/puffs_talk.py
                                                    "live": live_link.can if live_link else None,   # may a live call be about a video or an alert?
                                                    "features": features(cfg, watcher, sonos, cameras)}).encode(),
                                   "application/json")
            if path == "/live/kit":   # the key, for GPT calls while the Mac is off (21 Dec)
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                if live_link is None:
                    return self._reply(410, b"{}", "application/json")
                code, body = live_link.kit((urllib.parse.parse_qs(query).get("have") or [""])[0][:32])
                return self._reply(code, body, "application/json")
            if path == "/place/ready":   # the place found for after today's event, for a talk with the Mac off (31 Dec): never two searches
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                code, body = live_link.place() if live_link else (204, b"")
                return self._reply(code, body, "application/json")
            if path == "/mail/kit":   # Fastmail's own two sign-ins for Puffs, for calls while the Mac is off (29 Dec)
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                import puffs_fastmail_kit
                code, body = puffs_fastmail_kit.kit(cfg, (urllib.parse.parse_qs(query).get("have") or [""])[0][:32])
                return self._reply(code, body, "application/json")
            if path == "/map/kit":   # Mapbox's token and home's address, for the calendar card's map and drive time (30 Dec)
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                import puffs_mapbox_kit
                code, body = puffs_mapbox_kit.kit(cfg, (urllib.parse.parse_qs(query).get("have") or [""])[0][:32])
                return self._reply(code, body, "application/json")
            if path == "/sonos/kit":   # Sonos' sign-in, handed to the keychain once (puffs_sonos_signin.py)
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                import puffs_sonos_signin
                code, body = puffs_sonos_signin.kit((urllib.parse.parse_qs(query).get("have") or [""])[0][:32])
                return self._reply(code, body, "application/json")
            if path == "/camera/kit":   # Google's sign-in, for camera alerts while the Mac is off (22 Dec)
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                if cameras is None:
                    return self._reply(410, b"{}", "application/json")
                code, body = cameras.kit((urllib.parse.parse_qs(query).get("have") or [""])[0][:32])
                return self._reply(code, body, "application/json")
            if path == "/mynotes":   # the keychain's copy of the Puffs notes, for answers with the Mac off (29 Dec)
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                code, body, kind = mynotes.get(urllib.parse.parse_qs(query)) if mynotes else (404, b"", "text/plain")
                return self._reply(code, body, kind)
            if path not in ("/status", "/partial", "/voices", "/watch", "/watch/say", "/ota/image", "/place/map", "/draw/test",
                            "/face/profiles") + MUSIC_GET + CAMERA_GET:
                return self._reply(404, b"not found")
            if not self._authorized():
                return self._reply(401, b"bad token")
            if path.startswith("/music"):
                return self._music("GET", path, urllib.parse.parse_qs(query))
            if path.startswith("/watch"):
                return self._watch("GET", path, urllib.parse.parse_qs(query))
            if path.startswith("/camera"):
                return self._camera(path, urllib.parse.parse_qs(query))
            if path == "/place/map":   # a place card's map, "card" (the strip) or "full" (puffs_place.py)
                q = urllib.parse.parse_qs(query)
                places = getattr(getattr(brain, "tools", None), "places", None)
                data = places.picture((q.get("id") or [""])[0], (q.get("s") or [""])[0]) if places else None
                return self._reply(200, data, "image/jpeg") if data else self._reply(404, b"no map")
            if path == "/face/profiles":   # the face profiles' text (firmware voicechat.c fetches it onto the card)
                return self._reply(200, face_profiles()[1], "text/plain")
            if path == "/draw/test":   # the drawing test's sample GIF, in pieces (tools/puffs_draw_test.py; never OpenAI)
                code, data = draw_test_piece(urllib.parse.parse_qs(query))
                return self._reply(code, data, "image/gif")
            if path == "/ota/image":   # the keychain fetches a staged build in pieces (puffs_ota_relay.py)
                code, data = puffs_ota_relay.chunk(urllib.parse.parse_qs(query))
                return self._reply(code, data, "application/octet-stream")
            if path == "/voices":
                body = {"current": current_voice(), "voices": [{"id": i, "name": n} for i, n, _ in VOICES]}
                return self._reply(200, json.dumps(body).encode(), "application/json")
            if path == "/partial":   # live caption of the question being asked
                sid = urllib.parse.parse_qs(query).get("s", [""])[0]
                return self._reply(200, tail_caption(device_text(live.text(sid))).encode())
            switch = getattr(brain, "switch", None)
            if switch and path == "/status" and getattr(self, "_session", None) is not None:   # Puffs' own are signed; the Mac's tools aren't it
                switch.on_puffs.heard(urllib.parse.parse_qs(query))
            def build() -> dict:
                extras = {"suggestion": device_text(todays_suggestion(cfg)),
                          "model": "gpt" if cfg.get("provider") == "gpt" else "claude",   # the main switch
                          "live": live_link.can if live_link else None}   # what a live call may be about (Tell Puffs)
                pick = switch.on_puffs.offer() if switch else None   # "Runs on" in the Mac app, for Puffs to take
                if pick:
                    extras["pick"] = pick
                shot_id, shot_screen = puffs_shot.offer()   # a screenshot asked for on the Mac, offered once (sent back as /shot/part)
                if shot_id:
                    extras["shot"] = shot_id
                    if shot_screen:
                        extras["shot_screen"] = shot_screen
                if face_profiles()[0]:   # the face profiles' stamp: a new one is fetched (/face/profiles)
                    extras["fp"] = face_profiles()[0]
                if puffs_ota_relay.offer():   # a staged build for the keychain to fetch (it can't be sent to it)
                    extras["ota"] = puffs_ota_relay.offer()
                if cameras is not None:   # the newest camera event, fresh: the Mac's poke can't reach the keychain
                    p = cameras.pending()
                    if p.get("id") and p.get("age_s", 999) <= 60:
                        extras["camera"] = p["id"]
                    extras["mutes"] = cameras.mutes_out()   # changed on the Mac: a held check-in ends with it
                if weather:
                    extras["weather"] = weather.for_device()
                mn = mynotes.offer() if mynotes else ""   # the notes copy's stamp, or "off": erase it (puffs_mynotes.py)
                if mn:
                    extras["mn"] = mn
                dr = live_link.status_draw() if live_link else None
                if dr:   # a drawing asked as a call closed (puffs_live_link.py): drawn now, not at the next call
                    extras["draw"] = dict(dr, subject=device_text(dr["subject"]))
                return status_payload(jobs, extras)
            # The Mac speaks up (19 Dec: option 4): with ?wait=N&v=<key> the answer is held until
            # something the keychain shows changes, or N seconds pass, so a resting keychain asks about
            # once a minute instead of every 5 to 20 s, and hears of a camera event within a second.
            q = urllib.parse.parse_qs(query)
            wait = hold_seconds(q)
            puffs_vnotes.waiting((q.get("notes") or [""])[0])   # voice notes on its card that this Mac hasn't fetched
            if live_link:
                live_link.status_seen((q.get("v") or [""])[0][:16])
            told = (q.get("p") or [None])[0]     # the month's sum it paid OpenAI itself; none in a held ask: an older keychain
            if DRAW_LEDGER is not None and (told or wait):
                DRAW_LEDGER.heard(told)
            body = build()
            if wait:
                seen, until = (q.get("v") or [""])[0][:16], time.time() + wait
                while status_key(body) == seen and time.time() < until:
                    time.sleep(STATUS_HOLD_STEP_S)
                    body = build()
                body["held"] = True
            body["v"] = status_key(body)
            if told and DRAW_LEDGER is not None:
                body["oa"] = DRAW_LEDGER.heard(told)   # as it is now, after the wait (not in v: a talk's seconds would end every hold)
            if live_link:
                live_link.status_sent(body["v"], "draw" in body)
            self._reply(200, json.dumps(body).encode(), "application/json")

        def do_POST(self):
            if self.path == "/task":
                return self._task()
            if self.path.partition("?")[0] == "/api/ota-relay":   # Mac tools only (puffs_ota_relay.py)
                code, body = puffs_ota_relay.stage(self.client_address[0], self.path, self.headers, self.rfile, cfg["token"])
                log(f"ota relay: {code}" + (f", {body['bytes'] // 1024} KB staged for the keychain" if "bytes" in body else ""))
                return self._reply(code, json.dumps(body).encode(), "application/json")
            if self.path.partition("?")[0] == "/api/shot":   # Mac tools only: ask the keychain for its screen
                if not puffs_ota_relay.is_local(self.client_address[0]):
                    return self._reply(403, b"the Mac itself only")
                if not puffs_ota_relay.signed_ok(self.headers, "POST", self.path, False, cfg["token"]):
                    return self._reply(401, b"not signed")
                scr = (urllib.parse.parse_qs(self.path.partition("?")[2]).get("screen") or [""])[0]
                sid = puffs_shot.arm(scr)
                if not sid:
                    return self._reply(409, json.dumps({"id": 0, "why": "unknown screen, or night (9:30 PM-7 AM)"}).encode(),
                                       "application/json")
                log("screenshot: asked for" + (f" ({scr})" if scr else "") + ", sent with the next check-in")
                return self._reply(200, json.dumps({"id": sid}).encode(), "application/json")
            if self.path.partition("?")[0] == "/shot/part":   # the keychain: a strip of its screen
                if not self._authorized():
                    return self._reply(401, b"bad token")
                n = content_length(self.headers, 128 * 1024)
                if n is None:
                    return self._reply(413, b"too big")
                code, msg = puffs_shot.part(urllib.parse.parse_qs(self.path.partition("?")[2]), self.rfile.read(n))
                if msg in ("saved", "strips missing") or msg.startswith("not saved"):
                    log(f"screenshot: {msg}")
                return self._reply(code, msg.encode())
            if self.path.partition("?")[0] == "/api/selftest":   # silent checks of a spoken request's lookup (puffs_selftest.py)
                if not puffs_ota_relay.is_local(self.client_address[0]):
                    return self._reply(403, b"the Mac itself only")
                if not puffs_ota_relay.signed_ok(self.headers, "POST", self.path, False, cfg["token"]):
                    return self._reply(401, b"not signed")
                if live_link is None or not getattr(live_link, "selftest", None):
                    return self._reply(409, json.dumps({"stopped": "live voice is off"}).encode(), "application/json")
                q = urllib.parse.parse_qs(self.path.partition("?")[2])
                cases = [c for c in (q.get("cases") or [""])[0].split(",") if c]
                try:
                    times = int((q.get("times") or ["1"])[0])
                except ValueError:
                    return self._reply(400, b"times: a number")
                if (q.get("dictation") or [""])[0]:   # silent dictation timings (puffs_selftest_dictation)
                    if not getattr(live_link, "dictation", None):
                        return self._reply(409, json.dumps({"stopped": "live voice is off"}).encode(), "application/json")
                    res = live_link.dictation(cases, (q.get("dictation") or ["low"])[0])
                    log(f"selftest dictation: {len(res['results'])} cases, ${res['usd']:.3f}" +
                        (f", stopped: {res['stopped']}" if res["stopped"] else ""))
                    return self._reply(200, json.dumps(res).encode(), "application/json")
                import puffs_selftest
                res = live_link.selftest(cases, times)
                log(f"selftest: {len(res['results'])} checks, ${res['usd']:.3f}" + (f", stopped: {res['stopped']}" if res["stopped"] else "") +
                    " " + json.dumps(puffs_selftest.summary(res)))
                return self._reply(200, json.dumps(res).encode(), "application/json")
            if self.path.partition("?")[0] == "/api/rekey":   # the link password swap: a Mac tool only (puffs_rekey.py)
                if not puffs_ota_relay.is_local(self.client_address[0]):
                    return self._reply(403, b"the Mac itself only")
                if not puffs_ota_relay.signed_ok(self.headers, "POST", self.path, False, cfg["token"]):
                    return self._reply(401, b"not signed")
                if TEST_ONLY or not CONFIG_FILE or not _board_ip:
                    return self._reply(409, json.dumps({"ok": False, "step": "no keychain seen yet"}).encode(), "application/json")
                import puffs_rekey
                bk = (urllib.parse.parse_qs(self.path.partition("?")[2]).get("backup") or [""])[0]
                try:
                    out = puffs_rekey.rekey(cfg, _board_ip, CONFIG_FILE, log=log, backup=bk, write=not bk)
                except Exception as e:   # always an answer (22 Dec: the tool got a closed connection)
                    out = {"ok": False, "step": f"rekey failed ({type(e).__name__})"}
                log(f"rekey: {out['step']}")
                return self._reply(200 if out["ok"] else 502, json.dumps(out).encode(), "application/json")
            if self.path.partition("?")[0] == "/model":   # the main switch: the Mac app and the keychain
                if not self._authorized():        # on this Mac too: a web page could post here otherwise
                    return self._reply(401, b"bad token")
                which = {"claude": "api", "gpt": "openai"}.get(
                    (urllib.parse.parse_qs(self.path.partition("?")[2]).get("use") or [""])[0])
                switch = getattr(brain, "switch", None)
                if not switch or not which:
                    return self._reply(400, b"use must be claude or gpt")
                if getattr(self, "_session", None) is None and self.client_address[0] in ("127.0.0.1", "::1"):   # the Mac app
                    out = switch.from_app(which)
                    if switch.on_puffs.offer():
                        puffs_ble.nudge("check")   # a resting keychain hears it over Bluetooth (docs/BLE.md)
                    return self._reply(200, json.dumps(out).encode(), "application/json")
                switch.on_puffs.handed("gpt" if which == "openai" else "claude")
                say = switch.choose(which)
                return self._reply(200, json.dumps({**switch_state(brain), "say": say}).encode(), "application/json")
            if self.path == "/test/mock" and self.client_address[0] in ("127.0.0.1", "::1"):
                try:
                    req = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0) or 0)) or b"{}")
                except ValueError:
                    return self._reply(400, b"bad json")
                TEST_MOCK["mode"] = str(req.get("mode", ""))[:16]
                TEST_MOCK["slow"] = float(req.get("slow", 0) or 0)
                TEST_MOCK["until"] = time.time() + 60 * float(req.get("minutes", 30))
                if req.get("clear"):
                    TEST_HEARD.clear()
                log(f"test mode: {TEST_MOCK['mode'] or 'off'}" + (f", {TEST_MOCK['slow']:.0f}s slow" if TEST_MOCK["slow"] else ""))
                return self._reply(200, b"{}", "application/json")
            if self.path == "/api/music-bench" and self.client_address[0] in ("127.0.0.1", "::1"):   # this Mac only
                MUSIC_BENCH["armed"] = True   # Puffs runs it when Music is up and idle (only a build with the bench has it)
                log("music bench: armed, told at the keychain's next battery.log push")
                return self._reply(200, b"{}", "application/json")
            if self.path == "/api/screen-pass" and self.client_address[0] in ("127.0.0.1", "::1"):   # tools/screen_pass.py
                try:   # {"rounds": N}: a soak, the same steps N times (19 Dec)
                    rounds = int(json.loads(self.rfile.read(content_length(self.headers, 256) or 0) or b"{}").get("rounds", 1))
                except (ValueError, AttributeError):
                    rounds = 1
                SCREEN_PASS["armed"] = max(1, min(rounds, 20))
                log(f"screen pass: armed ({SCREEN_PASS['armed']} round(s)), told at the keychain's next battery.log push")
                return self._reply(200, b"{}", "application/json")
            if self.path.startswith("/vnote/"):   # a voice note was saved, or a to-do ticked, on Puffs (puffs_vnotes.py)
                if not self._authorized():
                    return self._reply(401, b"bad token")
                path, _, query = self.path.partition("?")
                return self._reply(*puffs_vnotes.heard(cfg, path, urllib.parse.parse_qs(query)))
            if self.path == "/batlog":   # the keychain: its newest battery.log lines (puffs_sync.append_battery_log)
                if not self._authorized():
                    return self._reply(401, b"bad token")
                n = content_length(self.headers, 16384)
                if not n or n < 0:
                    return self._reply(400, b"no lines")
                body = self.rfile.read(n)
                try:
                    ok = puffs_sync.append_battery_log(body)
                except OSError:              # not let into the folder yet: the keychain keeps its lines, and its card has all of them
                    return self._reply(503, b"later")
                if not ok:
                    return self._reply(400, b"not lines")
                lines = body.decode("utf-8", "replace")
                FORCE_SEEN(lines)            # presses to learn from (puffs_forcefit.py)
                old = DRAW_LEDGER is not None and not DRAW_LEDGER.puffs_own   # one that counts its own says so (Daily.heard): never twice
                usd = drawing_usd(lines)
                if usd and old:              # an older keychain pays OpenAI for its drawings itself: into the month's meter
                    DRAW_LEDGER.spend(usd)
                    log(f"drawings: about ${usd:.4f} added to this month's OpenAI count (estimate)")
                usd = lookup_usd(lines)
                if usd and old:
                    DRAW_LEDGER.spend(usd)
                    log(f"place ahead: ${usd:.3f} of Puffs' own search added to this month's OpenAI count")
                go = SCREEN_PASS.pop("armed", False)   # once (firmware/main/screen_pass.c)
                if go:
                    log("screen pass: sent to the keychain")
                if go:
                    return self._reply(200, b"ok selftest" + (b" %d" % go if go > 1 else b""))
                if MUSIC_BENCH.pop("armed", False):   # once; a screen pass goes first, the bench at the next push
                    log("music bench: sent to the keychain")
                    return self._reply(200, b"ok bench")
                return self._reply(200, puffs_forcefit.answer(lines) or b"ok")
            if self.path == "/ota/report":   # the keychain: how fetching a staged build went
                if not self._authorized():
                    return self._reply(401, b"bad token")
                n = content_length(self.headers, 4096)
                code, data = puffs_ota_relay.report(self.rfile.read(n) if n and n > 0 else b"")
                r = puffs_ota_relay._reports[-1] if code == 200 and puffs_ota_relay._reports else {}
                log(f"ota: keychain {r.get('state', '?')}" + (f" ({r['why']})" if r.get("why") else ""))
                return self._reply(code, data, "application/json")
            if self.path.partition("?")[0] == "/live/found":   # how the keychain's own search for music went
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                n = content_length(self.headers, 8192)
                body = self.rfile.read(n) if n and n > 0 else b""
                code, body = live_link.finder.answer(body) if live_link else (404, b"{}")
                return self._reply(code, body, "application/json")
            if self.path.partition("?")[0] == "/household":   # Puffs' camera notes, for the clips and the Mac's own calls
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                n = content_length(self.headers, 16384)
                code, body = puffs_household.take(self.rfile.read(n) if n and n > 0 else b"", getattr(cameras, "notes", None))
                return self._reply(code, body, "application/json")
            if self.path == "/mynotes/asks":   # asked to remember or forget with the Mac off: into Memory.md (puffs_mynotes.py)
                if not self._sealed_home():
                    return self._reply(403, b"sealed, from the home network only")
                n = content_length(self.headers, 32 * 1024)
                code, body = mynotes.asks(self.rfile.read(n) if n and n > 0 else b"") if mynotes else (404, b"{}")
                return self._reply(code, body, "application/json")
            if self.path.partition("?")[0] == "/live/call":
                return self._live_call(urllib.parse.parse_qs(self.path.partition("?")[2]))
            if self.path.partition("?")[0] == "/live/again":   # "say that again?" in the call's voice: "<n> words\n" + PCM
                if not self._authorized():
                    return self._reply(401, b"bad token")
                if live_link is None:
                    return self._reply(404, b"live voice is off")
                q = urllib.parse.parse_qs(self.path.partition("?")[2])
                skip = {int(x) for x in ",".join(q.get("skip") or [""]).split(",") if x.strip().isdigit()}
                try:
                    body = live_link.again((q.get("voice") or [""])[0], skip, (q.get("text") or ["0"])[0] == "1")
                except OSError:
                    body = b""
                return self._reply(200 if body else 404, body, "application/octet-stream")
            if self.path.partition("?")[0] == "/live/hello":   # a GPT voice says hello, for Settings (16 kHz PCM, made once)
                if not self._authorized():
                    return self._reply(401, b"bad token")
                if live_link is None:
                    return self._reply(404, b"live voice is off")
                try:
                    pcm = live_link.hello((urllib.parse.parse_qs(self.path.partition("?")[2]).get("voice") or [""])[0])
                except (puffs_live_link.puffs_live.LiveError, OSError) as e:
                    log(f"live voice: no hello ({e if isinstance(e, puffs_live_link.puffs_live.LiveError) else type(e).__name__})")
                    pcm = b""
                return self._reply(200, pcm, "application/octet-stream")
            if self.path.startswith("/watch/"):
                if not self._authorized():
                    return self._reply(401, b"bad token")
                path, _, query = self.path.partition("?")
                return self._watch("POST", path, urllib.parse.parse_qs(query))
            if self.path.partition("?")[0] in CAMERA_POST:
                if not self._authorized():
                    return self._reply(401, b"bad token")
                path, _, query = self.path.partition("?")
                return self._camera(path, urllib.parse.parse_qs(query))
            if self.path == "/music/test" and sonos is not None and sonos.silent_test is not None:   # the silent test's record (puffs_sonos_test)
                if not self._authorized():           # a made-up record could unmute rooms and empty queues
                    return self._reply(401, b"bad token")
                n = content_length(self.headers, 64 * 1024)
                body = self.rfile.read(n) if n and n > 0 else b""
                return self._reply(200, json.dumps(sonos.silent_test.take(body), separators=(",", ":")).encode(), "application/json")
            if self.path == "/music/first" and sonos is not None:   # the room music starts in first, Puffs' own setting. In the body: no log has it
                if not self._authorized():
                    return self._reply(401, b"bad token")
                n = content_length(self.headers, 512)
                ok = sonos.first_take(self.rfile.read(n) if n and n > 0 else b"")
                return self._reply(200 if ok else 400, b'{"ok": true}' if ok else b"{}", "application/json")
            if self.path.partition("?")[0] in MUSIC_POST:
                if not self._authorized():
                    return self._reply(401, b"bad token")
                path, _, query = self.path.partition("?")
                return self._music("POST", path, urllib.parse.parse_qs(query))
            if self.path.startswith("/voice?"):   # pick a voice; the answer is it saying hello (16 kHz PCM)
                if not self._authorized():
                    return self._reply(401, b"bad token")
                vid = urllib.parse.parse_qs(self.path.partition("?")[2]).get("id", [""])[0]
                names = VOICE_NAMES
                if vid not in names:
                    return self._reply(400, b"unknown voice")
                set_voice(vid)
                log(f"voice: {names[vid]} ({vid})")
                try:   # made once per voice, then served from memory
                    pcm = _previews.get(vid) or (synthesize_pcm(cfg, f"Hey, I'm {names[vid]}! It's so great to meet you!")
                                                 if cfg["tts"] in ("kokoro", "chatterbox") else b"")
                    if pcm and (cfg["tts"] != "chatterbox" or last_voice_source == "chatterbox"):
                        _previews[vid] = pcm   # a Kokoro stand-in isn't kept
                except Exception as e:
                    log(f"voice preview failed: {e.__class__.__name__}")
                    pcm = b""
                return self._reply(200, pcm, "application/octet-stream")
            if self.path != "/ask":
                return self._reply(404, b"not found")
            if not self._authorized():
                return self._reply(401, b"bad token")
            sid = self.headers.get("X-Puffs-Session", "")[:32]
            if test_mock_mode() == "drop":   # tests: the Mac goes away mid-ask
                log("test mode: dropping this ask")
                self.close_connection = True
                try:
                    self.connection.shutdown(2)
                except OSError:
                    pass
                return
            # Incognito on the keychain: no voice at all, so none is made (10 Dec)
            self._silent = self.headers.get("X-Puffs-Silent", "") == "1"
            # a tap in Messages (No / Yes under an alert, 11 Dec): words, not audio
            typed = urllib.parse.unquote(self.headers.get("X-Puffs-Text", ""))[:200].strip()
            if typed:
                self._read_body()
                with lock:
                    self._answer(b"", typed=typed, about=self.headers.get("X-Puffs-Alert", "")[:24])
                return
            live.start(sid)
            try:
                body = self._read_body(lambda data: live.feed(sid, data))
            finally:
                live.stop(sid)   # you let go: the real transcript gets the Mac to itself
            if body is None:
                return self._reply(400, b"bad upload")
            with lock:
                # Ask under an alert (11 Dec): the spoken question is about that alert
                self._answer(body, about=self.headers.get("X-Puffs-Alert", "")[:24])

        # ------------------------------------------------ music (puffs_sonos)
        def _music(self, method: str, path: str, q: dict):
            """The Music app: now playing, rooms, recents, album art, controls."""
            if sonos is None:
                return self._reply(404, b"music is off")
            arg = lambda k: (q.get(k) or [""])[0][:80]
            js = lambda obj: self._reply(200, json.dumps(obj, ensure_ascii=False).encode(), "application/json")
            try:
                if path == "/music/art":
                    s = arg("s") or "140"
                    u = (q.get("u") or [""])[0][:1024]   # the keychain's direct mode: the speaker's own link
                    aid = sonos.art_for_url(u) if u else arg("id")
                    data = sonos.art(aid, s, jpg=arg("f") == "jpg") if aid else None
                    log(f"art: {aid or '(a link)'} size {s} -> " + (f"{len(data)} bytes" if data else
                        f"none ({puffs_sonos.art_why(sonos, aid, s, bool(u))})"))   # 16 Dec: is the keychain asking?
                    if not data:
                        return self._reply(404, b"no picture")
                    n = puffs_sonos.ART_SIZES[s][0]
                    return self._reply(200, data, "application/octet-stream", {"X-Width": str(n), "X-Height": str(n)})
                if method == "POST" and path == "/music/act":
                    a = arg("a")
                    log(f"music: {a}{' ' + arg('v') if arg('v') else ''} (keychain)")
                    if a == "svol":   # one speaker's own volume (the Volume panel)
                        sonos.speaker_volume(urllib.parse.unquote(arg("room")), int(arg("v") or 0))
                    else:
                        num = lambda k, d: int(arg(k)) if arg(k).lstrip("-").isdigit() else d   # noqa: E731
                        sonos.act(a, arg("v") or None, **({"drag": num("g", 0), "came": num("from", -1)} if a == "vol" else {}))
                elif method == "POST" and path == "/music/play":
                    entry, _ = sonos.play_recent(rid=arg("id"), room=arg("room"))   # Puffs' chosen room, if it names one
                    log("music: play one from Recent (keychain)")
                elif method == "POST" and path == "/music/room":
                    if arg("everywhere") == "1":
                        sonos.act("everywhere")
                    elif arg("join") == "1" or arg("leave") == "1":   # the wish itself: sent twice it is the same (30 Dec)
                        sonos.toggle_room(urllib.parse.unquote(arg("name")), want=arg("join") == "1")
                    elif arg("toggle") == "1":   # Speakers page: add or remove a room
                        sonos.toggle_room(urllib.parse.unquote(arg("name")))
                    else:
                        sonos.select(urllib.parse.unquote(arg("name")))
                if path == "/music/recents":
                    return js(music_device(sonos.recents_out(limit=16, play_info=True)))
                if path == "/music/limits":   # the rooms' volume limits alone, from the config: no speaker is asked
                    first = sonos.ask_first_line()   # None: not set, and Puffs isn't told so (it asks then, or keeps what it has)
                    return js({**({} if first is None else {"ask_first": music_text(first)}), "volume_limits": sonos.limits_line(), "groups": "\n".join(music_text(g) for g in sonos.groups_line().split("\n"))})
                if path == "/music/rooms":
                    return js(music_device({"rooms": sonos.rooms(), "everywhere": sonos.everywhere()}))
                return js(music_device(dict(sonos.summary(), hosts=sonos.hosts_known())))
            except puffs_sonos.SonosError as e:
                log(f"music: {e}")   # the details stay here; the glass gets a plain line
                return js({"ok": False, "error": puffs_sonos.friendly(e, path, arg("a"), sonos.room_name())})

        # ------------------------------------------------ cameras (puffs_cameras)
        def _camera(self, path: str, q: dict):
            """Google Home camera alerts: the list, and each clip made once on the Mac
            (H.264 for the pals' decoder, or RGB565 frames like album art)."""
            if cameras is None:
                return self._reply(404, b"cameras are off")
            eid = (q.get("id") or [""])[0][:20]

            def num(k, d=0):
                try:
                    return int((q.get(k) or [d])[0])
                except ValueError:
                    return None
            if path == "/camera/pending":   # a resting keychain's 5-minute check (Wi-Fi off while it rests)
                return self._reply(200, json.dumps(cameras.pending()).encode(), "application/json")
            if path == "/camera/app":
                out = cameras.overview()
                for c in out["cameras"]:
                    c["name"] = device_text(c["name"]) or ""
                for e in out["today"]:
                    e["line"], e["where"] = device_text(e["line"]) or "", device_text(e["where"]) or ""
                return self._reply(200, json.dumps(out).encode(), "application/json")
            if path == "/camera/mute":
                i, m = num("i", -1), num("min", 60)
                ok = i is not None and m is not None and cameras.set_mute(i, m)
                return self._reply(200 if ok else 400, b"{}" if ok else b"bad camera")
            if path == "/camera/pause":
                m = num("min", 60)
                if m is None:
                    return self._reply(400, b"bad minutes")
                cameras.pause(m)
                return self._reply(200, b"{}")
            if path == "/camera/mutes":   # Puffs' mutes and pause (31 Dec); the answer: all of them, the newest of each
                n = content_length(self.headers, 2048)
                try:
                    out = cameras.take_mutes(json.loads(self.rfile.read(n) if n and n > 0 else b""))
                except ValueError:
                    out = None
                return self._reply(400, b"{}") if out is None else self._reply(200, json.dumps(out).encode(), "application/json")
            if path == "/camera/settings":
                ok = cameras.set_setting((q.get("k") or [""])[0], (q.get("on") or ["0"])[0] == "1")
                return self._reply(200 if ok else 400, b"{}" if ok else b"bad setting")
            if path == "/camera/clip":
                data = cameras.clip(eid)
                return self._reply(200, data, "application/octet-stream") if data else self._reply(404, b"no clip")
            if path == "/camera/frame" and (q.get("s") or [""])[0] == "thumb":
                i = (q.get("i") or [""])[0]
                data = cameras.thumb(eid, int(i) if i.isdigit() else None)
                if not data:
                    return self._reply(404, b"no picture")
                n = str(int((len(data) // 2) ** 0.5))
                return self._reply(200, data, "application/octet-stream", {"X-Width": n, "X-Height": n})
            if path == "/camera/frame":
                try:
                    i = int((q.get("i") or ["0"])[0] or 0)
                except ValueError:
                    return self._reply(400, b"bad frame number")
                if (q.get("f") or [""])[0] == "still":   # the alert's one sharp picture, 352 px (18 Dec)
                    data = cameras.still_jpg(eid)
                    return self._reply(200, data, "image/jpeg") if data else self._reply(404, b"no picture yet")
                if (q.get("f") or [""])[0] == "jpg" and (q.get("all") or [""])[0] == "1":   # the rest of the clip, one answer (31 Dec)
                    parts = cameras.frames_from(eid, i)
                    if not parts:
                        return self._reply(404, b"no frame")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header("Content-Length", str(sum(map(len, parts))))
                    self.end_headers()
                    try:
                        for p in parts:
                            self.wfile.write(p)
                    except OSError:   # the keychain hung up part way (a talk, another video): it asks for the rest later
                        self.close_connection = True
                    return None
                if (q.get("f") or [""])[0] == "jpg":   # the keychain decodes it (a raw frame is 8x the bytes)
                    data = cameras.frame_jpg(eid, i)
                    return self._reply(200, data, "image/jpeg") if data else self._reply(404, b"no frame")
                data = cameras.frame(eid, i)
                if not data:
                    return self._reply(404, b"no frame")
                n = str(cameras.size)
                return self._reply(200, data, "application/octet-stream", {"X-Width": n, "X-Height": n})
            out = cameras.latest()
            for e in out["events"]:
                e["line"], e["where"] = device_text(e["line"]) or "", device_text(e["where"]) or ""
            return self._reply(200, json.dumps(out).encode(), "application/json")

        # ------------------------------------------------ watching (puffs_watch)
        def _watch(self, method: str, path: str, q: dict):
            """The keychain's "waiting on you" queue. Puffs never sends mail:
            a yes makes one draft per item, a change replaces it in place."""
            if watcher is None and TEST_ONLY and test_mock_mode() == "guide" and path == "/watch":
                return self._reply(200, json.dumps(GUIDE_WATCH).encode(), "application/json")
            if watcher is None:
                return self._reply(404, b"watching is off")
            iid = (q.get("id") or [""])[0][:40]
            js = lambda obj: self._reply(200, json.dumps(obj, ensure_ascii=False).encode(), "application/json")
            try:
                if path == "/watch":
                    out = watcher.summary()
                    for i in out["items"]:
                        i["title"], i["question"] = device_text(i["title"].replace("·", "-")) or "", device_text(i["question"]) or ""
                    for w in out.get("watches", []):   # the keychain's fonts are ASCII: no boxes for · or — (9 Dec)
                        for k in ("title", "line", "status"):
                            w[k] = device_text(w.get(k)) or ""
                    return js(out)
                if path == "/watch/say":   # a short spoken line (never a draft)
                    what = (q.get("what") or ["q"])[0]
                    it = next((i for i in watcher.summary()["items"] if i["id"] == iid), None)
                    wq = ("What should I keep an eye on?" if iid == "new" else
                          watcher.watch_line(iid) if iid.startswith("v") else "")
                    text = {"draft": "Here's a draft.", "updated": "Updated.",
                            "done": "It's in your drafts. Send it when you're ready.",
                            "ok": "Okay.",
                            "saved": "Sounds good, I'll take it from here.",
                            "notsaved": "Sorry, I couldn't save that watch. Try again?",
                            "said": watcher.line(iid) if what == "said" else "",
                            "q": wq or (it or {}).get("question", "")}.get(what, "")
                    if not text:
                        return self._reply(404, b"nothing to say")
                    if what == "q" and it and (q.get("chat") or [""])[0] == "1":
                        watcher.mark_chat_shown(iid)   # shown in Messages: a bare "yes" answers this one
                    pcm = _watch_lines.get(text) or synthesize_pcm(cfg, text)
                    if what not in ("q", "said"):
                        _watch_lines[text] = pcm
                    return self._reply(200, pcm, "application/octet-stream")
                if path == "/watch/act":
                    a = (q.get("a") or [""])[0]
                    if a == "clear_all":   # every waiting alert, as of the list Puffs showed
                        try:
                            at = int((q.get("at_ms") or [""])[0]) / 1000
                        except ValueError:
                            return self._reply(400, b"at_ms: a time in ms")
                        gone = watcher.clear_all(at)
                        log(f"watch: clear all -> {gone}")
                        return js({"ok": True, "cleared": gone, "count": watcher.summary()["count"]})
                    if a == "no":
                        watcher.answer_no(iid)
                    elif a == "skip":
                        watcher.skip(iid)
                    elif a == "done":
                        watcher.done(iid)
                    elif a == "confirm":   # Watch it: the keychain says "Sounds good" only once it's saved
                        try:
                            saved = watcher.confirm(iid)
                        except Exception as e:
                            log(f"watch {iid} not saved: {e.__class__.__name__}: {e}")
                            saved = False
                        log(f"watch: confirm {iid} -> {'saved' if saved else 'not saved'}")
                        return js({"ok": saved, "saved": saved, "count": watcher.summary()["count"]})
                    elif a in ("cancel", "stop"):
                        watcher.stop(iid)
                    elif a in ("pause", "resume"):   # the Watching app's Pause (11 Dec)
                        watcher.pause(iid, a == "pause")
                    elif a == "keep":
                        pass
                    elif a == "yes":   # a watch hit: do the step it offered (never buys or sends)
                        watcher.act_yes(iid)
                    else:
                        return self._reply(400, b"a must be no, skip, done, confirm, cancel, stop, keep or yes")
                    log(f"watch: {a} {iid}")
                    return js({"ok": True, "count": watcher.summary()["count"]})
                if path == "/watch/settings":
                    n = content_length(self.headers, 2048)
                    return js(watcher.set_settings(json.loads(self.rfile.read(n) or b"{}") if n else {}))
                if path == "/watch/draft":
                    d = watcher.make_draft(iid)
                    return js(self._draft_out(d))
                if path == "/watch/partial":   # live words while you talk to a card or a draft
                    sid = (q.get("s") or [""])[0][:24]
                    data = self._read_body() or b""
                    if sid and sid not in live._sessions:
                        live.start(sid)
                        live.feed(sid, b"\0" * 44)   # where the keychain's WAV header would be
                    live.feed(sid, data)
                    if (q.get("end") or [""])[0] == "1":
                        live.stop(sid)
                    return self._reply(200, tail_caption(device_text(live.text(sid))).encode())
                if path in ("/watch/change", "/watch/yesno", "/watch/voice"):
                    body = self._read_body()
                    if not body or len(body) < 44 + 3200:
                        return js({"heard": "", "answer": "unknown"})
                    with tempfile.NamedTemporaryFile(suffix=".wav") as f:
                        f.write(puffs_sync.wav_header(len(body) - 44, SAMPLE_RATE) + body[44:])
                        f.flush()
                        heard = (puffs_sync.transcribe(cfg, Path(f.name)) or "").strip()
                    log(f"watch heard: {heard}")
                    if path == "/watch/voice" and (iid == "new" or iid.startswith("v")):   # your own watches
                        if not heard:
                            return js({"heard": "", "intent": "unclear"})
                        u = watcher.plan_new(heard) if iid == "new" else watcher.answer_watch(iid, heard)
                        return js({"heard": device_text(heard) or "", **u, "say": device_text(u.get("say", "")) or "",
                                   **({"plan": device_text(u["plan"]) or ""} if u.get("plan") else {})})
                    if path == "/watch/voice":   # card or draft: edit, or context about the item?
                        if not heard:
                            return js({"heard": "", "intent": "unclear"})
                        in_draft = (q.get("mode") or [""])[0] == "draft"
                        u = watcher.understand(iid, heard, in_draft)
                        out = {"heard": device_text(heard) or "", **u, "say": device_text(u.get("say", "")) or ""}
                        if u["intent"] == "edit" and in_draft:
                            out.update(self._draft_out(watcher.revise(iid, heard)))
                        elif u["intent"] == "edit":   # what to say: write the draft with it
                            watcher.make_draft(iid)
                            out.update(self._draft_out(watcher.revise(iid, heard)))
                        return js(out)
                    if path == "/watch/yesno":
                        w = heard.lower()
                        ans = ("no" if re.search(r"\b(no|nope|nah|skip|not now|later)\b", w) else
                               "yes" if re.search(r"\b(yes|yeah|yep|sure|ok|okay|please|do it|go ahead)\b", w) else "unknown")
                        return js({"heard": device_text(heard) or "", "answer": ans})
                    if not heard:
                        return js({"heard": "", "body": ""})
                    d = watcher.revise(iid, heard)
                    return js({**self._draft_out(d), "heard": device_text(heard) or ""})
            except KeyError:
                return self._reply(404, b"no such item")
            except Exception as e:
                log(f"watch {path} failed: {e.__class__.__name__}: {e}")
                return js({"error": device_text(str(e))[:120] if str(e) else e.__class__.__name__})
            return self._reply(404, b"not found")

        def _draft_out(self, d: dict) -> dict:
            where = "Gmail"
            try:
                be = watcher._tools().mail.get(watcher._item(d["id"]).get("draft_account"))
                where = "Fastmail" if be.__class__.__name__ == "Fastmail" else "Gmail"
            except Exception:
                pass
            return {"id": d["id"], "to": device_text(d["to"]) or "", "subject": device_text(d["subject"]) or "",
                    "body": (device_text(d["body"]) or "")[:2400], "changed": d.get("changed", []), "where": where}

        def _live_call(self, q: dict):   # live voice: the keychain's call is set up here (puffs_live_link.py)
            if not self._authorized():
                self.close_connection = True
                return self._reply(401, b"bad token")
            n = content_length(self.headers, puffs_live_link.MOST_SDP)
            offer = self.rfile.read(n) if n and n > 0 else b""
            if live_link is None:
                return self._reply(404, b"live voice is off")
            if not offer.startswith(b"v=0"):
                self.close_connection = True
                return self._reply(400, b"no offer")
            self.send_response(200)
            self.send_header("Content-Type", "application/x-puffs-frames")
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True

            def send(kind: bytes, payload: bytes) -> bool:
                self._chunk(kind + len(payload).to_bytes(3, "little") + payload)
                return not getattr(self, "_gone", False)
            live_link.call(offer.decode("utf-8", "replace"), (q.get("voice") or [""])[0], send,
                           (q.get("about") or [""])[0][:80], find=q.get("find") == ["1"], go_on=q.get("go_on") == ["1"],
                           first=q.get("first") == ["1"], remind=q.get("remind") == ["1"])
            try:
                self.wfile.write(b"0\r\n\r\n")
            except OSError:
                pass

        def _read_body(self, on_chunk=None) -> bytes | None:
            """The keychain streams the question while you hold BOOT (chunked
            upload); a plain Content-Length body works too."""
            limit = 8 * 1024 * 1024   # a long question is ~1 MB
            if "chunked" not in self.headers.get("Transfer-Encoding", "").lower():
                n = content_length(self.headers, limit)
                return self.rfile.read(n) if n is not None else None
            out = bytearray()
            while True:
                line = self.rfile.readline(64)
                try:
                    size = int(line.split(b";")[0].strip(), 16)
                except ValueError:
                    return None
                if size < 0:
                    return None
                if size == 0:
                    while self.rfile.readline(1024) not in (b"\r\n", b"\n", b""):
                        pass   # trailers
                    return bytes(out)
                if len(out) + size > limit:
                    return None
                data = self.rfile.read(size)
                out += data
                if on_chunk:
                    on_chunk(data)
                self.rfile.readline(4)   # CRLF after each chunk

        def _chunk(self, data: bytes):
            # the keychain went away mid-reply (restarted, out of Wi-Fi): say so
            # once and stop sending, not two tracebacks (9 Dec)
            if not data or getattr(self, "_gone", False):
                return
            try:
                self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))
                self.wfile.flush()
            except (TimeoutError, BrokenPipeError, ConnectionResetError, OSError):
                self._gone = True
                log("keychain disconnected mid-reply")

        def _frame(self, kind: bytes, payload: bytes):
            """Reply stream for the keychain: [type][3-byte length][payload].
            T = what you asked (the echo), R = the result {state, show, done},
            A = audio, S = text to show at the end, C = reserved for a yes/no
            question (not sent yet)."""
            for i in range(0, len(payload), 0xFFFFFF) if payload else []:
                part = payload[i:i + 0xFFFFFF]
                self._chunk(kind + len(part).to_bytes(3, "little") + part)

        def _place_out(self, brain) -> bool:
            """show_place's card, if one is waiting: an F frame, as the weather card (firmware place_logic.h)."""
            tools = getattr(brain, "tools", None)
            pc = getattr(tools, "place_card", None)
            if not pc or getattr(self, "_gone", False):
                return False
            tools.place_card = None
            self._frame(b"F", json.dumps(pc, ensure_ascii=False).encode())
            log(f"place card sent{' with its map' if pc.get('map') else ' (no map)'}")
            return True

        def _place_fallback(self, brain, answer: str):
            """No show_place, but the answer gave a street address ("at 4100 Third Avenue South"): its card after the
            words. Only with the Mac's map maker: without a map it adds nothing to what was said."""
            tools = getattr(brain, "tools", None)
            places = getattr(tools, "places", None)
            addr = puffs_place.street_address(answer) if places is not None else None
            if not addr:
                return
            pc, _, bad = places.show({"name": "", "address": addr})
            if pc and not bad and pc.get("map"):
                self._frame(b"F", json.dumps(pc, ensure_ascii=False).encode())
                log("place card sent for an address in the answer")

        def _say(self, sentence: str, tone: str | None = None, shown: str | None = None, audio_only: bool = False,
                 pcm: bytes | None = None):
            """One spoken sentence: W = its text and how long it plays (so the
            keychain can type it out in step), then A = the audio itself,
            which plays on the keychain's own speaker."""
            shown = strip_tags(shown if shown is not None else sentence)   # [laugh] and friends are heard, never shown
            if getattr(self, "_silent", False):   # Incognito: text only, typed at reading pace
                ms = max(600, len(shown) * 45)
                self._frame(b"W", f"{ms}\t{device_text(shown)}".encode()[:400])
                return
            t = time.time()
            pcm = (pcm or synthesize_pcm(cfg, sentence, tone)) + bytes(2 * 16 * random.randint(*GAP_MS))   # a short, slightly varied pause after it
            ms = len(pcm) // 32   # 16 kHz, 16-bit mono
            t_made = time.time()
            if not audio_only:
                self._frame(b"W", f"{ms}\t{device_text(shown)}".encode()[:400])
            self._frame(b"A", pcm)
            # the keychain plays audio as it reads it, so sending a piece takes about as
            # long as it plays (minus what the network buffers): "make" is the wait before
            # sound, "send" mostly the playing itself; a send far shorter than the audio
            # is fine, one much longer means the Wi-Fi is slow (13 Dec)
            self.say_times = (t_made - t, time.time() - t_made, len(pcm), ms)
            log(f"voice piece: made in {t_made - t:.1f}s ({last_voice_source}), sent in "
                f"{time.time() - t_made:.1f}s, {len(pcm) // 1024} KB = {ms / 1000:.1f}s of audio")

        def _answer(self, body: bytes, typed: str = "", about: str = ""):
            """Transcribe, then stream the spoken answer a sentence at a time.
            The headers go out as soon as the question is transcribed, carrying
            what was heard, so the keychain can show it while Claude thinks."""
            t0 = time.time()
            threading.Thread(target=warm_voice, args=(cfg,), daemon=True).start()   # reload if idle-unloaded
            place_w = None   # another town's weather, when one is named
            if typed:   # a tap: the button's word is what you said
                question = typed
                log(f"you (tapped{' on ' + about if about else ''}): {question}")
            else:
                try:
                    with tempfile.NamedTemporaryFile(suffix=".wav") as f:
                        f.write(body)
                        f.flush()
                        question = puffs_sync.transcribe_final(cfg, Path(f.name))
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
            weather_card_sent = False
            narr = None   # today's weather line, said as the card appears (19 Dec)
            if question:
                # the echo: what the Mac heard, on screen before Claude answers
                self._frame(b"T", echo_line(question).encode())
                place_w = None
                if weather and weather_ask(question) and not TEST_ONLY:   # never the real weather in tests
                    place_w = weather.for_place(question)
                    card = place_w["card"] if place_w else weather.for_question()
                    if card:   # Puffs' answer in the chat is the card; the voice says one line
                        self._frame(b"F", json.dumps(card, ensure_ascii=False).encode())
                        log(f"weather card: {card['temp']}°, {card['cond']}")
                        weather_card_sent = True
                        narr = None if place_w else weather.narration()

            if not question:   # only noise, no words: close quietly (9 Dec)
                log("nothing said: no reply")
                self._frame(b"Z", b"")
                try:
                    self.wfile.write(b"0\r\n\r\n")
                except OSError:
                    pass
                return
            spoken, first, result, tone = [], True, None, None
            place_sent = False
            shown_all = []
            music_card = None
            quick, kept = None, question   # answered here without Claude; how the turn is kept for the next ones
            if getattr(brain, "tools", None):
                brain.tools.last_proposal = None
                brain.tools.saved_now = []
                brain.tools.saved_where = []   # confirmed saves this turn: Puffs' saved tick (frame K)
                brain.tools.acted_now = []
                brain.tools.last_draft = None
                brain.tools.last_draw = None
                brain.tools.last_draw_anim = False
                brain.tools.music_card = None
                brain.tools.place_card = None
                brain.tools.last_vnote = False
                brain.tools.music_said = None
                brain.tools.music_lately = self.headers.get("X-Puffs-Music", "") == "1"   # music asked for is starting, or just failed
                brain.tools.music_go_on = brain.tools.music_off = False
                brain.tools.music_heard = question   # a room is named only if it is in their words (puffs_sonos.split_first)
                brain.tools.incognito = getattr(self, "_silent", False)   # nothing new is remembered
            try:
                if test_mock_mode():
                    TEST_HEARD.append({"t": time.time(), "text": question, "silent": getattr(self, "_silent", False)})
                    del TEST_HEARD[:-200]
                    parts = test_mock_stream(question) if question else iter([("say", "Sorry, I didn't catch that.")])
                else:
                    said = f"{question} (tapped under the alert {about})" if typed and about else question
                    if about and not typed and watcher:   # asked by voice about one alert: that alert is the context
                        said = f"{question} {watcher.about_alert(about)}"
                    if about and cameras is not None and cameras.knows(about):
                        kept = f"{question} {cameras.about(about)}"
                        if not typed:   # what the video showed, and that they're looking at it
                            said = f"{said.strip()} {cameras.asking(about)}"
                    elif about and watcher:
                        kept = f"{question} (about the alert: {watcher.about_alert(about)[:160]})"
                    quick = watcher.tap(about, question) if typed and about and watcher else None
                    if not quick and about and not typed and cameras is not None and cameras.knows(about):
                        quick = cameras.teach(about, question)   # Tell Puffs: "that's the mail truck" (18 Dec)
                        brain.talked_about(about, question)
                    elif not about and not typed and question and cameras is not None:
                        was = brain.follow_up(question)   # a correction: still about that video
                        if was and cameras.knows(was["id"]):
                            quick = cameras.teach(was["id"], question, fix=was["said"])
                            kept = f"{question} {cameras.about(was['id'])}"
                            said = f"{question} {cameras.asking(was['id'])}"
                            if quick:
                                brain.talked_about(was["id"], question)
                                log("tell puffs: a follow-up on the same video")
                    if place_w:   # the named town's forecast, so Claude can answer at once (no lookup)
                        said += f" (Weather there from Open-Meteo: {place_w['claude']})"
                    switch = getattr(brain, "switch", None)   # "switch to ChatGPT", "which model is this?" (21 Dec)
                    switched = switch.said(question) if switch and question and not quick and not about else None
                    quick = quick or switched
                    fast = puffs_sonos.fast_command(question) if sonos is not None and sonos.zones and not about else None
                    if fast and not quick:   # "pause", "next", "louder": the speakers, no Claude
                        go_on = fast == "resume" and brain.tools.play_goes_on() if getattr(brain, "tools", None) else ""
                        quick, music_card = (go_on, None) if go_on else music_now(sonos, fast)
                        if fast == "pause" and getattr(brain, "tools", None):
                            brain.tools.music_off = True
                        log(f"music (no Claude): {question} -> {quick}")
                    if quick:   # Skip, Snooze, Done, Got it, Stop watching: done here, no brain (11 Dec)
                        if not fast and not switched:
                            log(f"alert {about}: {question} -> {quick}")
                        tick = getattr(watcher, "tick", "") if typed and about and watcher else ""
                        if tick and not getattr(self, "_silent", False):   # an invite answered: the Saved tick says so
                            self._frame(b"K", tick.encode()[:40])
                            watcher.tick = ""
                        parts = iter([("say", quick)])
                    elif narr and weather_plain(question):   # the card and today's line answer it: no Claude
                        parts = iter([("result", {"state": "weather", "show": narr[0], "done": True})])
                    else:
                        if narr:
                            said += f" (Puffs already said out loud as the weather card appeared: \"{narr[0]}\")"
                        parts = brain.ask_stream(said) if question else iter([("say", "Sorry, I didn't catch that.")])
                        if narr:   # Claude starts thinking while today's line plays
                            parts = prefetch(parts)
                if narr and not getattr(self, "_gone", False):
                    spoken.append(narr[0])
                    shown_all.append(narr[0])
                    self._say(narr[0], shown=narr[0], pcm=narr[1])
                    log(f"weather line spoken {time.time() - t0:.1f}s after the ask "
                        f"({'made ahead' if narr[1] else 'made now'}, card sent at the same moment)")
                    first = False
                for kind, value in parts:
                    if self._place_out(brain):   # a place card goes in ahead of the words about it (they're then spoken only)
                        place_sent = True
                    if kind == "pose":   # Claude is doing work, not talking: laptop pose
                        self._frame(b"P", str(value).encode())
                        continue
                    if kind == "job":   # what that work is ("Searching mail"): a frame of its own, so a
                        # keychain without it skips it and keeps its "working" pose (frame J)
                        self._frame(b"J", str(value).encode()[:39])
                        continue
                    if kind == "note":   # test mode: a quiet note in the chat
                        self._frame(b"N", str(value).encode())
                        continue
                    if kind == "result":
                        tone = value.get("tone") if value.get("tone") in TONES else None
                        result = clean_result(value)
                        if getattr(getattr(brain, "tools", None), "acted_now", None):
                            result["added"] = True   # the keychain's "Added!" tick (17 Dec)
                        self._frame(b"R", json.dumps(result).encode())
                        continue
                    sentence = speakable(value)
                    if not sentence:
                        continue
                    if kind == "filler":   # "Checking your mail.": heard while it waits, not in the bubble
                        if not getattr(self, "_gone", False) and not getattr(self, "_silent", False):
                            self._say(sentence, tone, audio_only=True)
                        continue
                    shown = strip_tags(screen_text(value)) or strip_tags(sentence)
                    spoken.append(strip_tags(sentence))   # the log and chat never show [laugh]
                    shown_all.append(shown)
                    if getattr(self, "_gone", False):
                        continue   # nobody to send it to; keep the answer for the log
                    t_text = time.time()
                    self._say(sentence, tone, shown=shown)
                    if first:
                        made = getattr(self, "say_times", (time.time() - t_text,))[0]
                        log(f"first audio after {t_text - t0 + made:.1f}s (Claude's first sentence at "
                            f"{t_text - t0:.1f}s, voice made in {made:.1f}s, {last_voice_source}"
                            f"{', ' + tone if tone else ''})")
                        first = False
                if not spoken:
                    spoken.append("Hmm, I don't have an answer.")
                    self._say(spoken[0])
            except Exception as e:
                import traceback
                log(f"error: {e.__class__.__name__}: {e}\n" + "".join(traceback.format_exc(limit=6)))
                try:
                    self._say("Sorry, something went wrong on the Mac.")
                except Exception:
                    pass
            place_sent = self._place_out(brain) or place_sent
            if not place_sent and not quick and not getattr(self, "_gone", False) and not test_mock_mode():
                self._place_fallback(brain, " ".join(spoken))
            prop = getattr(getattr(brain, "tools", None), "last_proposal", None)
            if prop and prop.get("status") == "proposed":
                # a watch to confirm: the keychain shows the plan with Cancel and Watch it
                self._frame(b"R", json.dumps({"state": "watch", "show": device_text(prop["plan"]) or "",
                                              "done": True, "watch": prop["id"]}).encode())
                log(f"watch proposed to the keychain: {prop['id']}")
            ld = getattr(getattr(brain, "tools", None), "last_draft", None)
            if ld and not getattr(self, "_silent", False):
                # an email draft written or read this turn: the email itself, whole, as Puffs'
                # bubble in Messages, and 30 s to answer with changes (11 Dec: stay in chat,
                # no Watching screen, no summary)
                try:
                    self._frame(b"L", draft_bubble(ld)[:4000].encode())
                    did = "c%d" % int(time.time() * 1000)
                    self._frame(b"R", json.dumps({"draft": did}).encode())
                    log(f"draft shown in Messages: {did} ({len(ld.get('body') or '')} chars)")
                except Exception as e:
                    log(f"draft bubble: {e.__class__.__name__}")
            dr = getattr(getattr(brain, "tools", None), "last_draw", None)
            if dr:   # "draw a ___": the keychain makes the picture itself (firmware talk.c, draw.c)
                self._frame(b"R", draw_frame(dr, getattr(brain.tools, "last_draw_anim", False) is True))
                import puffs_live_memory
                puffs_live_memory.note_drawn(brain.tools, dr, getattr(brain.tools, "last_draw_anim", False) is True)
                brain.tools.last_draw = None
                brain.tools.last_draw_anim = False
                log(f"drawing asked of the keychain ({len(dr)} chars)")
            if getattr(getattr(brain, "tools", None), "last_vnote", False) is True:   # "take a voice note": Puffs records
                self._frame(b"P", b"vnote")                                          # once this answer's been said (talk.c)
                brain.tools.last_vnote = False
                log("voice note asked of Puffs")
            if getattr(getattr(brain, "tools", None), "music_off", False) is True:
                self._frame(b"P", b"musicoff")   # paused here: music asked for on the keychain that failed or waits is over too
                brain.tools.music_off = brain.tools.music_go_on = False
            if getattr(getattr(brain, "tools", None), "music_go_on", False) is True:
                self._frame(b"P", b"music")      # the keychain goes on with that request, or tries it once more (talk.c)
                brain.tools.music_go_on = False
            music_card = music_card or getattr(getattr(brain, "tools", None), "music_card", None)
            if music_card:   # a small now-playing card in the chat: a tap opens the Music app
                self._frame(b"F", json.dumps({k: device_text(v) if isinstance(v, str) else v
                                              for k, v in music_card.items()}, ensure_ascii=False).encode())
            if weather and question and weather_ask(question) and not weather_card_sent \
                    and not test_mock_mode():   # the test bridge's made-up answers get no real weather card
                w = weather.for_device()
                if w:
                    self._frame(b"S", w["text"].encode())   # shown after the answer
            tools = getattr(brain, "tools", None)
            if tools and question and MEMORY_ASK.search(question):
                mem = tools.memories()   # everything, on screen only (the voice gave a one-line summary)
                if mem:
                    self._frame(b"L", ("What I remember:\n" + "\n".join("• " + m for m in mem[-40:]))[:4000].encode())
            if tools and getattr(tools, "saved_now", None) and not getattr(self, "_silent", False):
                self._frame(b"N", b"Saved to memory")   # quiet: a small note in the chat, no sound
                log(f"memory: saved {len(tools.saved_now)} ({'; '.join(tools.saved_now)[:120]})")
            if tools and getattr(tools, "saved_where", None) and not getattr(self, "_silent", False):
                self._frame(b"K", tools.saved_where[-1].encode()[:40])   # the saved tick: only after a write went through
            answer = " ".join(spoken)
            if narr and weather_plain(question) and not test_mock_mode() and not getattr(self, "_silent", False):
                brain.note_exchange(question, answer)
            elif quick and not test_mock_mode():   # Tell Puffs, a tapped alert, music: said without Claude, but part of the talk
                brain.note_exchange(kept, answer)
            on_screen = "".join(x if x.startswith("\n") or i == 0 else " " + x for i, x in enumerate(shown_all)).strip()
            self._frame(b"Z", (device_text(on_screen or answer) or "")[:300].encode())   # for the chat screen
            provider = "gpt" if cfg.get("brain") == "openai" or cfg.get("provider") == "gpt" else "claude"
            log(f"{provider}: {answer}  ({time.time() - t0:.1f}s)")
            puffs_sync.set_context(answer)   # the next ask is transcribed knowing what was just said
            if question and not TEST_ONLY:   # the test bridge keeps nothing
                log_exchange(cfg, question, answer)
                log_activity(cfg, question, (result or {}).get("show") or short_line(answer))
            try:
                self.wfile.write(b"0\r\n\r\n")
            except OSError:
                pass

        def _task(self):
            if not self._authorized():
                return self._reply(401, b"bad token")
            try:
                n = content_length(self.headers, 4096)
                if n is None:
                    raise ValueError("bad length")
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


STARTED = time.time()


@functools.lru_cache(maxsize=1)   # as it started: after an install "current" already is the new build
def build_line() -> str:
    """Which installed build this is (tools/puffs_install.py writes BUILD beside companion/), or
    "repo folder" when the bridge was started straight from the repo."""
    try:
        return (Path(__file__).resolve().parents[1] / "BUILD").read_text().strip()[:140]
    except OSError:
        return "repo folder"


def allow_icloud_downloads() -> bool:
    """The vault is in iCloud Drive (~/Documents) and macOS evicts files it hasn't used
    ("dataless"). Started by launchd, reading one fails with EDEADLK (Errno 11, "Resource
    deadlock avoided") instead of downloading it (11 Dec): this lets the bridge
    download them, as it could from Terminal."""
    if sys.platform != "darwin":
        return False
    try:
        import ctypes
        libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib", use_errno=True)
        # setiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_PROCESS, IOPOL_MATERIALIZE_DATALESS_FILES_ON)
        return libc.setiopolicy_np(3, 0, 2) == 0
    except OSError:
        return False


def own_packages_problems(prefix: str | None = None, here: Path | None = None) -> list[str]:
    """The bridge's own packages must be exactly the ones pinned in requirements.txt (audit,
    18 Dec: only the camera helper's were checked, and the bridge is the program that holds
    the sign-ins). Checked when it runs from companion/.venv, as on the Mac; a bridge started
    with another Python (the tests) has no lock to compare with."""
    here = here or Path(__file__).resolve().parent
    venv = here / ".venv"
    try:
        if Path(prefix or sys.prefix).resolve() != venv.resolve():
            return []
    except OSError:
        return []
    import puffs_deps
    bad = puffs_deps.verify(venv, here / "requirements.txt")
    if not bad:
        log("packages: companion/.venv matches requirements.txt")
        return []
    return ["packages in companion/.venv differ from requirements.txt (" + "; ".join(bad[:4]) +
            (f"; +{len(bad) - 4} more" if len(bad) > 4 else "") + "). Reinstall: .venv/bin/pip install "
            "--require-hashes -r requirements.txt, or add the new package to requirements.txt with its hashes"]


def already_running(port: int) -> int | None:
    """The pid of a bridge already answering on this port, else None (11 Dec:
    a second start printed an "Address already in use" traceback)."""
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/health", timeout=2) as r:
            return int(json.loads(r.read()).get("pid") or 0) or -1
    except Exception:
        return None


def calendar_rsvp(item: dict, status: str):
    """An invite's Accept / Decline on the real event in Fastmail (22 Dec).
    None when no calendar sign-in is kept yet (Puffs then says so), else True / False."""
    import puffs_caldav
    import puffs_secrets
    server = puffs_caldav.from_keychain(puffs_secrets)
    if server is None:
        return None
    it = {"from_addr": item.get("from_addr") or item.get("to_addr", ""), "title": item.get("title", ""),
          "subject": item.get("mail_subject") or item.get("subject", "")}
    return puffs_caldav.rsvp(it, status, server, log=log)


def main(argv=None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    if argv[:1] == ["run"]:
        return run_main(argv[1:])
    p = argparse.ArgumentParser(description="Talk to Claude through the Puffs keychain.")
    p.add_argument("--config", default=str(puffs_sync.CONFIG_PATH))
    p.add_argument("--brain", choices=["claude-code", "api", "openai", "command"])
    p.add_argument("--port", type=int, dest="bridge_port")
    p.add_argument("--test", action="store_true",
                   help="a test bridge for tests/device: canned replies (POST /test/mock picks them), "
                        "no mail watching or away access, nothing written to the vault; "
                        "its own log (puffs-bridge-test.log). Use with --port 8790.")
    args = p.parse_args(argv)

    cfg = dict(BRIDGE_DEFAULTS)
    cfg.update(puffs_sync.load_config(argparse.Namespace(config=args.config)))
    path = Path(args.config).expanduser()
    global CONFIG_FILE
    CONFIG_FILE = path   # the link password swap writes the new token here (puffs_rekey)
    if path.exists():
        cfg.update({k: v for k, v in json.loads(path.read_text()).items() if k in BRIDGE_DEFAULTS})
    for k in ("brain", "bridge_port"):
        if getattr(args, k):
            cfg[k] = getattr(args, k)
    if args.test:
        global TEST_ONLY
        TEST_ONLY = True
        puffs_sync.LOG_FILE = puffs_sync.LOG_FILE.with_name("puffs-bridge-test.log")
        TEST_MOCK.update(mode="echo", until=time.time() + 365 * 86400)
        cfg["watch"] = False
        cfg["away_key"] = ""

    import puffs_paths   # from here on, files in Documents etc. only inside the allowed folders (18 Dec)
    puffs_paths.install(cfg, log)
    if not TEST_ONLY:
        puffs_docs.start(cfg["vault"], log, lambda: [f() for f in DOCS_OPEN])   # macOS may still wait for a click on Allow
    problems = puffs_sync.check_setup(cfg)
    problems += own_packages_problems()
    if cfg["brain"] == "api":
        try:
            import anthropic  # noqa: F401
        except ImportError:
            problems.append("Claude API library missing: run  pip3 install anthropic")
    if cfg["brain"] == "openai" and not TEST_ONLY:
        import puffs_chatgpt_auth
        if not puffs_chatgpt_auth.configured():
            problems.append("Puffs ChatGPT authorization not configured; run puffs_chatgpt_auth.py sign-in")
        if (cfg.get("cameras") or {}).get("enabled"):
            log("OpenAI experiment: Claude-backed cameras disabled until migrated")
            cfg["cameras"] = {**cfg["cameras"], "enabled": False}
    if cfg["brain"] == "claude-code" and not shutil.which(cfg["claude_bin"]):
        problems.append("Claude Code not found: install it from https://claude.com/claude-code")
    if cfg["tts"] in ("kokoro", "chatterbox"):
        start_kokoro(cfg)   # Chatterbox's stand-in while it loads, and its fallback
    if cfg["tts"] == "chatterbox":
        start_chatterbox(cfg)
    if cfg["tts"] == "say" and not shutil.which("say"):
        problems.append("macOS 'say' not found (set tts to \"command\" on other systems)")
    try:
        Path(cfg["vault"]).mkdir(parents=True, exist_ok=True)   # plain folder is fine; Obsidian optional
    except OSError:
        pass                                                # (it is there, and not to be opened yet)
    if problems:
        for pr in problems:
            log("setup: " + pr)
        return 2

    weather = Weather(cfg)
    if cfg["weather_cmd"].startswith("shortcuts ") and not shutil.which("shortcuts"):
        log("weather: the 'shortcuts' command needs macOS 12 or later; weather is off")
        cfg["weather_cmd"] = ""
    # Weather is fetched on first need (the keychain's status poll or an ask, in the background via Weather.get(), or synchronously for a weather question via for_question()), never at startup.
    tools = None
    if cfg["brain"] == "api" and cfg["tools"]:
        tools = puffs_tools.Tools(cfg, lambda what, result: log_activity(cfg, what, result))
        if not TEST_ONLY:   # the place card's map (Puffs Maps, MapKit); the test bridge sends cards without one
            tools.places = puffs_place.Places(cfg, log)
        log("tools: vault" + (" (through Obsidian)" if isinstance(tools.vault, puffs_tools.RestVault) else "") +
            ", lists, drafts" + (f" (+ {tools.mail.describe()})" if tools.mail else "") + ", calendar" +
            (f", web search (max {cfg['web_searches']})" if cfg["web_searches"] else ""))
    watcher = None
    if cfg.get("watch", True) and cfg["brain"] == "api":
        import puffs_watch
        watcher = puffs_watch.Watcher(cfg, tools)
        if tools:
            tools.watcher = watcher   # create_watch and friends
        watcher.start()
        log(f"watching: to-do every {watcher.state['settings']['every']} min (drafts only, never sends)")
    if watcher and not TEST_ONLY:
        watcher.rsvp = calendar_rsvp
    cameras = None
    if (cfg.get("cameras") or {}).get("enabled") and not TEST_ONLY:
        import puffs_cameras
        cameras = puffs_cameras.Cameras(cfg, watcher)
        if watcher:
            watcher.camera_mute = cameras.mute
        cameras.start()
    sonos = None
    if cfg.get("sonos") and not TEST_ONLY:
        sonos = puffs_sonos.Sonos(cfg, log)
        import puffs_sonos_test
        sonos.silent_test = puffs_sonos_test.Keeper(sonos, log, notice=lambda title, sub: watcher and watcher.add_notice(
            "sonos-test", "Speakers", title, sub))
        sonos.start()
        if not TEST_ONLY:
            sonos.silent_test.start()
        if tools:
            tools.sonos = sonos   # the music tool
        log("music: looking for Sonos speakers on the home network")
    jobs = Jobs()

    def job_done(name: str) -> None:
        log_activity(cfg, f"Mac job: {name}", "done")
        puffs_ble.nudge("done")   # a resting keychain hears it over Bluetooth (docs/BLE.md)
    jobs.on_done = job_done
    puffs_ble.start(cfg.get("token") or "")
    # bind_host: "0.0.0.0" listens on every network; set it to the Mac's LAN IP
    # in config.json to keep the bridge off other networks (VPN, hotspot)
    if not allow_icloud_downloads() and sys.platform == "darwin":
        log("setup: couldn't allow iCloud downloads; notes macOS has moved off the Mac may not open")
    pid = already_running(cfg["bridge_port"])
    if pid:
        print(f"the Puffs bridge is already running (pid {pid}); tools/bridge.sh restart restarts it")
        return 0
    # a stuck ask can be seen: kill -USR1 <pid> writes every thread's stack to the log
    import faulthandler, signal
    faulthandler.register(signal.SIGUSR1, file=open(Path("~/Library/Logs/puffs-bridge.log").expanduser(), "a"),
                          all_threads=True)
    brain = Brain(cfg, weather.for_claude, tools)
    if not TEST_ONLY:   # after the tools and watches are set up for Claude: only talking is switched
        import puffs_live
        import puffs_llm
        import puffs_model_switch
        try:
            puffs_llm.use(cfg, puffs_live.ledger(cfg, log))
            global DRAW_LEDGER
            DRAW_LEDGER = puffs_live.ledger(cfg, log)
            puffs_llm.LOG = Path("~/Documents/Puffs/Logs/openai-requests.jsonl").expanduser()
        except puffs_live.LiveError as e:     # no count of the month, no GPT
            log(f"model: GPT can't be chosen. {e}")
            puffs_llm.use(cfg)
        brain.switch = puffs_model_switch.ModelSwitch(
            cfg, brain, {"openai": lambda: puffs_llm.ready(cfg)}, log=log, allowed=lambda: puffs_llm.allowed(cfg))
    if not TEST_ONLY:   # one counter for the day, shared by asks and web watches
        import puffs_budget
        budget = puffs_budget.Daily(cfg.get("daily_limits"), log=log, monthly_usd=cfg.get("monthly_usd"))
        puffs_budget.ACTIVE = budget
        brain.budget = budget
        brain.openai_budget = puffs_budget.Daily(cfg.get("daily_limits"), path=puffs_budget.OPENAI_USE_FILE,
                                                 log=log, monthly_usd=cfg.get("openai_monthly_usd", 15))
        if watcher:
            watcher.budget = budget
        log("daily limits: " + ", ".join(f"{k} {v or 'no limit'}" for k, v in budget.limits.items()) +
            f"; this month about ${budget.spent():.2f} of ${budget.monthly_usd:.2f}")
    import puffs_away
    live_link = None if TEST_ONLY else puffs_live_link.start(
        cfg, tools, weather, log, brain=brain, cameras=cameras, watcher=watcher,
        log_exchange=lambda q, a: log_exchange({**cfg, "said_by": "openai"}, q, a), weather_ask=weather_ask, device_text=device_text)
    mynotes = None
    if not TEST_ONLY and tools is not None:   # its copy of the notes, for calls with the Mac off
        import puffs_mynotes
        try:
            mynotes = puffs_mynotes.Copy(cfg, log, live=live_link is not None, tools=tools)
        except ValueError:               # no real token yet: nothing could be sealed
            pass
    plain_handler = make_handler(cfg, brain, jobs, weather, watcher=watcher, sonos=sonos, cameras=cameras,
                                 live_link=live_link, mynotes=mynotes)
    try:   # the keychain signs and seals what it sends at home too (audit fix 1)
        srv = HomeOnlyServer((cfg.get("bind_host") or "0.0.0.0", cfg["bridge_port"]),
                             puffs_away.start_home(cfg, plain_handler, remember_board_ip,
                                                   lambda ip: fix_keychain_clock(cfg, ip), log))
    except OSError as e:
        if e.errno != 48:   # EADDRINUSE
            raise
        print(f"port {cfg['bridge_port']} is taken: a Puffs bridge (an older one) is probably running already; "
              "tools/bridge.sh status shows it")
        return 1
    srv.home_subnet = cfg.get("home_subnet", "")
    if not TEST_ONLY:
        puffs_away.start(cfg, plain_handler, log)   # off unless away_key is set
    log(f"bridge listening on port {cfg['bridge_port']}, brain = {cfg['brain']}, vault = {cfg['vault']}, "
        f"build = {build_line()}")
    if tools is not None and getattr(tools, "notes", None) is not None:
        threading.Thread(target=tools.notes.warm, daemon=True, name="notes-warm").start()
        DOCS_OPEN.append(tools.notes.warm)
    if not TEST_ONLY:
        def battery_copy():   # the keychain's battery.log, kept on the Mac every 30 min (battery test, 18 Dec)
            def freezes() -> set:
                try:
                    return puffs_sync.freeze_lines(puffs_sync.BATTERY_LOG.read_text(errors="replace"))
                except OSError:
                    return set()
            seen = freezes()
            while True:
                try:
                    puffs_sync.fetch_battery_log(cfg)
                except Exception as e:   # never take the bridge down for it
                    log(f"battery log copy failed: {e}")
                new = freezes() - seen   # a freeze restart in it: one line here, never silent again
                if new:
                    log(f"WARNING keychain: {len(new)} freeze restart(s) since the last check (puffs-battery.log)")
                seen |= new
                time.sleep(1800)
        threading.Thread(target=battery_copy, daemon=True, name="battery-log").start()
        DOCS_OPEN.append(lambda: puffs_sync.fetch_battery_log(cfg))   # the whole log from its card
        global FORCE_SEEN
        FORCE_SEEN = puffs_forcefit.watch(lambda name: puffs_sync.fetch_text(cfg, name), log,
                                              lambda name, to: puffs_sync.Device(cfg["device"], cfg["token"], timeout=20).download(name, to))
        FORCE_SEEN("force try: over")   # what came while the bridge was away

        def recordings():   # the keychain's voice notes, when it says one waits
            while True:
                puffs_vnotes.WAKE.wait()
                puffs_vnotes.fetch(lambda: puffs_sync.collect_recordings({**cfg, "plain": device_text}))
        threading.Thread(target=recordings, daemon=True, name="recordings").start()
    import puffs_daily   # work folders and the private backup, once a day
    puffs_daily.start(log)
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
