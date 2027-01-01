"""Live voice on the keychain. The sound goes straight between the keychain and OpenAI (WebRTC); the
bridge sets the call up, joins it for lookups and the limit, and tells the keychain how it's going.

  POST /live/call?voice=<name>&about=<alert id>   the keychain's offer (SDP); signed and sealed like every other
  request. about: the camera video or alert they are talking about (Tell Puffs, Reply); may be left out.
The answer stays open for the whole conversation, in frames of [type][length, 3 bytes little-endian][payload]:
  'S' OpenAI's answer (SDP), first     'L' state JSON {"s": "live" | "looking" | "ended", "why": ""}
  ('L' may also carry "added": true, something was saved: the green tick; and "watch": id with "show": its plan,
  a watch to confirm, or "watch": "" once it was answered; or "draw": subject, a picture for the keychain to
  draw itself; or "find": {"id", "room", "query"}, music by name for the keychain to find and start (only when its
  call came with &find=1: its own switch is on), answered with POST /live/found. "s" is then "looking". "left" in it:
  the rooms left out to ask about first, "Den|Loft"; "include": {"id", "yes"} is their answer to that question;
  "first": {"id", "do", "room"}, the setting for the room music starts in first, which is the keychain's (call with &first=1), answered the same way;
  "remind": {"id", "do", "when", "text"}, a reminder or timer, which the keychain keeps (call with &remind=1), answered the same way.)
  'D' an email draft, whole, as Puffs' bubble in Messages (To:, Subject:, a blank line, the body; plain text)
  'T' a list for Messages (show_text): short Markdown, "## Heading", "- item", "1. step"; it stands in for that
  turn's spoken words in the bubble
  'F' a card for Messages, the same JSON as in an ask's 'F' frame: the weather, or what's playing
  'U' words you said                   'W' words Puffs says
  (the first 'L' after 'S' carries "sid": the session's id, for a hang-up of the keychain's own)

A frame comes at least once every BEAT_S. If they stop once the call is up, the keychain carries it on by
itself (22 Dec: "Lost your Mac, so I ended the call" on weak Wi-Fi): its sound never came through
here. If this request breaks mid-call, the Mac lets go of the lookups (the keychain answers them) but keeps
watching: the quiet minute, ten minutes and the month's limit still end it. The keychain ends a call itself
with session.close, so neither side can leave a paid call running alone.
Off unless "live_voice": true in config.json. The key stays on this Mac. No sound is
kept. The words go where any ask's words go: the next asks' memory and the day's chat log.
"""
from __future__ import annotations

import hashlib
import json
import queue
import threading
import time

import puffs_ahead
import puffs_forecast
import puffs_household
import puffs_live
import puffs_live_memory
import puffs_notice

BEAT_S = 1
MOST_SDP = 16384
# A drawing asked at the end of a call, and hung up on while it was being looked up, went out on a
# line the keychain had already closed: never drawn, and the next call told it was "sent to their screen" (it said
# so). Kept instead, and sent as the next call starts, if it is this soon (the carried talk's own ten minutes).
PENDING_DRAW_S = 600
# First offered on the keychain's own check-in (GET
# /status, held open at home, so it goes out within a second); the next call is the fallback when it's away.
STATUS_DRAW_S = 120


