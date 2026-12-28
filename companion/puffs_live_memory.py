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
import time
import uuid
from pathlib import Path

import puffs_sonos

CALLS_FILE = Path("~/Documents/Puffs/Logs/live-calls.jsonl").expanduser()   # with the rest of Puffs (owner, 20 Dec)
KEEP_CALLS = 1000
MOST_TURNS, MOST_CHARS = 12, 600          # of the talk before a call
MOST_BACK = 12                            # exchanges of a call kept for the next asks; the chat log has them all
DRAW_AGAIN_S = 180                        # the same picture asked again this soon is the carried talk, not them
DRAWN_SAID = ("That picture was just drawn and is on their screen. Draw again only if they ask for a change to it; "
              "say in a few words that it's there.")

SHARED = {"list_add", "list_read", "vault_search", "vault_read", "remember", "forget", "music", "web_search", "web_fetch",
          "vault_append", "vault_update", "handoff_to_desktop"}   # watches and alerts can be about mail: not here
PRIVATE = {"mail_search", "mail_read", "calendar", "draft_email", "draft_read"}
_PRIVATE = re.compile(r"\b(?:e-?mails?|g?mail|inbox|calendar|appointments?|meetings?|schedules?|drafts?|invit(?:e|ation)s?)\b", re.I)
_CAMERA = re.compile(r"\((?:tapped under the alert|asked about the alert|about the alert|about the camera)|"
                     r"\b(?:cameras?|videos?|clips?|alerts?|doorbell|driveway)\b", re.I)


AGAIN = re.compile(r"\b(again|another|redraw|re-draw|one more|new one|different)\b", re.I)


def _subject_words(subject: str) -> set:
    return set(re.findall(r"[a-z]{4,}", (subject or "").lower()))


def note_drawn(tools, subject: str, animated: bool, late: bool = False) -> None:
    """A drawing was asked for, by any path (a call, the talk button): when, what, moving or not. The tools outlive
    calls, so the next call's carried talk can say it (before) and the guard can see it (drawn_again). late: it
    never reached the keychain, the call had closed (puffs_live_link: sent as the next call starts)."""
    if tools is not None and subject:
        tools.drawn = (time.monotonic(), " ".join(subject.split())[:160], animated is True) + (("late",) if late else ())


def drawn_again(last, subject: str, animated: bool, now: float | None = None) -> bool:
    """The same picture again, just after it was drawn: the next call reads the ask in the talk it carries
   . A changed picture (fewer than half its words
    the same), or the still one again moving, goes through; so does an explicit "again" (CallTools.again)."""
    if not last or (now if now is not None else time.monotonic()) - last[0] > DRAW_AGAIN_S or last[2] != animated:
        return False
    words = _subject_words(subject)
    return bool(words) and 2 * len(words & _subject_words(last[1])) >= len(words)


def drawn_line(tools, minutes: float) -> str:
    """What the carried talk says about the last drawing, so the model's own "already done" rule can work."""
    last = getattr(tools, "drawn", None) if tools is not None else None
    if not last or time.monotonic() - last[0] > minutes * 60:
        return ""
    if last[3:] == ("late",):   # Told "sent to their screen", it never got there
        return (f"[asked to draw: {last[1]}{' (moving)' if last[2] else ''}; the last call closed before it reached their "
                "screen, so it is being drawn now, as this call starts. Don't call draw for it again]")
    return f"[drew: {last[1]}{' (moving)' if last[2] else ''}; it was sent to their screen]"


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
    out = out[-2 * MOST_TURNS:]
    drew = drawn_line(getattr(brain, "tools", None), brain.cfg.get("memory_minutes", 10) if isinstance(getattr(brain, "cfg", None), dict) else 10)
    if drew and out and out[-1][0] == "puffs":   # only with talk carried: with none, nothing asks for it again
        out[-1] = ("puffs", f"{out[-1][1]} {drew}")
    return out


SHORT_WORDS = 3   # as the keychain's LIVE_SHORT_WORDS and LIVE_SHORT_MS (live_logic.h)
SHORT_S = 3.0


