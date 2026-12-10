#!/usr/bin/env python3
"""Puffs on-device tests: a regression suite (one test per piece of feedback)
and a chaos soak (random, seeded, replayable), run on the real keychain.

    python3 tests/device/run_tests.py regression [-k name]
    python3 tests/device/run_tests.py chaos --minutes 60 [--seed 7]
    python3 tests/device/run_tests.py chaos --replay results/chaos-7.jsonl

Needs: the keychain on Wi-Fi with a test-hooks build, and the test bridge on
this Mac (companion/puffs_bridge.py --test --port 8790). Nothing is played
aloud: questions are synthesised to files and fed in place of the mics.
Results go to tests/device/results/ (git-ignored)."""
from __future__ import annotations

import argparse
import json
import random
import re
import socket
import sys
import time
import traceback
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from puffs_device import Device, noise, silence, speech  # noqa: E402

RESULTS = Path(__file__).with_name("results")
FOLLOWUP_S = 4.5

# made-up questions (nothing personal)
SHORT = ["What time is it", "Tell me a fun fact", "How far away is the moon",
         "What color is the sky", "Say something nice"]
LONG = ("Okay so I was thinking about the garden this weekend | and I want to plant some tomatoes "
        "and maybe a few peppers | what do you think would grow best in a small sunny corner")
FOLLOW = "Hmm let me think | yes I would like to hear more about the blue boxes | and the red kites too"


class Fail(AssertionError):
    pass


def check(cond, msg):
    if not cond:
        raise Fail(msg)


def mac_ip() -> str:
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))
        return s.getsockname()[0]
    finally:
        s.close()


def words(t: str) -> list[str]:
    return re.findall(r"[a-z]+", t.lower())


def overlap(said: str, heard: str) -> float:
    a, b = words(said.replace("|", " ")), set(words(heard))
    return sum(w in b for w in a) / max(1, len(a))


# ---------------------------------------------------------------- helpers
class Kit:
    def __init__(self, d: Device, log):
        self.d, self.log = d, log

    def st(self):
        return self.d.state()

    def home(self):
        """Back to a quiet home screen between tests."""
        d = self.d
        d.cmd("audio stop")
        st = d.state()
        if st["talk"] != "idle" or st["chat_open"] or st["panel_open"]:
            d.cmd("swipe up")
            time.sleep(1.2)
        d.cmd("show home")
        st = d.wait(lambda s: s["talk"] == "idle" and not s["arc"], 25)
        check(st is not None, "didn't settle back to idle on home")
        time.sleep(0.8)

    def ask_boot(self, text: str | None, lead: float = 0.4, timeout: float = 40) -> dict:
        """BOOT press, then the question as audio; waits for the answer to finish."""
        d = self.d
        d.cmd("boot")
        st = d.wait(lambda s: s["talk"] == "asking", 3)
        check(st is not None, "BOOT press didn't start listening")
        if text:
            time.sleep(lead)
            d.audio(speech(text))
        return d.wait(lambda s: s["talk"] == "idle", timeout)

    def chimes(self):
        return self.d.state()["chimes"]

    def last_heard(self, since: float):
        h = [x for x in self.d.heard() if x["t"] >= since]
        return h[-1]["text"] if h else None

    def rows(self, kind=None):
        r = self.d.state()["rows"]
        return [x for x in r if not kind or x["kind"] == kind]


TESTS = []


def test(fn):
    TESTS.append(fn)
    return fn


# ---------------------------------------------------------------- regression
@test
def boot_ask_answers_in_chat(k: Kit):
    """BOOT press, a short question: the chat opens with your words and the reply."""
    k.d.mock("echo")
    t0 = time.time()
    c0 = k.chimes()
    st = k.ask_boot("What color is the sky")
    check(st, "the ask never finished")
    heard = k.last_heard(t0)
    check(heard and overlap("what color is the sky", heard) >= 0.6, f"transcript off: {heard!r}")
    st = k.d.wait(lambda s: any("Test reply" in r["text"] for r in s["rows"] if r["kind"] == "pal"), 8)
    check(st, "the reply bubble never showed")
    check(st["chat_open"], "the chat isn't open after the answer")
    check(not st["pal_dots"] and not st["you_dots"], "typing dots left behind")
    c1 = st["chimes"]
    check(c1["start"] - c0["start"] == 1, f"start chimes {c1['start'] - c0['start']} (want 1)")
    check(c1["end"] - c0["end"] >= 1, "no end chime after listening")