class Link:
    """make_session(on_text, on_state, voice, about) -> a session with start(offer) -> answer, and stop.
    after(session): called once a call is over."""

    def __init__(self, make_session, log=print, after=lambda session: None):
        self.make_session, self.log, self.after = make_session, log, after
        self.hello = lambda voice: b""       # a GPT voice saying hello (Settings)
        self.again = lambda voice, skip, text_only=False: b""   # a "say that again?" line (live calls)
        self.kit = lambda have="": (404, b"")          # the keychain's copy of the key, for calls while the Mac is off
        self.place = lambda: (204, b"")                # the place ready for after a last or first day, for Puffs to keep
        self.can = {"video": False, "alerts": False}   # what a call may be about
        self.selftest = None                            # puffs_selftest, when the bridge has tools
        self.dictation = None                           # puffs_selftest_dictation, with it
        self.lock = threading.Lock()
        self.now = None
        self.setting, self.over = 0, None    # calls being set up; when the last one ended (time.monotonic)
        self.finder = puffs_live_memory.Finder()       # music by name, done on the keychain
        self.pending_draw = None                        # (when, subject, animated, seq, change): asked as the last call closed
        self.draw_vs: set = set()                       # the /status answers that carried it (the keychain echoes one)
        self.drew = lambda subject, animated, late: None   # what the next call's carried talk says (memory)
        self._out = threading.Lock()                    # a drawing goes out on the line, or is kept: never neither

    def talk(self) -> dict:
        """For the tools that restart things (tools/puffs_talk.py): is a talk open, and how long ago did the last one end."""
        with self.lock:
            s = self.now
            on = self.setting > 0 or (s is not None and not s.done.is_set())   # (carried on by the keychain: till it ends)
            return {"open": on, "ended_s": None if self.over is None else round(time.monotonic() - self.over, 1)}

    def call(self, offer: str, voice: str, send, about: str = "", find: bool = False, go_on: bool = False,
             first: bool = False, remind: bool = False) -> None:
        with self.lock:
            self.setting += 1
        try:
            self._call(offer, voice, send, about, find, go_on, first, remind)
        finally:
            with self.lock:
                self.setting -= 1
                self.over = time.monotonic()

    def _call(self, offer: str, voice: str, send, about: str = "", find: bool = False,
             go_on: bool = False, first: bool = False, remind: bool = False) -> None:
        """Runs one whole conversation; send(kind, payload) -> False once the keychain is gone."""
        offer, drawing = puffs_live_memory.drawing_of(offer)   # the drawing they pressed talk over
        self.finder.on = find                # each call says it anew
        self.finder.goes_on = go_on
        self.finder.first = first
        self.finder.remind = remind
        out: queue.Queue = queue.Queue()
        session, going = None, None
        line = [True]                       # the keychain still reads this call's frames

        def state(state, why="", card=None, draft=None, text=None, **more):
            with self._out:
                if more.get("draw") and not line[0]:
                    return self._keep_draw(more)
                out.put((b"D", draft.encode()) if draft else
                        (b"T", text.encode()) if text else
                        (b"F", json.dumps(card, ensure_ascii=False).encode()) if card else
                        (b"L", json.dumps({"s": state, "why": why, **more}).encode()))
        try:
            session = self.make_session(
                lambda who, words: out.put((b"U" if who == "you" else b"W", words.encode())), state, voice, about)
            if drawing and hasattr(session, "over_drawing"):
                session.over_drawing(*drawing)
            with self.lock:                  # one at a time: a new one ends the old one (the keychain restarted)
                old, self.now = self.now, session
            if old:
                old.stop()
            going = send(b"S", session.start(offer).encode())
            if going is not False and getattr(session, "sid", ""):
                going = send(b"L", json.dumps({"sid": session.sid}).encode())
            kept = self._take_draw()
            if kept and going is not False:  # no "s": the keychain's call state stays as it is (live.c)
                going = send(b"L", json.dumps({"draw": kept[1], **({"animated": True} if kept[2] else {}),
                                                 **({"change": kept[4]} if kept[4] else {})}).encode())
                if going is not False:
                    self.drew(kept[1], kept[2], False)
                    self.log("live voice: the drawing kept from the last call went out as this one started")
                else:
                    self._keep_draw({"draw": kept[1], "animated": kept[2], "change": kept[4]}, kept[0])
            if self.now is not session:      # replaced while it was still connecting
                session.stop()
            while going is not False:
                try:
                    kind, payload = out.get(timeout=BEAT_S)
                except queue.Empty:
                    kind, payload = b"L", b"{}"
                going = send(kind, payload)
                if kind == b"L" and json.loads(payload).get("s") == "ended":
                    break
        except puffs_live.LiveError as e:
            send(b"L", json.dumps({"s": "ended", "why": str(e)}).encode())
        finally:
            with self._out:                  # what never went out: a drawing is kept for the next call
                line[0] = False
                while True:
                    try:
                        kind, payload = out.get_nowait()
                    except queue.Empty:
                        break
                    if kind == b"L":
                        left = json.loads(payload)
                        if left.get("draw"):
                            self._keep_draw(left)
            carried = going is False and session is not None and hasattr(session, "let_go")
            if carried:                       # the line dropped: the call goes on from the keychain
                session.let_go()
                carried = getattr(session, "carried", False)
            with self.lock:
                if self.now is session and not carried:   # (carried: a new call still ends it)
                    self.now = None
            if session:
                if not carried:
                    session.stop()
                threading.Thread(target=self._after, args=(session,), daemon=True).start()

    def _after(self, session) -> None:
        self.after(session)                  # (one the keychain carried on: once that is over too)
        with self.lock:
            self.over = time.monotonic()

    def _keep_draw(self, more: dict, when: float | None = None) -> None:
        subject, animated = str(more.get("draw")), more.get("animated") is True
        self.pending_draw = (time.monotonic() if when is None else when, subject, animated, time.time_ns() // 1000000 % 2**31, str(more.get("change") or ""))
        self.draw_vs = set()
        self.drew(subject, animated, True)
        self.log("live voice: a drawing asked as the call closed is kept, for the keychain's next check-in")

    def _take_draw(self):
        with self._out:
            kept, self.pending_draw = self.pending_draw, None
            offered, self.draw_vs = self.draw_vs, set()
        if offered:                          # already on a check-in's answer: the keychain has it (one drawing only)
            return None
        return kept if kept and time.monotonic() - kept[0] <= PENDING_DRAW_S else None

    def status_draw(self) -> dict | None:
        """For GET /status: the kept drawing, while it's fresh; the keychain draws each seq once (mac_status.c)."""
        kept = self.pending_draw
        if not kept or time.monotonic() - kept[0] > STATUS_DRAW_S:
            return None
        return {"seq": kept[3], "subject": kept[1], **({"animated": True} if kept[2] else {}), **({"change": kept[4]} if kept[4] else {})}

    def status_sent(self, v: str, had_draw: bool) -> None:
        """The answer that went out (its key v), and whether it carried the drawing."""
        if had_draw and self.pending_draw:
            self.draw_vs.add(v)

    def status_seen(self, v: str) -> None:
        """A check-in naming the answer it last took: once that carried the drawing, it's handed over."""
        with self._out:
            kept = self.pending_draw
            if not (kept and v and v in self.draw_vs):
                return
            self.pending_draw, self.draw_vs = None, set()
        self.drew(kept[1], kept[2], False)
        self.log("live voice: the drawing asked as the call closed went to the keychain on its check-in")


AGAIN_BLANK = b"-1  \n"             # no line, no sound: the keychain shows and says nothing (voices_again_fetch)


def start(cfg: dict, tools, weather, log=print, brain=None, cameras=None, watcher=None,
          log_exchange=lambda q, a: None, weather_ask=lambda q: False,
          device_text=lambda t: t) -> Link | None:
    """The bridge's own tools and notes folders; nothing more than the bridge already has."""
    if cfg.get("live_voice") is not True:
        return None
    try:
        ledger = puffs_live.ledger(cfg, log)
    except puffs_live.LiveError as e:         # the bridge still starts, without live voice
        log(f"live voice: off. {e}")
        return None

    def make(on_text, on_state, voice, about):
        key = puffs_live.key()
        if not key:
            raise puffs_live.LiveError("There's no live voice key on the Mac yet.")
        on = puffs_live_memory.About(cfg, about, brain, cameras, watcher)
        if getattr(tools, "past", None):
            tools.past.fetch()            # once a day; the call never waits for it
        if tools:
            tools.incognito = False       # the keychain never starts a call in Silent; the last ask may have been
        def tell(card=None, draft=None, text=None, **more):
            if more.get("draw"):          # the call waits for the picture (s: the session made just below)
                s.hold(puffs_live.DRAW_HOLD_S)
            if draft:
                return on_state("looking", draft=device_text(draft))
            if text:                      # a list for their screen (show_text)
                return on_state("looking", text=device_text(text))
            if card:                      # device_text: only letters the keychain can draw
                card = {k: device_text(v) if isinstance(v, str) else v for k, v in card.items()}
                if card.get("place"):
                    return place(card)    # after the words that say it
                more = {"card": card}
            on_state("looking", **more)
        sky = puffs_live_memory.Weather(weather, weather_ask, lambda card: tell(card=card))
        mine = puffs_live_memory.CallTools(tools, on, cfg, tell, finder=link.finder,
                                           switch=getattr(brain, "switch", None)) if tools else None
        ahead = puffs_ahead.Ahead(key, ledger, getattr(tools, "places", None), log=log) if mine and \
            cfg.get("voice_personal") is True and cfg.get("voice_private") is True and cfg.get("voice_brain") != "claude" else None
        lookup = puffs_live.lookup_for(cfg, key, sky.facts, mine, **({"ahead": ahead} if ahead else {}))
        s = puffs_live.DirectSession(key, ledger, sky.lookup(lookup), on_text, on_state, voice=puffs_live.voice(voice), log=log)
        place = puffs_ahead.AfterWords(s, lambda c: on_state("looking", card=c), lambda t: on_state("looking", draft=t),
                                       answer=lambda: getattr(ahead, "answer", ""))
        if ahead:                        # a hang-up, or the keychain carrying the call on by itself, drops it
            ahead.alive = lambda: not (s.ending or s.carried or s.done.is_set())
            ahead.note = s.stats["lookups"].append
            if getattr(tools, "past", None):
                ahead.past = tools.past.get
                ahead.ready = getattr(tools, "ready", None)
        s.earlier, s.about, s.on = puffs_live_memory.before(brain, cfg), on.text, on
        if mine and on.cameras is not None:
            s.unasked = mine.note_unasked
        s.house = puffs_household.for_call(cfg)

        def over_drawing(moving, name):
            s.about = puffs_live_memory.about_drawing(moving, name)
            if mine:
                mine.drawing, s.drawing_asked = True, mine.asked
        s.over_drawing = over_drawing
        return s

    def after(s):
        if s.ws:                          # the final seconds and cost; carried on by the keychain: till it ends
            s.done.wait(puffs_live.MAX_SECONDS + 60 if s.carried else 20)
        on = getattr(s, "on", None)
        try:
            if on is not None and on.keep_unnoted(s.said):
                log("live voice: kept what was said about the camera video")
            line = on.tell_line() if on is not None else None
            if line:
                log(line)
            if getattr(s, "drawing_asked", None):
                log(puffs_live_memory.drawing_line(s.drawing_asked))
        except Exception as e:            # noqa: BLE001 - the rest of the call is kept either way
            log(f"live voice: the camera note wasn't kept ({type(e).__name__})")
        try:
            puffs_live_memory.keep(brain, s.said, log_exchange, getattr(s, "said_at", None))
        except Exception as e:            # noqa: BLE001 - the numbers are kept either way
            log(f"live voice: the talk wasn't kept ({type(e).__name__})")
        try:
            n = s.numbers()
            if on is not None and on.eid and getattr(on, "outcome", None):
                n["tell_puffs"] = on.outcome   # kept after the call / noted in the call / a question / no words
            puffs_live_memory.record(n)
        except OSError as e:
            log(f"live voice: the call wasn't logged ({type(e).__name__})")
    log(f"live voice: on, about ${ledger.spent():.2f} of ${ledger.monthly_usd:.2f} used this month")
    if tools and cfg.get("voice_personal") is True and cfg.get("voice_private") is True:
        tools.past = puffs_notice.Past(log=log, ahead=getattr(tools, "_days_ahead", None))
        if cfg.get("voice_brain") != "claude":   # the place for after a last or first day, before anyone asks
            tools.ready = puffs_ahead.Ready(puffs_live.key, ledger, lambda: getattr(tools, "places", None), log=log)
            tools.past.then = tools.ready.consider
        tools.past.fetch()

        def half_hourly():
            while True:
                time.sleep(1800)
                tools.past.again()
        threading.Thread(target=half_hourly, daemon=True, name="calendar-watch").start()
    link = Link(make, log, after)
    if tools is not None:
        link.drew = lambda subject, animated, late: puffs_live_memory.note_drawn(tools, subject, animated, late)
    if tools:   # silent checks of the lookup step, asked for from this Mac only (puffs_selftest.py)
        import puffs_selftest
        link.selftest = lambda cases, times: puffs_selftest.run(cfg, tools, ledger, cases, times,
                                                                busy=lambda: link.now is not None)
        import puffs_selftest_dictation
        link.dictation = lambda cases, eagerness: puffs_selftest_dictation.run(ledger, cases, eagerness,
                                                                              busy=lambda: link.now is not None)
    tried: set[str] = set()

    def hello(pick: str) -> bytes:
        """The voice you tapped, then the others while you listen: making one takes 8 to 11 s, and the owner had
        tapped on before the first was ready (21 Dec). Each is tried once, then kept (puffs_live.hello)."""
        pcm = puffs_live.hello(pick, ledger, log=log)   # (one that fails starts no more)
        tried.add(pick)
        rest = [v for v in puffs_live.VOICES if v not in tried]
        tried.update(rest)

        def others():
            for v in rest:
                try:
                    puffs_live.hello(v, ledger, log=log)
                except (puffs_live.LiveError, OSError) as e:
                    log(f"live voice: no hello from {v} yet ({e if isinstance(e, puffs_live.LiveError) else type(e).__name__})")
        if rest:
            threading.Thread(target=others, daemon=True, name="hellos").start()
        return pcm
    link.hello = hello

    making: set[str] = set()

    def again(pick: str, skip: set[int], text_only: bool = False) -> bytes:
        """A say-again line for the keychain: its words, a newline, then its sound (16 kHz PCM; none when text_only).
        None made yet for this voice: b"", and they're made in the background (once per run of the bridge)."""
        if puffs_live.answered_meanwhile(link.now):
            log("live voice: a say-again line kept back: they were heard, and Puffs was answering")
            return AGAIN_BLANK
        got = puffs_live.again_pick(pick, skip)
        if len(puffs_live.again_lines(pick)) < puffs_live.AGAIN_N and pick in puffs_live.VOICES and pick not in making:
            making.add(pick)
            threading.Thread(target=lambda: _again_make(pick), daemon=True, name="again").start()
        if not got:
            return b""
        i, words, pcm = got
        return f"{i} {words}\n".encode() + (b"" if text_only else pcm)

    def _again_make(pick: str) -> None:
        try:
            puffs_live.again_make(pick, ledger, log=log)
        except (puffs_live.LiveError, OSError) as e:
            log(f"live voice: no say-again lines for {pick} ({e if isinstance(e, puffs_live.LiveError) else type(e).__name__})")
    link.again = again

    def kit(have: str = "") -> tuple[int, bytes]:
        """For calls while the Mac is off: the key and the call's settings, for the keychain to keep (21 Dec:
        the Mac's own key, copied; it never leaves home). 410 when there's no key: the keychain forgets its
        copy. 204 when the keychain's copy, named by its version, is current. Never in a log."""
        key = puffs_live.key()
        if not key:
            return 410, b"{}"
        session = puffs_live.solo_session(puffs_live.voice())
        place = puffs_forecast.location()     # home, two decimals: Puffs fetches the forecast itself (22 Dec)
        v = hashlib.sha256(json.dumps([key, session, place], sort_keys=True).encode()).hexdigest()[:16]
        if have == v:
            return 204, b""
        return 200, json.dumps({"v": v, "key": key, "session": session, "place": place, "most_seconds": puffs_live.MAX_SECONDS}).encode()
    link.kit = kit
    if getattr(tools, "ready", None):
        link.place = tools.ready.handover

    video = cfg.get("voice_personal") is True and cfg.get("voice_cameras") is True
    link.can = {"video": video and cameras is not None, "alerts": video and cfg.get("voice_private") is True and watcher is not None}
    return link