def exchanges(said: list, at: list | None = None) -> list[tuple[str, str]]:
    """[[who, words], ...] of a call -> [(question, answer)]: words left unanswered join the next ones. Puffs beginning
    on a pause in your sentence (under SHORT_WORDS, then more of yours: one sentence in
    three rows) is the start of its reply to the whole sentence; at: when each began (without, rows stay as said)."""
    items = [(who, " ".join(words.split())) for who, words in said]
    out, q, carry = [], "", ""
    for i, (who, words) in enumerate(items):
        if who == "you":
            q = f"{q} {words}".strip()
            continue
        if not words:
            continue
        words, carry = f"{carry} {words}".strip(), ""
        more_of_yours = at is not None and len(at) == len(items) and i + 1 < len(items) and items[i + 1][0] == "you" \
            and items[i + 1][1] and at[i + 1] - at[i] < SHORT_S
        if q and more_of_yours and len(words.split()) < SHORT_WORDS:
            carry = words
        elif q:
            out.append((q, words))
            q = ""
        elif out:
            out[-1] = (out[-1][0], out[-1][1] + " " + words)
    if carry and q:
        out.append((q, carry))
    return out


MORE_WORDS = 2   # their words hold this many more than the note GPT passed: the note is redone from them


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

    def saved_line(self) -> str:
        """The line Puffs shows once a note is kept: written here, never by GPT, so it shows even if the voice is cut."""
        rec = next((r for r in getattr(self.cameras, "recent", []) if r.get("id") == self.eid), None)
        if rec and rec.get("ts"):
            return "Saved to the " + time.strftime("%-I:%M %p", time.localtime(rec["ts"])) + " alert"
        return "Saved to the alert"


    def keep_unnoted(self, said: list) -> str | None:
        """After a call about a camera video: if GPT never called video_note, their own words are kept, once; if it
        did but passed fewer words than they said (who, without the why), the note is redone from their words.
        A question keeps nothing (Cameras.teach tells the two apart)."""
        self.turns = sum(1 for who, w in said if who == "you" and w.strip())
        words = " ".join(" ".join(w.split()) for who, w in said if who == "you").strip()[:400]
        self._words = words
        if self.cameras is not None and self.eid and self.notes_made:
            # GPT's note can drop what they said (who, but not why): their own words, when they hold more, put it right
            if self.said and len(words.split()) > len(self.said.split()) + MORE_WORDS:
                done = self.cameras.teach(self.eid, words, fix=self.said)
                self.outcome = "noted in the call, completed from their words" if done else "noted in the call"
                if not done and self._unread():
                    self.outcome = "noted in the call, their words kept beside it"
                return done
            self.outcome = "noted in the call"
            return None
        if self.cameras is None or not self.eid:
            self.outcome = "not about a saved video"
            return None
        if not words:
            self.outcome = "no words heard: nothing to keep"   # (the keychain says so: "That didn't get saved")
            return None
        done = self.cameras.teach(self.eid, words)
        self.outcome = "kept after the call" if done else "a question: nothing kept"
        if not done and self._unread():
            self.outcome = "kept after the call as said"
        return done

    def _unread(self) -> bool:
        """teach couldn't read their words (not a question): keep them as they were."""
        if getattr(self.cameras, "last_teach", "") != "failed" or not hasattr(self.cameras, "keep_words"):
            return False
        return self.cameras.keep_words(self.eid, self._words)

    def tell_line(self) -> str | None:
        """One line per call about a camera video: counts and
        what happened to the note, never the words."""
        if not self.eid:
            return None
        return (f"tell puffs (Mac): your turns {getattr(self, 'turns', 0)}, notes in the call {self.notes_made}, "
                f"{getattr(self, 'outcome', 'not checked')}")


class Finder:
    """Music by name, found and started by the keychain itself, so it is the same
    with the Mac on or off. A lookup asks it over the call's own line and waits here for its words."""
    WAIT_S = 75                          # the keychain's own waits end before this

    def __init__(self):
        self.on = False
        self.asked = False               # something may be waiting on the keychain for the call's end
        self.lock, self.waiting = threading.Lock(), {}

    def ask(self, query: str, room, tell) -> str:
        id_, got = uuid.uuid4().hex[:12], {"done": threading.Event(), "text": ""}
        with self.lock:
            self.waiting[id_] = got
        try:
            tell(find={"id": id_, "query": self.cut(query, 79), "room": self.cut(room if isinstance(room, str) else "", 39)})
            self.asked = True
            got["done"].wait(self.WAIT_S)
        finally:
            with self.lock:
                self.waiting.pop(id_, None)
        return got["text"] or "Puffs didn't say how it went. The music may or may not have started: don't say that it plays."

    def drop(self, tell) -> bool:
        """They paused, or don't want it after all: what waits on the keychain for the call's end is let go (its pill on
        home goes too). True: one may have waited. Leaving Messages or hanging up never calls this (27 Dec)."""
        if self.asked:
            self.asked = False
            tell(find={"id": "", "query": "", "room": ""})
            return True
        return False

    @staticmethod
    def cut(text: str, most: int) -> str:
        return text.strip().encode()[:most].decode(errors="ignore")   # as many bytes as the keychain takes, letters whole

    def answer(self, body: bytes) -> tuple[int, bytes]:
        """POST /live/found {"id", "text"}, from the keychain."""
        try:
            d = json.loads(body)
            id_, text = d["id"], d["text"]
            assert isinstance(id_, str) and isinstance(text, str)
        except (ValueError, KeyError, TypeError, AssertionError):
            return 400, b"{}"
        with self.lock:
            got = self.waiting.get(id_)
        if got is None:
            return 404, b"{}"
        got["text"] = text.strip()[:1000]
        got["done"].set()
        return 200, b'{"ok": true}'


