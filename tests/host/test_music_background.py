"""Music asked for in a call that waits for its end outlives Messages and the call (27 Dec: closing
Messages seemed to cancel it; it ran, and nothing showed it). Home's pill says "Starting music in <room>...", then
"Playing in <room>" or a plain error; "never mind", pause or a tap on the pill lets it go. The "you can hang up
now" line stays (kept on purpose); Puffs never ends the call itself for it."""
import ctypes
import json
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Compiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        d = pathlib.Path(cls.tmp.name)
        so = d / "t.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", str(so),
                        *(str(FW / f) for f in ("live_tools_logic.c", "vnotes_logic.c", "live_kit_logic.c", "live_logic.c", "draw_logic.c")), "-lm"],
                       check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.lt_cancels.restype = ctypes.c_bool
        cls.c.lt_cancels.argtypes = [ctypes.c_char_p]
        (d / "j.c").write_text('#include <stdio.h>\n#include "live_tools_logic.h"\nint main(void){puts(LT_MUSIC_JSON);return 0;}')
        subprocess.run(["cc", "-I", str(FW), "-o", str(d / "j"), str(d / "j.c")], check=True)
        cls.tool = json.loads(subprocess.run([str(d / "j")], capture_output=True, text=True, check=True).stdout)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_never_mind_words(self):
        for w in ("Never mind", "nevermind the music", "cancel that", "don't play it after all", "forget it"):
            self.assertTrue(self.c.lt_cancels(w.encode()), w)
        for w in ("play something cancelled-sounding", "what's the weather", "play the harbor band", ""):
            self.assertFalse(self.c.lt_cancels(w.encode()), w)

    def test_the_tool_has_cancel(self):
        self.assertIn("cancel", self.tool["parameters"]["properties"]["action"]["enum"])
        self.assertIn("never mind", read("live_tools_logic.h"))


class Present(unittest.TestCase):
    def test_pill_on_while_waiting_and_after(self):
        m = read("music.c")
        self.assertIn("pill_wait(room);", body(m, "static void voice_wait("))
        self.assertIn("hang up now", body(m, "static void voice_wait("))   # kept on purpose
        t = body(m, "static void pill_tick(")
        for s in ('"Playing in %s"', "PILL_FAIL_MS", "music_later_cancel()", "PILL_GONE_MS"):
            self.assertIn(s, t)
        self.assertIn("s_later_played, true", body(m, "static void later_task("))

    def test_cancel_paths(self):
        m = read("music.c")
        v = body(m, "void music_voice(")
        self.assertIn('"cancel"', v)
        self.assertIn('"pause") && music_later_cancel()', v)
        self.assertNotIn("sonos_find_later_drop", v)   # through music_later_cancel, so the pill goes too
        lt = read("live_tools.c")
        self.assertIn("music_later_cancel(); return;", body(lt, "void live_tools_find("))
        self.assertIn("lt_cancels(words)", body(lt, "bool live_tools_delegate("))

    def test_leaving_messages_never_cancels_it(self):
        """main.c's swipe-away hushes the answer only; nothing there lets go of the waiting music, and the call's own
        end never does either (only sonos_find's 2 min keep)."""
        for f in ("main.c", "live.c", "nav.c", "voicechat.c"):
            src = read(f)
            self.assertNotIn("sonos_find_later_drop", src, f)
            self.assertNotIn("music_later_cancel", src, f)

    def test_status_pill_music(self):
        u, h = read("ui_status.c"), read("ui_status.h")
        self.assertIn("void ui_status_music(const char *text, void (*tap)(void));", h)
        a = body(u, "static void pill_apply(")
        self.assertIn("s_d_music_tap = on && *mu && s_music_tap;", a)   # a tap counts only while music's words show
        t = body(u, "static void music_touch(")
        self.assertIn("s_d_music_tap &&", t)
        self.assertIn("<= MT_SLOP", t)                                  # a drag from the top is never a tap
        self.assertNotIn("lv_obj_add_flag(s_pill, LV_OBJ_FLAG_CLICKABLE", u)   # the pill still takes no touch
        self.assertIn("*music", body(u, "static bool pill_bake("))


if __name__ == "__main__":
    unittest.main()
