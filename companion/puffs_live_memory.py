"""What a live call shares with the rest of Puffs (owner, 21 Dec 10:48 AM: a full lift and shift):
the last minutes of talk, the camera video or alert it is about, and what was said, afterwards.

Live calls go to OpenAI, which can keep them for 30 days unless zero data retention is approved. The owner
doesn't want that for personal data (21 Dec 10:53 AM), so a call starts with nothing at all until:
  "voice_personal"  the recent talk, notes, lists and memories (off); the two below need it too
  "voice_private"   mail, calendar and email drafts (off)
  "voice_cameras"   what the cameras and alerts said, with the names in it (off)
From the first turn that touched one of these, nothing later is passed on: "and who sent it?" after a mail
question is about mail too. The word check below is a second net, for answers given without a tool.
"""
from __future__ import annotations

import datetime as dt
import json
import os
import re
import threading
from pathlib import Path

CALLS_FILE = Path("~/Documents/Puffs/Logs/live-calls.jsonl").expanduser()   # with the rest of Puffs (owner, 20 Dec)
KEEP_CALLS = 1000
MOST_TURNS, MOST_CHARS = 12, 600          # of the talk before a call
MOST_BACK = 12                            # exchanges of a call kept for the next asks; the chat log has them all

SHARED = {"list_add", "list_read", "vault_search", "vault_read", "remember", "forget", "music", "web_search", "web_fetch",
          "vault_append", "vault_update", "handoff_to_desktop"}   # watches and alerts can be about mail: not here
PRIVATE = {"mail_search", "mail_read", "calendar", "draft_email", "draft_read"}
_PRIVATE = re.compile(r"\b(?:e-?mails?|g?mail|inbox|calendar|appointments?|meetings?|schedules?|drafts?|invit(?:e|ation)s?)\b", re.I)
_CAMERA = re.compile(r"\((?:tapped under the alert|asked about the alert|about the alert|about the camera)|"
                     r"\b(?:cameras?|videos?|clips?|alerts?|doorbell|driveway)\b", re.I)


def _words(content) -> tuple[str, set]:
    """(what was said, the tools used) of one message in the brain's history."""
    if isinstance(content, str):
        return content, set()
    said, used = [], set()
    for b in content or []:
        get = b.get if isinstance(b, dict) else lambda k, b=b: getattr(b, k, None)
        kind = get("type") or ""
        if kind == "text":
            t = get("text") or ""
            try:                          # Claude's answers are kept as the JSON it wrote
                got = json.loads(t)
                t = got["say"] if isinstance(got, dict) and isinstance(got.get("say"), str) else t
            except (ValueError, KeyError):
                pass
            if t != "(thinking)":
                said.append(t)
        elif kind.endswith("tool_use"):
            used.add(get("name") or "?")
    return " ".join(said), used


def before(brain, cfg: dict) -> list[tuple[str, str]]:
    """The talk of the last minutes, as [("you" | "puffs", words)], that may be passed on."""
    if cfg.get("voice_personal") is not True or brain is None or brain._fresh():
        return []
    turns: list[list] = []                # [question, answer, tools]
    if cfg.get("brain") == "openai":
        turns = [[q, a, set()] for q, a in list(brain.openai_history)]
    else:
        for m in list(brain.history):
            said, used = _words(m.get("content"))
            if m.get("role") == "user" and said:
                turns.append([said, "", set()])
            elif m.get("role") == "assistant" and turns:
                turns[-1][1] = (turns[-1][1] + " " + said).strip()
                turns[-1][2] |= used
    allowed = SHARED | (PRIVATE if cfg.get("voice_private") is True else set())
    out: list[tuple[str, str]] = []
    for q, a, used in turns:
        both = q + " " + a
        if used - allowed or (cfg.get("voice_private") is not True and _PRIVATE.search(both)) \
                or (cfg.get("voice_cameras") is not True and _CAMERA.search(both)):
            break
        if a:
            out += [("you", q[:MOST_CHARS]), ("puffs", a[:MOST_CHARS])]
    return out[-2 * MOST_TURNS:]


def exchanges(said: list) -> list[tuple[str, str]]:
    """[[who, words], ...] of a call -> [(question, answer)]: words left unanswered join the next ones."""
    out, q = [], ""
    for who, words in said:
        words = " ".join(words.split())
        if who == "you":
            q = f"{q} {words}".strip()
        elif words and q:
            out.append((q, words))
            q = ""
        elif words and out:
            out[-1] = (out[-1][0], out[-1][1] + " " + words)
    return out