@test
def followup_long_reply_is_kept_whole(k: Kit):
    """A follow-up with pauses mid-sentence: recorded to the end, shown as a blue bubble."""
    k.d.mock("echo")
    st = k.ask_boot("Tell me a fun fact")
    check(st, "first ask never finished")
    # the follow-up window opens ~1.4 s after the answer; start talking 1.5 s into it
    pcm = speech(FOLLOW)   # made before the window opens
    t0 = time.time()
    st = k.d.wait(lambda s: s["chat_listening"] or s["followup"], 6, every=0.1)
    check(st, "no follow-up window after the answer")
    time.sleep(1.5)
    k.d.audio(pcm)
    st = k.d.wait(lambda s: s["talk"] in ("asking", "waiting"), 6)
    check(st, "the follow-up never started recording")
    st = k.d.wait(lambda s: s["talk"] == "idle", 45)
    check(st, "the follow-up never finished")
    heard = k.last_heard(t0)
    check(heard, "the follow-up was never sent to the Mac")
    check(overlap(FOLLOW, heard) >= 0.7, f"follow-up cut short: heard {heard!r}")
    check("kites" in heard.lower(), f"lost the end of the follow-up: {heard!r}")
    you = [r for r in st["rows"] if r["kind"] == "you"]
    check(you and "kite" in you[-1]["text"].lower(), f"blue bubble doesn't have the follow-up: {you[-1:]}")


@test
def followup_late_start(k: Kit):
    """Starting to talk near the end of the 4.5 s window still counts."""
    k.d.mock("echo")
    check(k.ask_boot("Say something nice"), "first ask never finished")
    pcm = speech("And one more thing about the weather")
    t0 = time.time()
    st = k.d.wait(lambda s: s["chat_listening"] or s["followup"], 6, every=0.1)
    check(st, "no follow-up window")
    time.sleep(3.4)
    k.d.audio(pcm)
    st = k.d.wait(lambda s: s["talk"] == "idle" and k.last_heard(t0), 30, every=0.5)
    heard = k.last_heard(t0)
    check(heard and overlap("and one more thing about the weather", heard) >= 0.6, f"late follow-up lost: {heard!r}")


@test
def followup_window_closes_on_time(k: Kit):
    """Nobody answers: the arc goes within the window (+ slack), quietly."""
    k.d.mock("echo")
    check(k.ask_boot("What time is it"), "ask never finished")
    st = k.d.wait(lambda s: s["arc"], 6)
    check(st, "no listening arc for the follow-up")
    t0 = time.time()
    st = k.d.wait(lambda s: not s["arc"], FOLLOWUP_S + 3)
    check(st, f"arc still up {time.time() - t0:.1f} s into a {FOLLOWUP_S} s window")


@test
def followup_after_long_speech_closes(k: Kit):
    """After a long question of yours the window still closes on time (arc stayed 18 s, 10 Dec)."""
    k.d.mock("echo")
    check(k.ask_boot(LONG, timeout=50), "long ask never finished")
    st = k.d.wait(lambda s: s["arc"], 6)
    check(st, "no follow-up arc")
    t0 = time.time()
    st = k.d.wait(lambda s: not s["arc"], FOLLOWUP_S + 3.5)
    check(st, f"arc stuck after a long question ({time.time() - t0:.1f} s)")


@test
def swipe_away_stops_mic_and_arc(k: Kit):
    """Swiping the chat away while it listens: arc and mic off at once."""
    k.d.mock("echo")
    check(k.ask_boot("Tell me a fun fact"), "ask never finished")
    st = k.d.wait(lambda s: s["arc"], 6)
    check(st, "no follow-up arc")
    c0 = st["chimes"]
    k.d.cmd("swipe up")
    t0 = time.time()
    st = k.d.wait(lambda s: not s["arc"] and not s["chat_open"], 2.0, every=0.1)
    check(st, "arc or chat still up 2 s after the swipe")
    check(time.time() - t0 < 1.2, f"arc took {time.time() - t0:.1f} s to go")
    time.sleep(1.0)
    st = k.st()
    check(st["talk"] == "idle" and not st["arc"], "listening came back after the swipe")
    check(st["chimes"]["end"] - c0["end"] == 1, "no single end chime for the swipe")


