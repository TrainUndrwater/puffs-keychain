"""Silent dictation checks, run inside the bridge
A real live voice session with Puffs' own settings is fed made-up speech from files
(made with `say -o`, never played aloud); its sound out is thrown away. It times, from the first byte of the ask:
each event kind's first arrival, your words' first and last pieces, and Puffs' first words. No words are kept or
logged, only times and counts. Same caps as puffs_selftest: $0.50 a run and a day, never while a call is on."""
from __future__ import annotations

import time
import wave
from pathlib import Path

import puffs_live
import puffs_selftest as st

AUDIO = Path("~/Documents/Puffs/App/selftest-audio").expanduser()
CASE_USD = (puffs_live.START_SECONDS + 25) * puffs_live.USD_PER_SECOND   # the most one case can cost
# id: what is fed. "open": the ask once the line is up. "backlog": the same ask, as if 3.5 s of it had been said
# while connecting (the device replays it at real time, so OpenAI gets it the same: the lag is the user's).
# "over": an ask while Puffs is still talking. "after_draw": an ask right after a drawing was started. "pause": an ask
# with a one-second pause inside it (does the turn end at the pause?).
CASES = ("open", "backlog", "over", "after_draw", "pause", "lead0", "lead300", "lead700", "late1000")
# 2.6 s said while connecting, 1 word in its row. The keychain replays what was said while
# connecting at real time from the moment the line is up, its pauses over 200 ms cut, so OpenAI's first audio is
# speech with no silence before it. "leadN": the greeting after N ms of silence from the moment the line is up;
# "late1000": the same 1 s after (the line settled). Counts the words written down against GREET_WORDS.
LEAD_MS = {"lead0": 0, "lead300": 300, "lead700": 700, "late1000": 1000}
GREET_WORDS = 9   # greet.wav: made with say -o, never played aloud (see GREET)
GREET = "Hey Puffs, good morning, how are you doing today?"
# The events the keychain sends GPT-Live, proved on the real service (the first drawing note used an event
# GPT-Live doesn't have and only errored quietly). Same text as firmware draw_logic.c / live_logic.h (a host test
# holds them equal). Words here are Puffs' own replies to made-up speech, so they're returned to judge the wording.
NOTE_LANDED = ("The drawing (a red fox) is finished and showing in Messages now. If they ask, it's done; don't call draw "
               "again for it.")
NOTE_FAILED = ("The drawing (a red fox) could not be made; nothing more is being tried. If they ask, say so; they can ask "
               "again.")
REPEAT_ASK = ("Immediately say one short, warm sentence, in your own words and different from any earlier time, asking "
              "them to say that again: their words just now did not come through to you. Don't guess what they said, "
              "don't use tools, and once they answer, carry on normally without apologising again.")
EVENT_CASES = ("note_landed", "note_failed", "repeat")
# An instructions append alone brought no words (0 errors, nothing said in 10 s); commentary is GPT-Live's
# speakable context ("may paraphrase the text")
REPEAT_HOW = "instructions"   # worded "Immediately say", as the docs' disclosure example (decision.create: an error)
REPEAT_SAY = ("Their words just now didn't come through to you. Ask them warmly, in one short sentence of your own, to "
              "say it again. Don't guess what they said.")


def _pcm(name: str) -> bytes:
    with wave.open(str(AUDIO / f"{name}.wav")) as w:
        if w.getframerate() != puffs_live.RATE or w.getnchannels() != 1 or w.getsampwidth() != 2:
            raise ValueError(f"{name}.wav: not 16 kHz mono 16-bit")
        return w.readframes(w.getnframes())


class _Timed(puffs_live.LiveSession):
    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.t0 = None             # the ask's first byte (monotonic)
        self.first: dict[str, float] = {}
        self.you_first = self.you_last = self.puffs_first = self.audio_first = None
        self.you_pieces = 0

    def mark(self):
        self.t0 = time.monotonic()
        self.first.clear()
        self.you_first = self.you_last = self.puffs_first = self.audio_first = None
        self.you_pieces = 0

    def _event(self, ev: dict) -> bool:
        if self.t0 is not None:
            ms = round((time.monotonic() - self.t0) * 1000)
            k = puffs_live.slug(ev.get("type")) or "none"
            self.first.setdefault(k, ms)
            if k == "session.input_transcript.delta":
                self.you_pieces += 1
                self.you_first = ms if self.you_first is None else self.you_first
                self.you_last = ms
            elif k == "session.output_transcript.delta" and self.puffs_first is None:
                self.puffs_first = ms
            elif k == "session.output_audio.delta" and self.audio_first is None:
                self.audio_first = ms
        return super()._event(ev)


