"""The saved tick (owner, 22 Dec 3:42 PM): ~1 s full screen, black, a 150 px #34C759 circle with a white check, one
line under it. Only after a confirmed save (the Mac's K frame, sent only once a write went through), never on the ask,
never for drawings; waits for the voice, never over a call; never wakes a resting screen; quiet hours; the success
buzz; a tap closes it; it's an overlay, so the same screen is there after."""
import ctypes
import pathlib
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))


class When(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "st.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "saved_tick_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    class W(ctypes.Structure):
        _fields_ = [("age_ms", ctypes.c_int), ("awake", ctypes.c_bool), ("quiet", ctypes.c_bool),
                    ("talking", ctypes.c_bool), ("call", ctypes.c_bool)]

    def act(self, **k):
        w = self.W(**{"age_ms": 100, "awake": True, "quiet": False, "talking": False, "call": False, **k})
        return ["wait", "show", "drop"][self.lib.saved_tick_when(ctypes.byref(w))]

    def test_rules(self):
        self.assertEqual(self.act(), "show")
        self.assertEqual(self.act(talking=True), "wait")        # the voice strip finishes first
        self.assertEqual(self.act(call=True), "wait")           # never over a call's audio
        self.assertEqual(self.act(awake=False), "drop")         # never wakes a resting screen
        self.assertEqual(self.act(quiet=True), "drop")          # quiet hours
        self.assertEqual(self.act(talking=True, age_ms=16000), "drop")


class Wired(unittest.TestCase):
    def test_presence(self):
        c = (FW / "saved_tick.c").read_text()
        for s in ("lv_obj_set_size(c, 150, 150)", "lv_color_hex(0x34C759)", 'haptic_play_named("success")',
                  "lv_layer_top()", "TICK_SHOW_MS", "LV_EVENT_PRESSED"):
            self.assertIn(s, c)
        self.assertIn("else if (type == 'K') saved_tick_request(text);", (FW / "talk.c").read_text())
        self.assertIn("saved_tick_poll();", (FW / "watch.c").read_text())
        self.assertIn('"saved_tick.c" "saved_tick_logic.c"', (FW / "CMakeLists.txt").read_text())

    def test_returns_to_the_same_screen(self):   # an overlay on the top layer, deleted: nothing under it changes
        c = (FW / "saved_tick.c").read_text()
        close = c[c.index("static void close_tick(void)"):c.index("static void done_cb")]
        self.assertIn("lv_obj_delete_async(s_root)", close)
        for s in ("nav_", "lv_screen_load", "avatar_cover"):
            self.assertNotIn(s, c.replace("avatar_rest_stage", ""))


class Bridge(unittest.TestCase):
    def tools(self):
        import puffs_tools
        t = puffs_tools.Tools.__new__(puffs_tools.Tools)
        t.log_activity = lambda *a, **k: None
        return t

    def test_failed_save_no_tick(self):
        import puffs_tools
        t = self.tools()

        class Bad:
            def append(self, *a): raise puffs_tools.ToolError("disk full")
        t.vault = Bad()
        t._str = lambda v, n: str(v)
        with self.assertRaises(puffs_tools.ToolError):
            t.t_vault_append("Notes/x.md", "hello")
        self.assertFalse(getattr(t, "saved_where", []))

    def test_good_save_tick(self):
        t = self.tools()

        class Good:
            def append(self, *a): pass
        t.vault = Good()
        t._str = lambda v, n: str(v)
        t.t_vault_append("Notes/x.md", "hello")
        self.assertEqual(t.saved_where, ["Saved to notes"])

    def test_bridge_sends_k_only_from_saved_where_and_never_for_drawings(self):
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn('self._frame(b"K", tools.saved_where[-1]', b)
        self.assertIn("brain.tools.saved_where = []", b)
        t = (ROOT / "companion" / "puffs_tools.py").read_text()
        draw = t[t.index("    def t_draw("):t.index("    def t_list_read(")]
        self.assertNotIn("saved_where", draw)


if __name__ == "__main__":
    unittest.main()
