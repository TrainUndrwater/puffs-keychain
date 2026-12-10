#!/usr/bin/env python3
"""Stage made-up screens on the keychain and screenshot them for the guide
(docs/guide-images/shots/). Needs a test-hooks build (CONFIG_PUFFS_TEST_HOOKS)
and the test bridge: companion/.venv/bin/python companion/puffs_bridge.py --test --port 8790
Everything shown is invented: canned answers from the test bridge ("guide" mode),
no chat history shown or saved ("history off"), nothing played on the Mac.
Usage: tools/puffs_guide_shots.py [listening chat memory jobs watching]"""
import sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests" / "device"))
from puffs_device import Device, speech, silence   # noqa: E402
from run_tests import mac_ip   # noqa: E402

OUT = ROOT / "docs" / "guide-images" / "shots"
OUT.mkdir(parents=True, exist_ok=True)
want = sys.argv[1:] or ["listening", "chat", "memory", "jobs", "watching"]
d = Device()


def shot(name):
    for _ in range(4):
        p = OUT / f"{name}.png"
        p.unlink(missing_ok=True)
        d.screenshot(p)
        if p.exists() and p.stat().st_size > 2000:
            print(f"saved {p.relative_to(ROOT)}")
            return
        time.sleep(1.5)
    print(f"{name}: no screenshot")


def idle(timeout=40):
    return d.wait(lambda s: s["talk"] == "idle", timeout)


def ask(text, then=3.0):
    """BOOT, the question as audio, wait for the answer to finish."""
    pcm = speech(text)
    d.cmd("boot")
    d.wait(lambda s: s["talk"] == "asking", 3)
    time.sleep(0.4)
    d.audio(pcm)
    idle()
    d.wait(lambda s: not s["arc"] and not s["followup"], 25)   # the follow-up window closed
    time.sleep(then)
    d.cmd("show chatfit")   # the newest exchange low on the screen, earlier ones above
    time.sleep(1.0)


def home():
    d.cmd("audio stop")
    st = d.state()
    if st["talk"] != "idle" or st["chat_open"] or st["panel_open"]:
        d.cmd("swipe up")
        time.sleep(1.5)
    d.cmd("show home")
    d.wait(lambda s: s["talk"] == "idle" and not s["arc"], 25)
    time.sleep(1.5)


print("rebooting the keychain for a clean chat ...")
try:
    d._req("POST", "/api/test", b"reboot", timeout=3)
except Exception:
    pass   # it restarts before it answers
time.sleep(8)
d.wait(lambda s: True, 60)
time.sleep(6)   # Wi-Fi and the pal settle
d.cmd("history off")   # before the chat opens: no saved history shown, nothing saved
d.cmd(f"bridge http://{mac_ip()}:8790")
d.cmd("mics fake")
d.mock("guide")
try:
    if "listening" in want or "chat" in want:
        q = "What's the weather tomorrow?"
        pcm = speech(q)
        d.cmd("boot 7000")   # BOOT held: it listens until it's let go
        d.wait(lambda s: s["talk"] == "asking", 3)
        time.sleep(0.4)
        d.audio(pcm)
        time.sleep(len(pcm) / 32000 * 0.55)   # mid-sentence: the bars up with the voice
        if "listening" in want:
            shot("listening")
        idle()
        time.sleep(3)
    if "chat" in want:
        ask("What should I pack for the trip to the lake?", then=4)
        time.sleep(2)
        shot("chat")
    if "memory" in want:
        ask("Remember that I like oat milk in my coffee.", then=3)
        shot("memory")
    if "jobs" in want or "watching" in want:
        home()
        d.cmd("show watching")   # the list: a card waiting on you, a Mac job working on it
        time.sleep(3)
        if "jobs" in want:
            shot("jobs")
        if "watching" in want:
            d.cmd("tap 200 175")   # the waiting card, with No and Yes
            time.sleep(3)
            shot("watching")
finally:
    try:
        home()
    except Exception:
        pass
    d.cmd("mics real")
    d.cmd("bridge default")
    d.cmd("history on")
    d.mock("echo")
print("done")