def _feed(s, pcm: bytes, tick: float = 0.02):
    n = int(puffs_live.RATE * tick) * 2
    for i in range(0, len(pcm), n):
        s.hear(pcm[i:i + n])
        time.sleep(tick)


def _quiet(s, seconds: float, until=lambda: False, tick: float = 0.02):
    end = time.monotonic() + seconds
    while time.monotonic() < end and not s.done.is_set() and not until():
        s.hear(bytes(int(puffs_live.RATE * tick) * 2))
        time.sleep(tick)


def one(key: str, ledger, case: str, eagerness: str, make=None) -> dict:
    make = make or (lambda: _Timed(key, ledger, lambda talk: ("", 0.0), lambda pcm: None))
    s = make()
    s.eagerness = eagerness
    s.start()
    t = time.monotonic()
    while not s.started and not s.done.is_set() and time.monotonic() - t < 15:
        time.sleep(0.05)
    up_ms = round((time.monotonic() - t) * 1000)
    ask = _pcm({"over": "stop", "after_draw": "after", "pause": "pause"}.get(case, "greet" if case in LEAD_MS else "ask"))
    if case in LEAD_MS and LEAD_MS[case]:
        _quiet(s, LEAD_MS[case] / 1000)
    if case == "over":                        # a long answer, then the ask while it's being said
        _feed(s, _pcm("story"))
        _quiet(s, 12, until=lambda: s.audio_first is not None or bool(s.said and s.said[-1][0] == "puffs"))
        _quiet(s, 1.5)
    if case == "after_draw":                  # as the draw tool's reply tells it, then its answer to that
        s._send({"type": "session.instructions.append", "event_id": "st_draw", "delegation_id": None,
                 "content": "A drawing of a red fox has just been started for them; it takes about a minute."})
        _quiet(s, 3)
    s.mark()
    _feed(s, ask)
    spoke_ms = round(len(ask) / 2 / puffs_live.RATE * 1000)
    _quiet(s, 10, until=lambda: s.puffs_first is not None and time.monotonic() - s.t0 > spoke_ms / 1000 + 2)
    s.stop()
    s.done.wait(16)
    lag = 3500 if case == "backlog" else 0    # what the user waits extra: 3.5 s said while connecting
    r = {"case": case, "eagerness": eagerness, "up_ms": up_ms, "speech_ms": spoke_ms,
         "you_first_ms": s.you_first, "you_last_ms": s.you_last, "you_pieces": s.you_pieces,
         "puffs_first_ms": s.puffs_first, "audio_first_ms": s.audio_first,
         "user_waits_ms": None if s.puffs_first is None else s.puffs_first - spoke_ms + lag,
         "events": dict(sorted(s.first.items(), key=lambda kv: kv[1])),
         "no_transcript": s.you_first is None, "usd": round(s.billed * puffs_live.USD_PER_SECOND, 4)}
    if case in LEAD_MS:   # a count only: the words are made-up speech, never kept
        r["lead_ms"] = LEAD_MS[case]
        r["you_words"] = sum(len(t.split()) for who, t in s.said if who == "you")
        r["spoken_words"] = GREET_WORDS
    return r


def _puffs_after(s, n: int) -> str:
    with s.lock:
        return " ".join(w for who, w in s.said[n:] if who == "puffs").strip()


def _reply_to(s, pcm: bytes, wait: float = 12) -> str:
    """Feed the speech, then quiet until Puffs has answered and stopped for 1.5 s; its words."""
    n = len(s.said)
    _feed(s, pcm)
    t = time.monotonic()
    last = [None]

    def done():
        w = _puffs_after(s, n)
        if w != last[0]:
            last[0], done.at = w, time.monotonic()
        return bool(w) and time.monotonic() - done.at > 1.5
    done.at = t
    _quiet(s, wait, until=done)
    return _puffs_after(s, n)