class About:
    """The camera video or alert a call is about; empty unless the owner allowed it."""

    def __init__(self, cfg: dict, eid: str, brain=None, cameras=None, watcher=None):
        self.eid, self.text, self.brain, self.cameras, self.said = "", "", brain, None, ""
        self.notes_made = 0              # video_note calls in this call
        if cfg.get("voice_personal") is not True or cfg.get("voice_cameras") is not True:
            return
        last = getattr(brain, "last_about", None) if brain is not None and not brain._fresh() else None
        if not eid and last:              # "no, that was my wife", said by starting a call
            eid, self.said = last["id"], last["said"]
        if eid and cameras is not None and cameras.knows(eid):
            self.eid, self.cameras, self.text = eid, cameras, cameras.asking(eid)
        elif eid and watcher is not None and cfg.get("voice_private") is True:   # an alert's details can be mail
            self.eid, self.text = eid, watcher.about_alert(eid)

    def note(self, words: str) -> str:
        """What they said about the video, kept as Tell Puffs keeps it."""
        self.notes_made += 1
        done = self.cameras.teach(self.eid, words, fix=self.said) if self.said else self.cameras.teach(self.eid, words)
        if done:
            self.said = words
            if self.brain is not None:
                self.brain.talked_about(self.eid, words)
        return done or "There was nothing to keep in that. " + self.text


    def keep_unnoted(self, said: list) -> str | None:
        """After a call about a camera video in which GPT never called video_note (owner, 21 Dec 8:19 PM: "This is
        Robin putting recycling in the driveway" got "Okay. Got it." and nothing was kept): their own words, once.
        A question keeps nothing (Cameras.teach tells the two apart)."""
        if self.cameras is None or not self.eid or self.notes_made:
            return None
        words = " ".join(" ".join(w.split()) for who, w in said if who == "you").strip()[:400]
        return self.cameras.teach(self.eid, words) if words else None


class CallTools:
    """The bridge's tools for one call, with "video_note" when the call is about a camera video. Without the
    owner's yes to mail ("voice_private"), mail watches and the waiting alerts stay out of it.
    tell(added=True) / tell(watch=id, show=plan): what the keychain shows meanwhile."""

    NOTE = {"name": "video_note", "description": "Keep what they say about the camera video they just watched: who or "
            "what it was, or that the description was wrong. Pass on their own words, whole.",
            "input_schema": {"type": "object", "properties": {"words": {"type": "string"}}, "required": ["words"],
                             "additionalProperties": False}}

    CLAUDE = {"name": "use_claude", "description": "Switch Puffs from OpenAI (GPT) to Anthropic (Claude), for everything, from the next time they "
              "press talk. Only when they ask to switch to Anthropic or Claude, or to stop using OpenAI or GPT.",
              "input_schema": {"type": "object", "properties": {}, "additionalProperties": False}}

    # a list for their screen (owner, 22 Dec 12:23 PM: a recipe's ingredients and steps): the voice can't carry it
    SHOW = {"name": "show_text", "description": "Show a list on their screen in Messages, as Puffs' message: for an answer "
            "that is naturally a list or steps (a recipe, directions, a checklist). Short Markdown only: \"## Heading\" "
            "lines, \"- item\" lines, \"1. step\" lines; no tables or links. Then say one or two sentences, never the list.",
            "input_schema": {"type": "object", "properties": {"markdown": {"type": "string"}}, "required": ["markdown"],
                             "additionalProperties": False}}
    SHOWN = "It's on their screen. Say in a sentence or two that it's there; never read the list out."

    def __init__(self, tools, about: About, cfg: dict | None = None, tell=lambda **k: None, switch=None):
        """switch: the main Claude/GPT switch. With GPT on, every press of talk is a call, so it has to be heard here."""
        self._tools, self._about, self._tell, self._switch = tools, about, tell, switch
        self._private = (cfg or {}).get("voice_personal") is True and (cfg or {}).get("voice_private") is True

    def __getattr__(self, name):
        return getattr(self._tools, name)

    def definitions(self) -> list[dict]:
        have = self._tools.definitions()
        if not (self._private or self._about.eid):
            have = [d for d in have if d["name"] != "alert_done"]
        have = have + ([self.CLAUDE] if self._switch else []) + [self.SHOW]
        return have + ([self.NOTE] if self._about.cameras else [])

    def for_call(self) -> str:
        """What the watch and alert tools need to know."""
        w = getattr(self._tools, "watcher", None)
        if w is None:
            return ""
        out = [w.list_for_brain(skip=() if self._private else ("mail",))]
        if self._private:
            alerts, addrs = w.alerts_for_brain()
            out.append(alerts)
            self._tools.seen_addrs = getattr(self._tools, "seen_addrs", set()) | addrs
        elif self._about.eid:
            out.append(f"The alert this call is about has the id {self._about.eid}.")
        return "\n".join(x for x in out if x)

    def note_exists(self, path) -> bool:
        try:
            return self._tools.vault.exists(path)
        except Exception:   # noqa: BLE001 - a bad path: the tool itself says so
            return False

    def _not_ours(self, name: str, args: dict) -> bool:
        """Is this about mail, or an alert the call isn't about?"""
        if self._private:
            return False
        if name == "alert_done":
            return not self._about.eid or args.get("id") != self._about.eid
        if name == "create_watch":
            return args.get("source") == "mail"
        if name in ("confirm_watch", "stop_watch"):
            w = getattr(self._tools, "watcher", None)
            return bool(w and (w._w(args.get("id")) or {}).get("source") == "mail")
        return False

    def _act(self, name: str, args: dict) -> tuple[str, bool]:
        if isinstance(args, dict) and self._not_ours(name, args):
            return "That is about their mail, which live voice can't use yet. The talk button can, with Puffs on Mac + Anthropic.", True
        out, bad = self._tools.run(name, args)
        if bad:
            return out, bad
        if name == "music" and getattr(self._tools, "music_card", None):       # now playing, as the talk path shows it
            self._tell(card=self._tools.music_card)
            self._tools.music_card = None
        d = getattr(self._tools, "last_draft", None)
        if name in ("draft_email", "draft_read") and d:     # the email itself, whole, in Messages (owner, 21 Dec 7:04 PM)
            to = ", ".join(d.get("to") or [])
            head = (f"To: {to}\n" if to else "") + (f"Subject: {d.get('subject')}\n" if d.get("subject") else "")
            self._tell(draft=(head + "\n" + str(d.get("body") or "").strip()).strip()[:4000])
            self._tools.last_draft = None
        if name == "show_place" and getattr(self._tools, "place_card", None):   # the place card, as the talk path's
            self._tell(card=self._tools.place_card)
            self._tools.place_card = None
        if name == "draw" and getattr(self._tools, "last_draw", None):   # the keychain draws it (firmware live.c)
            self._tell(draw=self._tools.last_draw, **({"animated": True} if getattr(self._tools, "last_draw_anim", False) is True else {}))
            self._tools.last_draw = None
            self._tools.last_draw_anim = False
        if name == "create_watch":
            w = getattr(self._tools, "last_proposal", None) or {}
            self._tell(watch=w.get("id", ""), show=w.get("plan", ""))
        elif name in ("confirm_watch", "stop_watch"):      # answered by voice: the buttons go
            self._tell(watch="", show="")
        if name in getattr(self._tools, "ACTION_TOOLS", ()) and not str(out).startswith(("Not saved", "Already")):
            self._tell(added=True)                          # the green tick
        return out, bad

    def run(self, name: str, args: dict) -> tuple[str, bool]:
        if name == "show_text":
            md = args.get("markdown") if isinstance(args, dict) else None
            if not isinstance(md, str) or not md.strip():
                return "The list was missing.", True
            self._tell(text=md.strip()[:3000])
            return self.SHOWN, False
        if name == "use_claude" and self._switch:
            self._switch.choose("api")
            return ("Done: Claude answers from the next time they press talk." if self._switch.current == "api"
                    else "It didn't switch."), self._switch.current != "api"
        if name != "video_note" or not self._about.cameras:
            return self._act(name, args)
        words = args.get("words")
        if not isinstance(words, str) or not words.strip():
            return "The words were missing.", True
        try:
            return self._about.note(words), False
        except Exception as e:   # noqa: BLE001 - the call goes on whatever happens
            return f"That didn't work ({type(e).__name__}).", True


