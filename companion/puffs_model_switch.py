"""The main switch: does Puffs run on Claude or on GPT? (21 Dec 2026)

"Switch to OpenAI", "use Anthropic", "switch to ChatGPT", "use Claude", "go back to Claude" and "which model are you using?" are
answered on the Mac, with no model call and no restart. The choice is kept in
~/.config/puffs/brain.json (the bridge can't write config.json, on purpose) and survives a
restart. With no choice saved, it's Claude. The Mac app and the keychain use the same switch (POST /model).
Puffs holds the choice (31 Dec): it posts its own whenever /status says otherwise, so a change made only here, or an
old brain.json after a restart, lasts until its next check-in. The Mac app's picker goes to Puffs (OnPuffs).

It switches everything that goes through puffs_llm: talking, mail sorting, watches and Tell Puffs.
Camera pictures stay with Claude (puffs_llm says why), and so do the summaries of recordings (puffs_sync runs
on its own). The talk so far goes along as words, without what was looked up: GPT can only be chosen once the
owner has said yes to it having notes, cameras and mail. Nothing here falls back from one to the other.
"""
from __future__ import annotations

import json
import os
import re
import threading
import time
from pathlib import Path

import puffs_llm

NAMES = {"api": "Anthropic", "openai": "OpenAI"}       # the saved choice -> what the voice calls it
PROVIDER = {"api": "claude", "openai": "gpt"}    # -> cfg["provider"], which puffs_llm reads
CHOICE_FILE = Path("~/.config/puffs/brain.json")

# the names as whisper writes them ("chat GPT", "Chachi PT", "Cloud"). Shown and said as Anthropic
# and OpenAI, like the guide (21 Dec); Claude and GPT still work
_OPENAI = r"(?:(?:the )?(?:chat ?g ?p ?t|chachi ?p ?t|g ?p ?t|open ?a ?i))"
_CLAUDE = r"(?:claude|claud|clawed|clod|cloud|(?:(?:the )?mac (?:and |plus )?)?(?:anthropic|anthropics|and tropic|claude))"
# The whole sentence has to be the request: "talk to Claude about dinner" is a normal ask.
_SWITCH = re.compile(
    r"(?:(?:hey|ok|okay|puffs|please|can you|could you|will you|let'?s|i want to|i'd like to|now) )*"
    r"(?:switch(?: back| over)?(?: to)?|change(?: back| over)? to|go back to|use|talk to|talk with|speak to|try)"
    rf" (?:(?P<openai>{_OPENAI})|(?P<api>{_CLAUDE}))"
    r"(?: (?:now|please|instead|again|for me|puffs|model))*", re.I)
_WHICH = re.compile(
    r"(?:(?:hey|ok|okay|puffs) )*(?:which|what) (?:ai|a i|model|ai model|brain)"
    r" (?:are you(?: using| on| running)?|is this|am i (?:talking|speaking) (?:to|with)|are we (?:using|on))"
    r"(?: (?:now|right now|puffs|on))*", re.I)


def _plain(text: str) -> str:
    text = str(text).replace("\u2019", "'")
    return " ".join(re.sub(r"[^\w' ]+", " ", text).split())


def wanted(text: str) -> str | None:
    """"api" or "openai" when the whole sentence asks to switch, "which" when it asks who this is."""
    said = _plain(text)
    m = _SWITCH.fullmatch(said)
    if m:
        return "openai" if m.group("openai") else "api"
    return "which" if _WHICH.fullmatch(said) else None


REACH_S = 6 * 60    # not heard from for longer: can't be reached. With Wi-Fi on Puffs checks in every minute; a rest without it is up every 5


class OnPuffs:
    """The choice as Puffs holds it, for the Mac app's "Runs on" (31 Dec). Puffs says it in each check-in (/status?ai=gpt);
    a pick in the app goes to it in the check-in's answer ("pick"), and Puffs echoes that pick's number (&pick=) once it
    has it. A Puffs from before says nothing: the app then switches the bridge alone, as before."""

    def __init__(self, clock=time.time):
        self.clock, self.lock = clock, threading.Lock()
        self.now, self.at, self.old = None, 0.0, False   # what it said last, when; it checks in without saying it
        self._pick, self._id, self._missed = None, 0, 0.0   # (number, which, when) on its way; when one wasn't taken

    def heard(self, q: dict) -> None:
        """A signed check-in's query."""
        ai, got = (q.get("ai") or [""])[0], (q.get("pick") or [""])[0]
        with self.lock:
            if ai in ("claude", "gpt"):
                self.now, self.at, self.old = ai, self.clock(), False
                if self._pick and (got == str(self._pick[0]) or ai == self._pick[1]):
                    self._pick = None
            elif "v" in q or not self.now:   # (its short look whether the Mac is there has no ai: no news)
                self.now, self.old, self._pick = None, True, None

    def handed(self, which: str) -> None:
        """Puffs' own POST /model."""
        with self.lock:
            if self.now:
                self.now, self.at = which, self.clock()

    def _look(self) -> None:
        if self._pick and self.clock() - self._pick[2] > REACH_S:
            self._pick, self._missed = None, self.clock()

    def reachable(self) -> bool:
        return self.at > 0 and self.clock() - self.at <= REACH_S

    def send(self, which: str) -> bool:
        """The app's pick, for Puffs. False: it can't be reached, nothing is sent."""
        with self.lock:
            self._look()
            if not self.reachable():
                return False
            self._missed = 0.0
            if self._pick or which != self.now:
                self._id = max(self._id + 1, int(self.clock() * 10) & 0x3FFFFFFF)
                self._pick = (self._id, which, self.clock())
            return True

    def offer(self) -> dict | None:
        with self.lock:
            self._look()
            return {"id": self._pick[0], "use": self._pick[1]} if self._pick else None

    def show(self, state: dict) -> dict:
        """The switch's state() with what Puffs has, for /health. off: the picker is greyed out."""
        with self.lock:
            self._look()
            if self.old or state["now"] == "other":
                return state
            out = {**state, "now": self.now or state["now"]}
            if not self.reachable():
                out.update(off=True, note="Puffs can't be reached right now.")
            elif self._pick:
                out.update(sending=self._pick[1], note="Sending to Puffs\u2026")
            elif self._missed and self.clock() - self._missed < 60:
                out["note"] = "Puffs didn't answer, so nothing changed."
            return out