def events(key: str, ledger, case: str, eagerness: str, make=None) -> dict:
    make = make or (lambda: _Timed(key, ledger, lambda talk: ("", 0.0), lambda pcm: None))
    s = make()
    s.eagerness = eagerness
    s.start()
    t = time.monotonic()
    while not s.started and not s.done.is_set() and time.monotonic() - t < 15:
        time.sleep(0.05)
    s.mark()
    r = {"case": case}
    if case in ("note_landed", "note_failed"):
        s._send({"type": "session.thinking.append", "event_id": "st_note", "delegation_id": None,
                 "content": NOTE_LANDED if case == "note_landed" else NOTE_FAILED})
        _quiet(s, 2)
        r["spoke_unasked"] = bool(_puffs_after(s, 0))      # a thinking note should bring no words by itself
        r["reply"] = _reply_to(s, _pcm("finish"))[:300]
    else:
        r["first"] = _reply_to(s, _pcm("hello"))[:300]   # (nothing to look up: the voice answers by itself)
        n = len(s.said)
        if REPEAT_HOW == "instructions":
            s._send({"type": "session.instructions.append", "event_id": "st_repeat", "delegation_id": None, "content": REPEAT_ASK})
        elif REPEAT_HOW == "decision":   # the instruction, then ask the live model to take its turn now
            s._send({"type": "session.instructions.append", "event_id": "st_repeat", "delegation_id": None, "content": REPEAT_ASK})
            s._send({"type": "decision.create", "event_id": "st_repeat_go"})
        else:   # the speakable route (the voice hello's fallback): GPT says it in its own words
            s._send({"type": "session.commentary.append", "event_id": "st_repeat", "delegation_id": None,
                     "content": REPEAT_SAY})
        t1 = time.monotonic()
        _quiet(s, 10, until=lambda: bool(_puffs_after(s, n)))
        r["asked_ms"] = round((time.monotonic() - t1) * 1000) if _puffs_after(s, n) else None
        _quiet(s, 3)
        r["asked"] = _puffs_after(s, n)[:300]
        r["after"] = _reply_to(s, _pcm("cats"))[:300]   # the next turn: no apology again
    s.stop()
    s.done.wait(16)
    r["errors"] = s.kinds.get("error", 0)
    r["usd"] = round(s.billed * puffs_live.USD_PER_SECOND, 4)
    return r


def run(ledger, cases: list[str], eagerness: str = "low", busy=lambda: False, key=None, day_file: Path = st.DAY_FILE,
        make=None) -> dict:
    key = key if key is not None else puffs_live.key()
    out = {"results": [], "usd": 0.0, "stopped": ""}
    if not key:
        out["stopped"] = "no live voice key on the Mac"
        return out
    if eagerness not in ("low", "medium", "high"):
        out["stopped"] = "eagerness: low, medium or high"
        return out
    for c in [c for c in cases if c in CASES + EVENT_CASES] or list(CASES):
        if busy():
            out["stopped"] = "a call started"
            break
        if out["usd"] + CASE_USD > st.RUN_USD or st._spent_today(day_file) + CASE_USD > st.DAY_USD:
            out["stopped"] = "the test budget for today is used up"
            break
        if ledger.monthly_usd > 0 and ledger.spent() + CASE_USD > ledger.monthly_usd:
            out["stopped"] = "the month's live voice limit is nearly used"
            break
        before = ledger.spent()
        try:
            r = (events if c in EVENT_CASES else one)(key, ledger, c, eagerness, make)
        except Exception as e:   # noqa: BLE001 - one failed case is a result
            r = {"case": c, "eagerness": eagerness, "failed": type(e).__name__, "usd": 0.0}
        usd = max(r.get("usd", 0.0), ledger.spent() - before)    # the session spends into the ledger itself
        if not st._add_today(usd, day_file):
            out["stopped"] = "the day's spend couldn't be kept"
            out["results"].append(r)
            break
        out["usd"] = round(out["usd"] + usd, 4)
        out["results"].append(r)
    return out