@test
def swipe_away_while_waiting_stays_closed(k: Kit):
    """Swiped away while it thinks: the late answer doesn't pop the chat back."""
    k.d.mock("echo", slow=4)
    k.d.cmd("boot")
    check(k.d.wait(lambda s: s["talk"] == "asking", 3), "didn't listen")
    time.sleep(0.3)
    k.d.audio(speech("What color is the sky"))
    st = k.d.wait(lambda s: s["talk"] == "waiting", 15)
    check(st, "never sent")
    if not st["chat_open"]:
        k.d.wait(lambda s: s["chat_open"], 5)
    k.d.cmd("swipe up")
    time.sleep(1.0)
    check(not k.st()["chat_open"], "chat didn't close")
    end = time.time() + 12
    while time.time() < end:
        st = k.st()
        check(not st["chat_open"], "the chat came back by itself")
        time.sleep(0.4)
    k.d.mock("echo")


@test
def swipe_away_while_listening_in_chat_cancels(k: Kit):
    """A BOOT ask from inside the chat, then swipe it away before talking: mic and arc off, nothing sent."""
    k.d.mock("echo")
    k.d.cmd("swipe down")
    check(k.d.wait(lambda s: s["chat_open"], 3), "chat didn't open")
    time.sleep(0.8)
    t0 = time.time()
    k.d.cmd("boot")
    check(k.d.wait(lambda s: s["talk"] == "asking", 3), "didn't listen")
    time.sleep(0.8)
    k.d.cmd("swipe up")
    st = k.d.wait(lambda s: not s["arc"] and s["talk"] != "asking", 1.5, every=0.1)
    check(st, "still listening 1.5 s after swiping the chat away")
    time.sleep(1.0)
    check(k.last_heard(t0) is None, "something was sent")


@test
def swipe_up_on_idle_home_is_silent(k: Kit):
    """Swipe up on home with nothing going on: no chime."""
    c0 = k.chimes()
    k.d.cmd("swipe up")
    time.sleep(1.5)
    c1 = k.chimes()
    check(c1["end"] == c0["end"] and c1["start"] == c0["start"], f"chime played: {c0} -> {c1}")


@test
def swipe_up_cancels_listening(k: Kit):
    """BOOT, then swipe up before speaking: cancelled, falling chime, nothing sent."""
    k.d.mock("echo")
    t0 = time.time()
    k.d.cmd("boot")
    st = k.d.wait(lambda s: s["talk"] == "asking", 3)
    check(st, "didn't listen")
    c0 = st["chimes"]
    time.sleep(0.6)
    k.d.cmd("swipe up")
    st = k.d.wait(lambda s: s["talk"] == "idle" and not s["arc"], 3)
    check(st, "still listening after swipe up")
    time.sleep(1.0)
    st = k.st()
    check(st["chimes"]["end"] - c0["end"] == 1, "no falling chime after cancelling")
    check(k.last_heard(t0) is None, "something was sent to the Mac")
    check(not st["you_dots"], "blue dots left behind")


@test
def swipe_down_opens_chat_without_listening(k: Kit):
    """Swiping down shows the history only: no mic, arc or chime; it stays."""
    c0 = k.chimes()
    k.d.cmd("swipe down")
    st = k.d.wait(lambda s: s["chat_open"], 3)
    check(st, "swipe down didn't open the chat")
    time.sleep(5)
    st = k.st()
    check(st["chat_open"], "the chat closed by itself")
    check(not st["arc"] and st["talk"] == "idle", "it started listening")
    check(st["chimes"]["start"] == c0["start"], "a start chime played")


@test
def boot_with_no_speech_cancels_quietly(k: Kit):
    """BOOT and say nothing: stops by the 15 s limit, falling chime only, no error, no bubbles."""
    k.d.mock("echo")
    t0 = time.time()
    c0 = k.chimes()
    k.d.cmd("boot")
    check(k.d.wait(lambda s: s["talk"] == "asking", 3), "didn't listen")
    st = k.d.wait(lambda s: s["talk"] == "idle", 20)
    check(st, "still listening after 20 s")
    check(time.time() - t0 < 17.5, f"took {time.time() - t0:.1f} s to give up (limit 15 s)")
    check(st["chimes"]["error"] == c0["error"], "an error cue for silence")
    check(not st["you_dots"] and not st["pal_dots"], "dots left behind")
    check(k.last_heard(t0) is None, "silence was sent to the Mac")


