"""Apple-style memory, step 2 (27 Dec): Music, the camera clip player and Gallery (and the drawer, an install, the
icons) borrow the face's two frame blocks through one lend API (arena_lend / arena_lend_one), logged as
"arena: lent to <app> N KB" and "arena: back after N ms". arena_logic.c built on the Mac."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
CAMERA, GALLERY, GVIEW, MUSIC = 1, 2, 4, 16
ONE = 0x10000
BB = 466 * 466 * 2 + 16


def src(f):
    return (FW / f).read_text()


class Lines(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.d.name, "arena.so")
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(FW), str(FW / "arena_logic.c"), "-o", str(so)], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.arena_line.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint, ctypes.c_size_t,
                                       ctypes.c_int64, ctypes.c_char_p, ctypes.c_size_t]

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def setUp(self):
        self.a = ctypes.create_string_buffer(17 * 8 + 8)

    def line(self, was, now, who, t, bytes_=2 * BB):
        out = ctypes.create_string_buffer(128)
        r = self.lib.arena_line(self.a, was, now, who, bytes_, t, out, 128)
        return out.value.decode() if r else None

    def test_music_lent_and_back(self):
        self.assertEqual(self.line(0, MUSIC, MUSIC, 1000), "arena: lent to Music 848 KB")
        self.assertEqual(self.line(MUSIC, 0, MUSIC, 6230), "arena: back after 5230 ms (Music)")

    def test_asked_twice_says_nothing(self):
        self.line(0, MUSIC, MUSIC, 0)
        self.assertIsNone(self.line(MUSIC, MUSIC, MUSIC, 10))
        self.assertIsNone(self.line(0, 0, GALLERY, 10))   # a pal not playing lends nothing

    def test_shared_holders(self):
        self.line(0, GALLERY, GALLERY, 0)
        s = self.line(GALLERY, GALLERY | GVIEW, GVIEW, 100)
        self.assertTrue(s.startswith("arena: lent to Gallery picture 848 KB (already lent"), s)
        self.assertEqual(self.line(GALLERY | GVIEW, GALLERY, GVIEW, 400), "arena: back after 300 ms (Gallery picture; still lent, holders 2)")
        self.assertEqual(self.line(GALLERY, 0, GALLERY, 900), "arena: back after 900 ms (Gallery)")

    def test_camera_clip_and_still(self):
        self.assertEqual(self.line(0, CAMERA, CAMERA, 0), "arena: lent to camera clip 848 KB")
        self.assertEqual(self.line(0, ONE, ONE, 0, BB), "arena: lent to camera still 424 KB")
        self.assertEqual(self.line(ONE, 0, ONE, 1200, BB), "arena: back after 1200 ms (camera still)")


class Wired(unittest.TestCase):
    def test_every_lend_goes_through_the_api(self):
        for f in ("nav.c", "gallery.c", "cam_alert.c", "ota.c", "icons_inflate.c"):
            s = src(f)
            self.assertNotIn("sprites_release_frames_for(", s, f)
            self.assertNotIn("sprites_release_frames(", s, f)
            self.assertNotIn("sprites_lend_one(", re.sub(r"//.*", "", s), f)
            self.assertIn('#include "arena.h"', s, f)
        self.assertIn("if (s_music && s_panel == s_music) arena_lend(SPR_LEND_MUSIC, true);", src("nav.c"))
        self.assertIn("arena_lend(SPR_LEND_CAMERA, true);", src("cam_alert.c"))
        self.assertIn("arena_lend_one(true, need)", src("cam_alert.c"))

    def test_api_logs(self):
        a = src("arena.c")
        self.assertIn("sprites_release_frames_for(who, on);", a)
        self.assertIn("say(was, sprites_lent_to(), who, 2 * BB_SIZE);", a)
        self.assertIn('use_log("%s", line);', a)
        self.assertIn('"arena.c" "arena_logic.c"', src("CMakeLists.txt"))


if __name__ == "__main__":
    unittest.main()
