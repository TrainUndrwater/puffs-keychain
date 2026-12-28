"""Face profiles and the face-switch fix (owner, 23 Dec 5:57 PM photo: a face drawn ~43 px left and too high after a
switch from Reindeer; "every face needs its own profile ... positioning, scale, height and width"; 6:00 PM: a face "a
little larger ... over top the clock again"). The home face is placed from its own art's box, read from its
frame's rows (no 290 KB still: PSRAM's largest block was 280 KB at 5:56), and its profile line; the picture and the
clock's cut-out come from the same numbers. Compiled C (voicechat_logic.c) plus source checks."""
import ctypes
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
COMP = FW.parents[1] / "companion"
read = lambda n: (FW / n).read_text()
# voicechat_face.h's numbers
PAL_W, PAL_TOP, SCENE_W, SCENE_BOTTOM = 340, 145, 300, 464


class Place(ctypes.Structure):
    _fields_ = [("scale", ctypes.c_int), ("top", ctypes.c_int), ("dx", ctypes.c_int)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        cls.vc = ctypes.CDLL(str(so))
        cls.vc.vc_place.restype = Place
        cls.vc.vc_place.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_char_p] + [ctypes.c_int] * 4
        cls.vc.vc_profile_line.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def place(self, pw, ph, line=None):
        p = self.vc.vc_place(pw, ph, line.encode() if line else None, PAL_W, PAL_TOP, SCENE_W, SCENE_BOTTOM)
        return p.scale, p.top, p.dx

    def line(self, text, face):
        out = ctypes.create_string_buffer(160)
        return out.value.decode() if self.vc.vc_profile_line(text.encode(), face.encode(), out, 160) else None

    def test_automatic_is_unchanged(self):
        self.assertEqual(self.place(290, 321), (256, 145, 0))              # a pal: its own size, top at 145
        self.assertEqual(self.place(466, 300), (256, 164, 0))              # a full-screen scene: own size, foot at 464
        self.assertEqual(self.place(380, 300)[0], 300 * 256 // 380)        # a scene: 300 px wide

    def test_grow_keeps_the_foot(self):
        s, t, _ = self.place(290, 321)
        foot = t + 321 * s // 256
        s2, t2, _ = self.place(290, 321, " grow=115")
        self.assertEqual(s2, 256 * 115 // 100)
        self.assertEqual(t2 + 321 * s2 // 256, foot)                      # the foot stays
        self.assertLess(t2, t - 40)                                       # the heads rise into the digits' foot

    def test_width_top_bottom_dx(self):
        self.assertEqual(self.place(290, 321, "width=319")[0], 319 * 256 // 290)
        self.assertEqual(self.place(290, 321, "top=120")[1], 120)
        s, t, _ = self.place(290, 321, "bottom=470")
        self.assertEqual(t + 321 * s // 256, 470)
        self.assertEqual(self.place(290, 321, "dx=-12")[2], -12)
        self.assertEqual(self.place(290, 321, "grow=9000"), self.place(290, 321))   # out of range: ignored

    def test_lines(self):
        text = "# faces\ngarden grow=115   # 23 Dec\n  reindeer7 grow=100\ngarden2 top=99\n"
        self.assertEqual(self.line(text, "garden").strip(), "grow=115")
        self.assertEqual(self.line(text, "reindeer7").strip(), "grow=100")
        self.assertEqual(self.line(text, "garden2").strip(), "top=99")
        self.assertIsNone(self.line(text, "fam"))
        self.assertIsNone(self.line(text, "christmas"))

    def test_row_box_every_other_pixel(self):
        lit, dark = 0xFFFF, 0x0000
        row = (ctypes.c_uint16 * 6)(dark, lit, lit, dark, lit, dark)   # x 11..16
        a, b = ctypes.c_int(466), ctypes.c_int(-1)
        self.vc.vc_box_row(row, 11, 6, ctypes.byref(a), ctypes.byref(b))
        self.assertEqual((a.value, b.value), (12, 12))                 # even x only: 12 (lit), 14 dark, 16 dark


class Switch(unittest.TestCase):
    def test_placed_at_every_switch_with_no_big_buffer(self):
        v = read("voicechat.c")
        bake = v[v.index("static void bake(int64_t now)"):]
        self.assertLess(bake.index("sprites_measure(pal, &w, &h, box)"), bake.index("sprites_load_still(pal"))   # before the card read
        self.assertIn("if (strcmp(pal, vcface_placed()))", bake)
        s = read("sprites.c")
        m = s[s.index("bool sprites_measure("):s.index("uint8_t *sprites_load_still(")]
        self.assertIn("uint16_t row[466];", m)
        self.assertNotIn("malloc", m)
        f = read("voicechat_face.c")
        self.assertIn("lv_obj_set_pos(s_pal, VCF_PAL_CX + s_dx - s_cx, s_pal_top - s_y0);", f)      # the picture
        self.assertIn("int sx = s_cx + (x - VCF_PAL_CX - s_dx) * 256 / s_scale;", f)               # its clock cut-out
        self.assertIn("s_placed[0] = 0;", f)

    def test_profiles_from_the_mac(self):
        self.assertIn('voicechat_profiles_offer(fp->valuestring)', read("mac_status.c"))
        v = read("voicechat.c")
        self.assertIn('watch_request("/face/profiles", false, buf, 4096, 8000)', v)
        self.assertIn('#define FACE_PROFILES STORAGE_ROOT "/puffs/face-profiles.txt"', v)
        b = (COMP / "puffs_bridge.py").read_text()
        self.assertIn('FACE_PROFILES = Path("~/.config/puffs/face-profiles.txt").expanduser()', b)
        self.assertIn('extras["fp"] = face_profiles()[0]', b)


if __name__ == "__main__":
    unittest.main()