@test
def empty_wake_cancels_silently(k: Kit):
    """A wake word with nothing after it: cancelled quietly within ~5 s."""
    k.d.mock("echo")
    t0 = time.time()
    c0 = k.chimes()
    k.d.cmd("wake")
    st = k.d.wait(lambda s: s["talk"] == "asking", 3)
    check(st, "the wake word didn't start listening")
    st = k.d.wait(lambda s: s["talk"] == "idle", 10)
    check(st, "wake listening never ended")
    check(st["chimes"]["error"] == c0["error"], "error cue for an empty wake")
    check(k.last_heard(t0) is None, "an empty wake was sent")


@test
def mac_unreachable_shows_error_line(k: Kit):
    """The Mac goes away mid-ask: a grey line saying so, the error cue, no stuck dots."""
    k.d.mock("drop")
    c0 = k.chimes()
    st = k.ask_boot("What color is the sky", timeout=40)
    k.d.mock("echo")
    check(st, "never finished after the Mac dropped")
    st = k.d.wait(lambda s: not s["pal_dots"], 25)
    check(st, "typing dots stuck after a failure")
    texts = " ".join(r["text"] for r in st["rows"])
    check("Try again" in texts, f"no error line: {texts[-160:]!r}")
    check(st["chimes"]["error"] - c0["error"] == 1, "no error cue")
    check(not st["you_dots"], "blue dots left behind")


@test
def slow_mac_times_out(k: Kit):
    """The Mac goes quiet: an error line after the 40 s backstop, never stuck dots."""
    k.d.mock("echo", slow=50)
    t0 = time.time()
    st = k.ask_boot("Tell me a fun fact", timeout=65)
    k.d.mock("echo")
    check(st, "never gave up on a slow Mac")
    st = k.d.wait(lambda s: not s["pal_dots"], 10)
    check(st, "dots stuck after the timeout")
    texts = " ".join(r["text"] for r in st["rows"])
    check("Try again" in texts, f"no timeout line: {texts[-160:]!r}")
    check(time.time() - t0 < 55, f"took {time.time() - t0:.0f} s")


@test
def list_reply_shows_bullets(k: Kit):
    """A reply listing three things shows bullet lines."""
    k.d.mock("list")
    check(k.ask_boot("What do I need to know"), "ask never finished")
    st = k.d.wait(lambda s: any("•" in r["text"] for r in s["rows"] if r["kind"] == "pal"), 10)
    k.d.mock("echo")
    check(st, "no bullets in the reply bubble")
    pal = [r for r in st["rows"] if r["kind"] == "pal"][-1]["text"]
    check(pal.count("\n•") == 3, f"want 3 bullet lines: {pal!r}")


@test
def filler_is_heard_not_shown(k: Kit):
    """'Looking that up.' is spoken while it waits but isn't in the bubble."""
    k.d.mock("filler")
    check(k.ask_boot("Look something up for me"), "ask never finished")
    time.sleep(2)
    k.d.mock("echo")
    pal = [r for r in k.rows("pal")][-1]["text"]
    check("Looking that up" not in pal, f"filler shown: {pal!r}")
    check("Test reply" in pal, f"answer missing: {pal!r}")


@test
def barge_in_with_boot(k: Kit):
    """BOOT while Puffs talks: it stops, and what you say straight after the press is all kept."""
    k.d.mock("long")
    k.d.cmd("boot")
    check(k.d.wait(lambda s: s["talk"] == "asking", 3), "didn't listen")
    time.sleep(0.3)
    k.d.audio(speech("Tell me a long story"))
    st = k.d.wait(lambda s: s["talk"] == "speaking", 30)
    check(st, "never started speaking")
    time.sleep(1.0)
    k.d.mock("echo")
    cut = "Actually stop | tell me about the red kites"
    pcm = speech(cut)
    t0 = time.time()
    k.d.cmd("boot")
    k.d.audio(pcm)   # talking straight away, before the mic has formally opened
    st = k.d.wait(lambda s: s["talk"] == "asking", 4, every=0.1)
    check(st, "BOOT didn't interrupt the answer")
    check(time.time() - t0 < 2.0, f"listening started {time.time() - t0:.1f} s after the press")
    check(k.d.wait(lambda s: s["talk"] == "idle", 40), "the interrupting ask never finished")
    heard = k.last_heard(t0) or ""
    check("actually" in heard.lower() and "kite" in heard.lower(), f"lost the start of what was said: {heard!r}")