# What kind of music a name is (27 Dec 7:40 PM: a playlist asked for by its bare title reached Sonos as only that, and a made-up station
# by that name was started in place of the playlist; Sonos said yes and nothing loaded). The kind goes along in the words
# Sonos' search gets; a name whose kind isn't known is a playlist, a station only when they ask for one.
KINDS = ("playlist", "album", "song", "artist", "station")
KIND = {"type": "string", "enum": list(KINDS), "description": "For play_recent: what the query is. A title you don't surely know as "
        "an album, a song or an artist is playlist, and so is a mood, a genre or an occasion. station only if they said "
        "station or radio. Any other action: playlist"}
_SAYS_KIND = re.compile(r"\b(playlists?|albums?|songs?|tracks?|soundtracks?|stations?|radio|artists?|by)\b", re.I)


def with_kind(query: str, kind=None) -> str:
    q = query.strip()
    if _SAYS_KIND.search(q) or kind == "artist":     # an artist's name as it is: that has worked
        return q
    return f"{q} station" if kind == "station" else f"the {kind if kind in KINDS else 'playlist'} {q}"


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
    ANY_MUSIC = ("Control the user's Sonos speakers: play, pause, next, volume, shuffle, repeat, which room, and playing any "
                 "music by name: a song, album, artist, playlist, station, or a mood or kind of music ('relaxing Christmas "
                 "music in the office'). That is action play_recent, with everything they said about the music in query, the "
                 "artist and the music service too if named, and nothing else, and in kind what it is. Most music starts only once the call is over: "
                 "say so when the result does; it goes on even if they hang up or leave Messages. Action cancel ('never mind', "
                 "'don't play it') drops music that still waits for that, and nothing else; action pause drops it too. A request that names no "
                 "music ('play some music', 'resume', 'hit play') is action resume: it presses Play on what is already loaded. "
                 "Also answers what's playing. Never say something plays unless the result says so. "
                 + puffs_sonos.MUSIC_ROOMS)
    # the talk button says the result itself; in a call GPT's words are all there is, and none came out as "didn't go through"
    SPOKEN = "One call is enough: the result is spoken for you, so add nothing after it."
    SAY_IT = "One call is enough. Then always say what the result says; if nothing plays, say why."
    ONLY_RECENT = ("Not played, nothing changed: that isn't in their recent music, and with Find any music switched off that is all "
                   "that can be started by name. The switch is on Puffs, in Settings, AI. Say that; don't ask them to say it again.")
    SHOWN = "It's on their screen. Say in a sentence or two that it's there; never read the list out."

    def __init__(self, tools, about: About, cfg: dict | None = None, tell=lambda **k: None, switch=None, finder=None):
        """switch: the main Claude/GPT switch. With GPT on, every press of talk is a call, so it has to be heard here."""
        self._tools, self._about, self._tell, self._switch = tools, about, tell, switch
        self._find = finder if finder is not None and finder.on else None   # this call's own answer to that
        self._private = (cfg or {}).get("voice_personal") is True and (cfg or {}).get("voice_private") is True
        self.again = False               # their latest words ask for it again ("again", "another"): the guard steps aside

    def __getattr__(self, name):
        return getattr(self._tools, name)

    def definitions(self) -> list[dict]:
        have = self._tools.definitions()
        if not (self._private or self._about.eid):
            have = [d for d in have if d["name"] != "alert_done"]
        if self._find:
            have = [self._any_music(d) if d["name"] == "music" else d for d in have]
        have = [{**d, "description": d["description"].replace(self.SPOKEN, self.SAY_IT)} if d["name"] == "music" else d for d in have]
        have = have + ([self.CLAUDE] if self._switch else []) + [self.SHOW]
        return have + ([self.NOTE] if self._about.cameras else [])

    def _any_music(self, d: dict) -> dict:
        sch = d.get("input_schema") or {}
        return {**d, "description": self.ANY_MUSIC, "input_schema": {
            **sch, "properties": {**(sch.get("properties") or {}), "kind": KIND}, "required": [*(sch.get("required") or []), "kind"]}}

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

    def _drawn_again(self, args) -> bool:
        if self.again or not isinstance(args, dict) or not isinstance(args.get("subject"), str):
            return False
        return drawn_again(getattr(self._tools, "drawn", None), args["subject"], args.get("animated") is True)

    def _found(self, args: dict) -> tuple[str, bool]:
        """The rooms are grouped on the Mac first (several, a named group, or one room out of a bigger group), so
        the keychain's search starts on exactly them, now or after the call (27 Dec: one speaker named, its whole
        big group played). The keychain is handed the group's leader."""
        room, said, label = args.get("room"), "", ""
        pick = getattr(self._tools, "music_find_room", None)
        if callable(pick):
            try:
                room, said, label = pick(args)
            except Exception as e:   # no such room, no speakers: nothing asked of the keychain
                return str(e), True
        log = getattr(getattr(self._tools, "sonos", None), "log", None)
        if callable(log):   # what the model took it for; never the title
            kind = args.get("kind")
            log(f"music: asked by voice, kind {kind if kind in KINDS else 'missing' if not kind else 'unknown'}")
        text = self._find.ask(with_kind(args["query"], args.get("kind")), room, self._tell)
        if label and isinstance(room, str) and room:   # "starts it in Den" -> "starts it upstairs"
            text = text.replace(f" in {room} by itself", f" {puffs_sonos.where(label)} by itself")
        if text.startswith("Not played: Sonos couldn't find"):   # a name as heard: the nearest one (27 Dec)
            near = getattr(self._tools, "music_closest", lambda q: "")(args["query"])
            if near:
                text += f" The closest in their recent music is \"{near}\": ask in one short question whether they meant that."
        return (text + (" " + said if said else "")), False

    def _act(self, name: str, args: dict) -> tuple[str, bool]:
        if isinstance(args, dict) and self._not_ours(name, args):
            return "That is about their mail, which live voice can't use yet. The talk button can, with Puffs on Mac + Anthropic.", True
        if name == "draw" and self._drawn_again(args):
            return DRAWN_SAID, False
        if name == "music" and self._find and isinstance(args, dict) and args.get("action") == "play_recent" \
                and isinstance(args.get("query"), str) and args["query"].strip():   # Puffs finds it, as with the Mac off
            return self._found(args)
        if name == "music" and self._find and isinstance(args, dict) and args.get("action") == "cancel":   # "never mind" (27 Dec)
            if self._find.drop(self._tell):
                return "Cancelled: the music that waited for the call's end won't start. Nothing else changed.", False
            return "Nothing was waiting to start. Nothing changed.", False
        if name == "music" and self._find and isinstance(args, dict) and args.get("action") == "pause":
            self._find.drop(self._tell)
        if name == "music" and self._find and isinstance(args, dict):   # ours alone: the bridge's own tool has no "kind"
            args = {k: v for k, v in args.items() if k != "kind"}
        out, bad = self._tools.run(name, args)
        if bad:
            if name == "music" and not self._find and "in your recent music" in str(out):
                return self.ONLY_RECENT, True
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
            note_drawn(self._tools, self._tools.last_draw, getattr(self._tools, "last_draw_anim", False) is True)
            self._tell(draw=self._tools.last_draw, **({"animated": True} if getattr(self._tools, "last_draw_anim", False) is True else {}))
            self._tools.last_draw = None
            self._tools.last_draw_anim = False
        if name == "voice_note" and getattr(self._tools, "last_vnote", False) is True:   # Puffs records (firmware live.c)
            self._tell(vnote=True)
            self._tools.last_vnote = False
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
            out = self._about.note(words)
            if not out.startswith("There was nothing"):
                self._tell(saved=self._about.saved_line())   # one plain line on their screen, whatever the voice says
            return out, False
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


def keep(brain, said: list, log_exchange=lambda q, a: None, at: list | None = None) -> int:
    """After a call: into the talk the next ask remembers, and into the day's chat log, as any ask."""
    got = exchanges(said, at)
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
