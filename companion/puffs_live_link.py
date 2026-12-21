"""Live voice on the keychain. The sound goes straight between the keychain and OpenAI (WebRTC); the
bridge sets the call up, joins it for lookups and the limit, and tells the keychain how it's going.

  POST /live/call?voice=<name>&about=<alert id>   the keychain's offer (SDP); signed and sealed like every other
  request. about: the camera video or alert they are talking about (Tell Puffs, Reply); may be left out.
The answer stays open for the whole conversation, in frames of [type][length, 3 bytes little-endian][payload]:
  'S' OpenAI's answer (SDP), first     'L' state JSON {"s": "live" | "looking" | "ended", "why": ""}
  ('L' may also carry "added": true, something was saved: the green tick; and "watch": id with "show": its plan,
  a watch to confirm, or "watch": "" once it was answered. "s" is then "looking".)
  'F' a card for Messages, the same JSON as in an ask's 'F' frame: the weather, or what's playing
  'U' words you said                   'W' words Puffs says

A frame comes at least once every BEAT_S. If they stop, the keychain hangs up by itself; if the keychain
closes this request, the Mac ends the call. So neither side can leave a paid call running alone.
Off unless "live_voice": true in config.json. The key stays on this Mac. No sound is
kept. The words go where any ask's words go: the next asks' memory and the day's chat log.
"""
from __future__ import annotations

import json
import queue
import threading

import puffs_live
import puffs_live_memory

BEAT_S = 1
MOST_SDP = 16384


class Link:
    """make_session(on_text, on_state, voice, about) -> a session with start(offer) -> answer, and stop.
    after(session): called once a call is over."""

    def __init__(self, make_session, log=print, after=lambda session: None):
        self.make_session, self.log, self.after = make_session, log, after
        self.hello = lambda voice: b""       # a GPT voice saying hello (Settings)
        self.can = {"video": False, "alerts": False}   # what a call may be about
        self.lock = threading.Lock()
        self.now = None

    def call(self, offer: str, voice: str, send, about: str = "") -> None:
        """Runs one whole conversation; send(kind, payload) -> False once the keychain is gone."""
        out: queue.Queue = queue.Queue()
        session = None
        try:
            session = self.make_session(
                lambda who, words: out.put((b"U" if who == "you" else b"W", words.encode())),
                lambda state, why="", card=None, **more: out.put(
                    (b"F", json.dumps(card, ensure_ascii=False).encode()) if card else
                    (b"L", json.dumps({"s": state, "why": why, **more}).encode())), voice, about)
            with self.lock:                  # one at a time: a new one ends the old one (the keychain restarted)
                old, self.now = self.now, session
            if old:
                old.stop()
            going = send(b"S", session.start(offer).encode())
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
            with self.lock:
                if self.now is session:
                    self.now = None
            if session:
                session.stop()
                threading.Thread(target=self.after, args=(session,), daemon=True).start()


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
        if tools:
            tools.incognito = False       # the keychain never starts a call in Silent; the last ask may have been
        def tell(card=None, **more):
            if card:                      # device_text: only letters the keychain can draw
                more = {"card": {k: device_text(v) if isinstance(v, str) else v for k, v in card.items()}}
            on_state("looking", **more)
        sky = puffs_live_memory.Weather(weather, weather_ask, lambda card: tell(card=card))
        lookup = puffs_live.lookup_for(cfg, key, sky.facts,
                                       puffs_live_memory.CallTools(
                                           tools, on, cfg, tell,
                                           switch=getattr(brain, "switch", None)) if tools else None)
        s = puffs_live.DirectSession(key, ledger, sky.lookup(lookup), on_text, on_state, voice=puffs_live.voice(voice), log=log)
        s.earlier, s.about = puffs_live_memory.before(brain, cfg), on.text
        return s

    def after(s):
        if s.ws:
            s.done.wait(20)               # the final seconds and cost
        try:
            puffs_live_memory.keep(brain, s.said, log_exchange)
        except Exception as e:            # noqa: BLE001 - the numbers are kept either way
            log(f"live voice: the talk wasn't kept ({type(e).__name__})")
        try:
            puffs_live_memory.record(s.numbers())
        except OSError as e:
            log(f"live voice: the call wasn't logged ({type(e).__name__})")
    log(f"live voice: on, about ${ledger.spent():.2f} of ${ledger.monthly_usd:.2f} used this month")
    link = Link(make, log, after)
    tried: set[str] = set()

    def hello(pick: str) -> bytes:
        """The voice you tapped, then the others while you listen: making one takes 8 to 11 s, and the owner had
        tapped on before the first was ready (21 Dec 11:57 AM). Each is tried once, then kept (puffs_live.hello)."""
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
    video = cfg.get("voice_personal") is True and cfg.get("voice_cameras") is True
    link.can = {"video": video and cameras is not None, "alerts": video and cfg.get("voice_private") is True and watcher is not None}
    return link