@test
def incognito_is_silent(k: Kit):
    """Incognito: no chimes, nothing spoken (the bridge makes no voice)."""
    k.d.mock("echo")
    k.d.cmd("incognito on")
    try:
        t0 = time.time()
        c0 = k.chimes()
        check(k.ask_boot("What color is the sky"), "ask never finished")
        time.sleep(FOLLOWUP_S + 2)
        c1 = k.chimes()
        check(c1 == {**c1, "start": c0["start"], "end": c0["end"], "error": c0["error"]},
              f"chimes in Incognito: {c0} -> {c1}")
        h = [x for x in k.d.heard() if x["t"] >= t0]
        check(h and h[-1]["silent"], "the bridge wasn't told to stay silent")
    finally:
        k.d.cmd("incognito off")


@test
def volume_has_a_floor(k: Kit):
    """Volume can't go under 10 %."""
    v0 = k.st()["volume"]
    k.d.cmd("volume 0")
    v = k.st()["volume"]
    k.d.cmd(f"volume {v0}")
    check(v >= 10, f"volume went to {v} %")


@test
def chat_history_continues_below(k: Kit):
    """A second ask appends below the first; nothing clears between turns."""
    k.d.mock("echo")
    check(k.ask_boot("What time is it"), "first ask never finished")
    n1 = len(k.rows("you"))
    k.d.cmd("swipe up")
    time.sleep(1.5)
    check(k.ask_boot("Say something nice"), "second ask never finished")
    you = k.rows("you")
    check(len(you) >= min(n1 + 1, 4), f"rows didn't grow: {n1} -> {len(you)}")
    check("nice" in you[-1]["text"].lower(), f"newest bubble isn't the newest ask: {you[-1]}")


# ---------------------------------------------------------------- runner
def run_regression(d: Device, only: str | None, log) -> dict:
    k = Kit(d, log)
    results = {}
    last_up = d.state()["uptime_ms"]
    for fn in TESTS:
        if only and only not in fn.__name__:
            continue
        name = fn.__name__
        t0 = time.time()
        try:
            k.home()
            fn(k)
            results[name] = "pass"
            log(f"PASS {name} ({time.time() - t0:.0f}s)")
        except Fail as e:
            results[name] = f"FAIL: {e}"
            log(f"FAIL {name}: {e}")
            d.screenshot(RESULTS / f"fail-{name}.png")
        except Exception as e:
            results[name] = f"ERROR: {e.__class__.__name__}: {e}"
            log(f"ERROR {name}: {e.__class__.__name__}: {e}\n{traceback.format_exc(limit=3)}")
        try:
            st = d.state()
            rebooted = st["uptime_ms"] < last_up   # the clock went back: it restarted
            last_up = st["uptime_ms"]
            if rebooted:
                log(f"  !! the keychain rebooted during {name} (reset reason {st['reset_reason']})")
                results[name] += " [REBOOT]"
        except Exception:
            pass
    return results


# ---------------------------------------------------------------- chaos
ACTIONS = [
    ("boot", 14), ("ask", 18), ("followup", 8), ("swipe_up", 12), ("swipe_down", 8),
    ("swipe_left", 3), ("swipe_right", 3), ("tap", 6), ("wake", 6), ("wait", 8),
    ("noise", 3), ("long", 3), ("mac_drop", 2), ("mac_slow", 2), ("wifi_drop", 1), ("rapid", 4),
]


