"""11 Dec: a press on the side button to end a Messages conversation played the
falling notes, then a few seconds later the rising ones and it listened again, over and
over. And: after a minute with nothing going on, Messages slides away by itself (silent).

Hands-free listening in Messages counts as "you were talking", so a press sent the
silence; the Mac heard no words, the turn ended, and the chat's follow-up window opened
again with its chime. Modelled here step by step (100 ms ticks), with the firmware's
conditions checked against main.c and nav.c."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = (ROOT / "firmware/main/main.c").read_text()
NAV = (ROOT / "firmware/main/nav.c").read_text()

TICK = 100


class Conversation:
    """main.c's Messages hands-free loop, reduced to what decides whether it listens."""
    def __init__(self, fixed=True):
        self.fixed = fixed
        self.t = 0
        self.talk = "idle"          # idle / asking / waiting
        self.hf_turned = True       # a turn happened since Messages opened
        self.boot_ended = False
        self.hf_after = 0
        self.hf_chimed = False
        self.chimes = []            # (time, "rise" | "fall")
        self.asks = 0
        self.reply_at = None

    def press(self):
        if self.talk == "asking":   # tap_end: hands-free counts as voice heard -> "send now"
            if self.fixed:
                self.boot_ended = True
            self.chimes.append((self.t, "fall"))
            self.talk = "waiting"
            self.reply_at = self.t + 600   # the Mac: "nothing said: no reply"
        elif self.talk == "idle" and self.hf_chimed and self.fixed:
            self.boot_ended = True         # the follow-up mic was open: the press ends it
            self.chimes.append((self.t, "fall"))

    def step(self, voice=False):
        self.t += TICK
        if self.talk == "waiting" and self.t >= self.reply_at:
            self.talk = "idle"
            self.hf_after = self.t + 1200   # let the reply settle first
            self.hf_chimed = False
        ready = self.talk == "idle" and self.hf_turned and not (self.fixed and self.boot_ended)
        if not ready:
            self.hf_chimed = False
            return
        if self.t > self.hf_after and not self.hf_chimed:
            self.hf_chimed = True
            self.chimes.append((self.t, "rise"))
            self.hf_after = self.t + 450
            return
        if self.hf_chimed and self.t > self.hf_after and voice:   # room noise or a word: an ask
            self.talk = "asking"
            self.asks += 1
            self.hf_chimed = False


def niece_sequence(fixed):
    c = Conversation(fixed)
    for _ in range(30):            # the follow-up chime, then she talks (or the room does)
        c.step(voice=True)
    assert c.talk == "asking"
    c.press()                      # she presses the side button to end it
    end = c.t
    for _ in range(100):           # the next 10 s; the room keeps making noise
        c.step(voice=True)
    return c, end


class BootPressEndsIt(unittest.TestCase):
    def test_old_logic_reproduces_the_loop(self):
        c, end = niece_sequence(fixed=False)
        rises = [t for t, k in c.chimes if k == "rise" and t > end]
        self.assertTrue(rises, "the old loop listened again by itself")

    def test_no_relisten_for_10s_after_a_press(self):
        c, end = niece_sequence(fixed=True)
        self.assertIn((end, "fall"), c.chimes)                       # the falling notes, once
        self.assertEqual([k for t, k in c.chimes if t > end], [])    # nothing rises after
        self.assertEqual(c.asks, 1)
        self.assertEqual(c.talk, "idle")

    def test_press_while_the_follow_up_waits_ends_it(self):
        c = Conversation(fixed=True)
        for _ in range(20):
            c.step()                    # the chime played, the mic is open, nobody talks yet
        self.assertTrue(c.hf_chimed)
        c.press()
        n = len(c.chimes)
        for _ in range(100):
            c.step(voice=True)
        self.assertEqual(len(c.chimes), n)
        self.assertEqual(c.asks, 0)

    def test_firmware_matches_the_model(self):
        tap = MAIN[MAIN.index("if (tap_end) {   // second press"):]
        tap = tap[:tap.index("}\n")]
        self.assertIn("s_boot_ended = true;", tap)
        self.assertIn("ready = home_hf || (MILESTONE >= 5 && !s_boot_ended &&", MAIN)
        self.assertIn("if (s_boot_ended) home_conv_until = 0;", MAIN)       # no home follow-up either
        self.assertIn("if (!handsfree) s_boot_ended = false;", MAIN)        # the next press or wake word
        i = MAIN.index("BOOT press while the follow-up listened: conversation ended")
        self.assertIn("(chat_listening_now || (home_listening && now_ms() < home_conv_until))", MAIN[i - 700:i])
        self.assertIn("ev.type == EV_PTT_START && ev.arg == 3", MAIN[i - 700:i])   # BOOT's real event


class IdleClose(unittest.TestCase):
    """nav.c chat_idle_tick, once a frame: closes after 60 s with no touch, listening,
    talking or typing; any of those starts the minute again."""
    LIMIT = 60000

    def simulate(self, events, total_ms=130000):
        touch, closed_at = 0, None
        for t in range(0, total_ms, TICK):
            busy = events.get("busy", lambda t: False)(t)
            if events.get("touch", lambda t: False)(t) or busy:
                touch = t
            if t - touch > self.LIMIT:
                closed_at = t
                break
        return closed_at

    def test_closes_after_a_minute(self):
        self.assertTrue(60000 < self.simulate({}) <= 60200)

    def test_touch_resets(self):
        self.assertTrue(100000 < self.simulate({"touch": lambda t: t == 40000}) <= 100200)

    def test_not_mid_reply_or_listen(self):
        busy = lambda t: 50000 <= t < 90000   # a long reply typing out, then listening
        closed = self.simulate({"busy": busy}, total_ms=200000)
        self.assertGreaterEqual(closed, 90000 + self.LIMIT)   # a minute after it went quiet

    def test_firmware_matches_the_model(self):
        tick = NAV[NAV.index("static bool chat_idle_tick(bool close)"):]
        tick = tick[:tick.index("\n}\n")]
        self.assertIn("#define CHAT_IDLE_MS 60000", NAV)
        self.assertIn("talk_busy() || live_busy() || s_turn != TURN_NONE || s_handsfree || (s_live && s_live_shown < s_live_len)", tick)
        self.assertIn("s_chat_timed_out = true;", tick)      # silent: main plays no end chime
        self.assertIn("settle(SHEET_CHAT, false);", tick)    # slides up and away
        self.assertIn("if (!timed_out && talk != TALK_IDLE) end_chime();", MAIN)


if __name__ == "__main__":
    unittest.main()
