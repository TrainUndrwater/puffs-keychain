"""Home's two glass buttons and the talking bar (27 Dec): talking from home keeps home with the face playing and the
glass bar over it, and the note and the mic were drawn on top of the bar (the note over its left end, the mic over
Stop). talk_listening() is the recorded path only, so in a call they came back ~2.5 s after a mic tap and never went
for the top button. Now the bar (or a call from home / the demo waiting for it) counts as listening, they go the frame
the bar comes, come back once it's gone, and a note tap does nothing while it's up.

Logic: home_mic_logic.c compiled and walked through each case. Presence: the wiring in the sources."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


def read(name):
    return (FW / name).read_text()


def fn(src, sig):
    i = src.index(sig)
    j = src.index("\n}\n", i)
    return src[i:j]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "hm.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "home_mic_logic.c"), "-lm"], check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        lib.hm_shown.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_int, ctypes.c_bool]
        lib.hm_shown.restype = ctypes.c_bool
        lib.hm_bar_up.argtypes = [ctypes.c_bool] * 4
        lib.hm_bar_up.restype = ctypes.c_bool
        lib.hm_music_tap_acts.argtypes = [ctypes.c_bool]
        lib.hm_music_tap_acts.restype = ctypes.c_bool

    def shown(self, moving=False, call_home=False, demo=False, talk=False, pressed=False, settled=True, strip=True):
        """home_mic_tick, as written: the bar counts as listening"""
        bar = self.lib.hm_bar_up(moving, strip, call_home, demo)
        return self.lib.hm_shown(settled, talk or pressed or bar, 0, False)

    def test_resting_home_shows_them(self):
        self.assertTrue(self.shown())

    def test_live_call_from_home_mic_tap(self):
        # the tap's 2.5 s press, then the call waits (call_home) with the bar up, past the press window
        self.assertFalse(self.shown(pressed=True, call_home=True))
        self.assertFalse(self.shown(call_home=True, moving=True))   # 2.5 s on: talk_listening() is false in a call
        self.assertFalse(self.shown(call_home=True))                # between the press and the bar's first tick

    def test_live_call_from_top_button(self):
        # no press window at all for the top button's call (it breaks before home_mic_talk_pressed)
        self.assertFalse(self.shown(call_home=True))
        self.assertFalse(self.shown(call_home=True, moving=True))

    def test_demo_hides_them(self):
        self.assertFalse(self.shown(demo=True))
        self.assertFalse(self.shown(demo=True, moving=True))

    def test_back_after_no_words_stop_or_error(self):
        # every end goes through live_chat's one end (voicechat_live(false): call_home off), the bar leaves (LEAVE)
        self.assertFalse(self.shown(moving=True))                   # still sliding away: not yet
        self.assertTrue(self.shown())                               # gone: back
        self.assertFalse(self.shown(settled=False))                 # an error toast's Messages or a sheet: home first

    def test_stop_pressed_line_still_closing(self):
        self.assertFalse(self.shown(call_home=True))                # bar gone, the call not over yet: still away

    def test_classic_call_unchanged(self):
        self.assertTrue(self.shown(call_home=True, strip=False))    # no bar in Classic: as before

    def test_note_tap_ignored_while_bar_up(self):
        self.assertFalse(self.lib.hm_music_tap_acts(True))
        self.assertTrue(self.lib.hm_music_tap_acts(False))

    def test_stop_tap_reaches_the_bar(self):
        # the buttons are hidden (LV_OBJ_FLAG_HIDDEN: no hit test) whenever the bar is up, so Stop gets the tap
        for kw in ({"moving": True}, {"call_home": True, "moving": True}, {"demo": True, "moving": True}):
            self.assertFalse(self.shown(**kw))


class Presence(unittest.TestCase):
    def test_tick_counts_the_bar(self):
        tick = fn(read("home_mic.c"), "void home_mic_tick(void)")
        self.assertIn("talk_listening() || pressed || voicechat_bar_home()", tick)
        self.assertIn('#include "voicechat.h"', read("home_mic.c"))

    def test_bar_home_check(self):
        vc = read("voicechat.c")
        self.assertIn("bool voicechat_bar_home(void) { return hm_bar_up(s_phase != VC_IDLE, s_on, s_call_home, s_demo); }", vc)
        self.assertIn('#include "home_mic_logic.h"', vc)
        self.assertIn("bool voicechat_bar_home(void);", read("voicechat.h"))

    def test_hidden_the_frame_the_bar_begins(self):
        rec = fn(read("voicechat.c"), "static void rec_begin(bool from_chat, int64_t now)")
        self.assertIn("if (!from_chat) home_mic_hide_now();", rec)
        self.assertLess(rec.index("hide(s_ov, false);"), rec.index("home_mic_hide_now();"))

    def test_both_presses_reach_the_call_from_home(self):
        hm = read("home_mic.c")
        self.assertIn("app_post(EV_PTT_START, 3);", fn(hm, "static void tap_cb(lv_event_t *e)"))   # = the top button
        self.assertIn('live_chat_press(woke ? "wake" : "talk")', read("main.c"))
        self.assertIn("voicechat_call_home(true);", read("live_chat.c"))
        self.assertIn("if (!on) s_call_home = false;", fn(read("voicechat.c"), "void voicechat_live(bool on)"))

    def test_note_tap_guarded(self):
        cb = fn(read("home_mic.c"), "static void music_cb(lv_event_t *e)")
        self.assertIn("if (!hm_music_tap_acts(voicechat_bar_home())) return;", cb)
        self.assertLess(cb.index("hm_music_tap_acts"), cb.index("nav_open_music_locked();"))

    def test_stop_is_on_the_bar(self):
        vc = read("voicechat.c")
        self.assertIn("s_send = circle(s_ov, VC_STOP_D, VC_STOP);", vc)
        self.assertIn("lv_obj_add_event_cb(s_send, send_cb, LV_EVENT_RELEASED, NULL);", vc)


if __name__ == "__main__":
    unittest.main()