def chaos(d: Device, minutes: float, seed: int, log, replay: list | None = None) -> dict:
    rng = random.Random(seed)
    out = RESULTS / f"chaos-{seed}.jsonl"
    f = out.open("w")
    names, weights = zip(*ACTIONS)
    end = time.time() + minutes * 60
    steps, problems = 0, []
    heap0 = None
    boot_uptime = d.state()["uptime_ms"]
    last_uptime = boot_uptime
    dots_since = None
    arc_since = None
    d.mock("echo")
    counts = {"boot_presses": 0, "swipes": 0, "taps": 0, "questions": 0, "wake_words": 0,
              "wifi_drops": 0, "mac_drops": 0, "mac_stalls": 0, "noise_bursts": 0, "reboots": 0}
    heap_first = d.state()["heap"]
    heap_low = dict(heap_first)
    t_start = time.time()
    seen = {}
    i = 0
    while (replay is not None and i < len(replay)) or (replay is None and time.time() < end):
        a = replay[i]["action"] if replay is not None else rng.choices(names, weights)[0]
        arg = replay[i].get("arg") if replay is not None else None
        i += 1
        steps += 1
        if arg is None:
            arg = {"ask": rng.choice(SHORT), "followup": rng.choice([FOLLOW, "Yes please", "No thanks"]),
                   "wait": round(rng.uniform(0.3, 6), 1), "tap": [rng.randint(80, 386), rng.randint(80, 386)],
                   "rapid": rng.randint(3, 8)}.get(a)
        counts["boot_presses"] += a in ("boot", "ask", "mac_drop", "mac_slow")
        counts["questions"] += a in ("ask", "followup", "long", "mac_drop", "mac_slow")
        counts["swipes"] += a.startswith("swipe_") + (arg if a == "rapid" else 0)
        counts["taps"] += a == "tap"
        counts["wake_words"] += a == "wake"
        counts["wifi_drops"] += a == "wifi_drop"
        counts["mac_drops"] += a == "mac_drop"
        counts["mac_stalls"] += a == "mac_slow"
        counts["noise_bursts"] += a == "noise"
        f.write(json.dumps({"step": steps, "t": round(time.time(), 2), "action": a, "arg": arg}) + "\n")
        f.flush()
        try:
            if a == "boot":
                d.cmd("boot")
            elif a == "ask":
                d.cmd("boot")
                time.sleep(0.5)
                d.audio(speech(arg))
            elif a == "followup":
                d.audio(speech(arg))
            elif a == "long":
                d.audio(speech(LONG))
            elif a == "noise":
                d.audio(noise(3, seed=steps))
            elif a.startswith("swipe_"):
                d.cmd("swipe " + a[6:])
            elif a == "tap":
                d.cmd(f"tap {arg[0]} {arg[1]}")
            elif a == "wake":
                d.cmd("wake")
            elif a == "wait":
                time.sleep(arg)
            elif a == "mac_drop":
                d.mock("drop")
                d.cmd("boot")
                time.sleep(0.4)
                d.audio(speech("What color is the sky"))
                time.sleep(8)
                d.mock("echo")
            elif a == "mac_slow":
                d.mock("echo", slow=45)
                d.cmd("boot")
                time.sleep(0.4)
                d.audio(speech("Tell me a fun fact"))
                time.sleep(4)
                d.mock("echo")
            elif a == "wifi_drop":
                d.cmd("wifi_off 6")
                time.sleep(12)
            elif a == "rapid":
                for _ in range(arg):
                    d.cmd(rng.choice(["swipe up", "swipe down"]))
                    time.sleep(0.25)
            time.sleep(0.6)
            st = d.state()
        except Exception as e:
            problems.append({"step": steps, "action": a, "problem": f"no answer from the keychain: {e}"})
            log(f"step {steps} {a}: keychain not answering ({e})")
            arc_since = dots_since = None   # unseen for a while: don't count that time against it
            time.sleep(10)
            continue
        # ---- invariants
        bad = []
        for hk in ("internal_free", "psram_free", "psram_largest"):
            heap_low[hk] = min(heap_low[hk], st["heap"][hk])
        if st["uptime_ms"] < last_uptime:
            counts["reboots"] += 1
            bad.append(f"REBOOTED (reset reason {st['reset_reason']})")
        last_uptime = st["uptime_ms"]
        listening = st["talk"] == "asking" or st["chat_listening"] or st["home_listening"]
        if st["arc"] and not listening:
            bad.append("arc showing while not listening")
        if st["arc"]:
            arc_since = arc_since or time.time()
            if time.time() - arc_since > 25:
                bad.append(f"arc up for {time.time() - arc_since:.0f} s")
        else:
            arc_since = None
        if st["pal_dots"] or st["you_dots"]:
            dots_since = dots_since or time.time()
            if time.time() - dots_since > 25:
                bad.append(f"typing dots for {time.time() - dots_since:.0f} s")
        else:
            dots_since = None
        if a == "swipe_up" and st["chat_open"]:
            time.sleep(0.8)
            if d.state()["chat_open"]:
                bad.append("chat still open after a swipe up")
        if st["heap"]["internal_free"] < 12000:
            bad.append(f"internal RAM low: {st['heap']['internal_free']}")
        low = {k: v for k, v in st.get("stack_free", {}).items() if v < 300}
        if low:
            bad.append(f"stacks nearly full: {low}")
        if steps % 50 == 0:
            h = st["heap"]
            if heap0 is None:
                heap0 = h
            log(f"step {steps}: internal {h['internal_free']} (min {h['internal_min']}), "
                f"PSRAM {h['psram_free']} (largest {h['psram_largest']}), loop max {st['loop_ms_max']} ms")
            if heap0 and h["psram_free"] < heap0["psram_free"] - 300_000:
                bad.append(f"PSRAM falling: {heap0['psram_free']} -> {h['psram_free']}")
        for b in bad:
            problems.append({"step": steps, "action": a, "problem": b})
            kind = b.split(":")[0]
            seen[kind] = seen.get(kind, 0) + 1
            if seen[kind] <= 3:   # the first few of each kind in full, then a count at the end
                log(f"step {steps} after {a}: {b}")
                d.screenshot(RESULTS / f"chaos-{seed}-step{steps}.png")
    f.close()
    return {"seed": seed, "steps": steps, "minutes": round((time.time() - t_start) / 60, 1), "counts": counts,
            "heap_start": heap_first, "heap_lowest": heap_low,
            "battery": "not measured (powered over USB for the logs)",
            "problem_kinds": seen, "problems": problems, "log": str(out)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("what", choices=["regression", "chaos", "both"])
    ap.add_argument("-k", help="only tests whose name has this in it")
    ap.add_argument("--minutes", type=float, default=60)
    ap.add_argument("--seed", type=int, default=None)
    ap.add_argument("--replay", help="a chaos-<seed>.jsonl to play back step by step")
    ap.add_argument("--host", default=None)
    a = ap.parse_args()
    RESULTS.mkdir(exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    logf = (RESULTS / f"run-{stamp}.log").open("w")

    def log(msg):
        line = f"[{time.strftime('%H:%M:%S')}] {msg}"
        print(line, flush=True)
        logf.write(line + "\n")
        logf.flush()

    d = Device(a.host)
    check(d.reachable(), "keychain not reachable (test-hooks build on Wi-Fi?)")
    d.mock("echo", clear=True)
    d.cmd(f"bridge http://{mac_ip()}:8790")
    d.cmd("mics fake")
    log(f"keychain {d.host}, test bridge http://{mac_ip()}:8790")
    summary = {}
    try:
        if a.what in ("regression", "both"):
            r = run_regression(d, a.k, log)
            passed = sum(v == "pass" for v in r.values())
            log(f"regression: {passed}/{len(r)} passed")
            summary["regression"] = r
        if a.what in ("chaos", "both"):
            replay = [json.loads(x) for x in Path(a.replay).read_text().splitlines()] if a.replay else None
            seed = a.seed if a.seed is not None else random.randrange(10**6)
            log(f"chaos: seed {seed}, {a.minutes:.0f} min" + (" (replay)" if replay else ""))
            c = chaos(d, a.minutes, seed, log, replay)
            log(f"chaos: {c['steps']} steps in {c['minutes']} min, {len(c['problems'])} problems; {c['counts']}")
            log(f"heap: internal {c['heap_start']['internal_free']} -> lowest {c['heap_lowest']['internal_free']}, "
                f"PSRAM {c['heap_start']['psram_free']} -> lowest {c['heap_lowest']['psram_free']}")
            summary["chaos"] = c
    finally:
        d.cmd("audio stop")
        d.cmd("mics real")
        d.cmd("bridge default")
        (RESULTS / f"summary-{stamp}.json").write_text(json.dumps(summary, indent=1))
        log(f"summary: {RESULTS / f'summary-{stamp}.json'}")


if __name__ == "__main__":
    main()