class ModelSwitch:
    def __init__(self, cfg: dict, brain, ready: dict | None = None, path: Path | str | None = CHOICE_FILE, log=print,
                 allowed=None):
        """ready: {"openai": callable} says whether that one is signed in. path None: nothing is kept (tests).
        allowed: does the owner still let OpenAI see what it needs? None: not asked."""
        self.cfg, self.brain, self.ready, self.log = cfg, brain, ready or {}, log
        self.path = Path(path).expanduser() if path else None
        self.lock = threading.Lock()
        self.on_puffs = OnPuffs()
        saved = self._saved()
        # a "claude-code" or "command" bridge keeps its own brain
        if cfg.get("brain") == "api" and saved == "openai" and allowed is not None and not allowed():
            # a yes taken back (the Mac app's "What OpenAI can see"): mail sorting and watches would go on sending it
            log(f"model: {NAMES['api']} answers: OpenAI was chosen, but may no longer see notes, mail and cameras")
        elif cfg.get("brain") == "api" and saved == "openai":
            cfg["provider"] = PROVIDER[saved]   # kept even if its sign-in is gone: asks then say so, never a silent swap
            log(f"model: {NAMES[saved]} answers (chosen earlier)")

    @property
    def current(self) -> str:
        brain = self.cfg.get("brain", "api")
        return "openai" if brain == "api" and self.cfg.get("provider") == "gpt" else brain

    def state(self) -> dict:
        return {"now": PROVIDER.get(self.current, "other"), "gpt_ready": self._is_ready("openai")}

    def from_app(self, which: str) -> dict:
        """A pick in the Mac app: Puffs' to take (it hands it back here by itself). The answer to the app: "now" is what was
        asked when it's on its way, so an app that knows no "sending" shows no error."""
        p = self.on_puffs
        if p.old or self.cfg.get("brain", "api") != "api" or not self._is_ready(which):
            say = self.choose(which)
            return {**self.state(), "say": say}
        if not p.send(PROVIDER[which]):
            return {**p.show(self.state()), "say": "Puffs can't be reached right now, so nothing changed."}
        self.log(f"model: {NAMES[which]} picked in the Mac app, for Puffs to take")
        return {**p.show(self.state()), "now": PROVIDER[which], "say": ""}

    def _saved(self) -> str | None:
        try:
            got = json.loads(self.path.read_text()).get("brain") if self.path else None
        except (OSError, ValueError, AttributeError):
            return None
        return got if isinstance(got, str) and got in NAMES else None

    def _save(self, which: str) -> bool:
        if not self.path:
            return True
        tmp = self.path.with_suffix(".tmp")
        try:
            self.path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            fd = os.open(tmp, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600)
            with os.fdopen(fd, "w") as f:
                json.dump({"brain": which}, f)
            tmp.replace(self.path)
            return True
        except OSError as e:
            self.log(f"model: the choice wasn't saved ({type(e).__name__})")
            return False

    def _is_ready(self, which: str) -> bool:
        check = self.ready.get(which)
        try:
            return True if check is None else bool(check())
        except Exception as e:   # noqa: BLE001 - a broken sign-in check means not signed in
            self.log(f"model: {NAMES[which]} sign-in check failed ({type(e).__name__})")
            return False

    def choose(self, which: str) -> str:
        """Switches, and returns the line to say."""
        if which not in NAMES:
            raise ValueError("unknown model")
        with self.lock:
            if self.cfg.get("brain", "api") != "api":
                return "This Mac is set up another way, so I can't switch from here."
            if which == self.current:
                return f"You're already talking with {NAMES[which]}."
            if not self._is_ready(which):
                return f"{NAMES[which]} isn't set up on the Mac yet, so I'm staying with {NAMES[self.current]}."
            kept = self._save(which)
            self.brain.history = puffs_llm.plain(self.brain.history)   # the words go along: see the top of this file
            self.cfg["provider"] = PROVIDER[which]
            self.brain.timed_out = None   # "try again" must not resend an old question to the other one
            self.log(f"model: {NAMES[which]} answers now")
            return f"Okay, you're talking with {NAMES[which]} now." + ("" if kept else " Only until the bridge restarts, though.")

    def said(self, text: str) -> str | None:
        """The line to say when this was about the model, or None for a normal ask."""
        which = wanted(text)
        if which == "which":
            return f"You're talking with {NAMES[self.current]}." if self.current in NAMES else None
        return self.choose(which) if which else None