class Weather:
    """A weather question in a call gets the card the talk path shows, and its forecast, without a web search."""

    def __init__(self, weather, is_ask, show):
        self.weather, self.is_ask, self.show, self.here = weather, is_ask, show, threading.local()
        self.shown = None                # one card a question, however often it is looked up

    def lookup(self, look):
        def run(talk: str):
            self.here.facts = None
            asked = talk.rsplit("Person: ", 1)[-1].split("\nPuffs: ")[0] if "Person: " in talk else ""
            if self.weather and self.is_ask(asked):
                there = self.weather.for_place(asked)       # another town, when one is named
                card = there["card"] if there else self.weather.for_question()
                if there:
                    self.here.facts = (f"The weather they asked about, from Open-Meteo: {there['claude']} The keychain shows "
                                       "it as a card, so answer in one short sentence.")
                if card and asked != self.shown:
                    self.shown = asked
                    self.show(card)
            return look(talk)
        return run

    def facts(self) -> str:
        return getattr(self.here, "facts", None) or (str(self.weather.for_claude() or "") if self.weather else "")


def keep(brain, said: list, log_exchange=lambda q, a: None) -> int:
    """After a call: into the talk the next ask remembers, and into the day's chat log, as any ask."""
    got = exchanges(said)
    for q, a in got:
        log_exchange(q, a)
    if brain is not None:
        for q, a in got[-MOST_BACK:]:
            brain.note_exchange(q, a)
    return len(got)


_file = threading.Lock()


def record(numbers: dict, path: Path | None = None) -> None:
    """One line a call, for tuning: times, counts, tool names and cost. Never a word that was said."""
    path = path or CALLS_FILE
    line = json.dumps({"at": dt.datetime.now().astimezone().isoformat(timespec="seconds"), **numbers})
    with _file:
        path.parent.mkdir(parents=True, exist_ok=True)
        old = path.read_text().splitlines()[-(KEEP_CALLS - 1):] if path.exists() else []
        tmp = path.with_suffix(".tmp")
        fd = os.open(tmp, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600)
        with os.fdopen(fd, "w") as f:
            f.write("\n".join(old + [line]) + "\n")
        tmp.replace(path)
