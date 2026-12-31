"""The home mic (owner, 19 Dec 11:28-11:30 AM, options A and C): a round mic button at the lower right of
every home (Voice strip's face, Classic Pals, Watch). A tap is a talk-button press. Drawn once, shown
only on a resting home.

Logic: home_mic_logic.c is compiled and run here. Presence (preflash): it's in the build, wired."""
import ctypes
import pathlib
import re
import sys
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
D = 66


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "hm.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "home_mic_logic.c"), "-lm"], check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        lib.hm_render.argtypes = [ctypes.c_void_p] * 4 + [ctypes.c_int]
        lib.hm_shown.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_int, ctypes.c_bool]
        lib.hm_shown.restype = ctypes.c_bool

    def render(self):
        g = 34
        grgb, ga = (ctypes.c_uint16 * (g * g))(), (ctypes.c_uint8 * (g * g))()
        for y in range(10, 24):
            for x in range(13, 21):
                grgb[y * g + x], ga[y * g + x] = 0xFFFF, 255   # a made-up white mic body
        rgb, a = (ctypes.c_uint16 * (D * D))(), (ctypes.c_uint8 * (D * D))()
        self.lib.hm_render(rgb, a, grgb, ga, g)
        return rgb, a

    def test_round_95_percent_dark_disc(self):
        rgb, a = self.render()
        for x, y in ((0, 0), (D - 1, 0), (0, D - 1), (D - 1, D - 1)):
            self.assertEqual(a[y * D + x], 0)                  # corners see-through: round
        self.assertEqual(a[8 * D + D // 2], 242)               # the fill at 95%
        self.assertEqual(rgb[8 * D + D // 2], 0x2965)          # #2C2C2E

    def test_faint_white_edge(self):
        rgb, a = self.render()
        edge = rgb[(D // 2) * D + 1]                           # the left rim, middle
        self.assertGreater(edge >> 11, 0x2965 >> 11)           # lighter than the fill
        self.assertLess(edge >> 11, 0x10)                      # but only a little (12%)

    def test_mic_in_the_middle(self):
        rgb, a = self.render()
        i = (16 + 16) * D + 16 + 16
        self.assertEqual(rgb[i], 0xFFFF)
        self.assertEqual(a[i], 255)

    def test_shown_only_on_a_resting_home(self):
        s = self.lib.hm_shown
        self.assertTrue(s(True, False, 0, False))
        self.assertFalse(s(False, False, 0, False))   # sheets, Messages, panels
        self.assertFalse(s(True, True, 0, False))     # listening
        self.assertFalse(s(True, False, 1, False))    # doze / ZZZ rest
        self.assertFalse(s(True, False, 0, True))     # the Watching list or a clip over home


class Presence(unittest.TestCase):
    def read(self, name):
        return (FW / name).read_text()

    def test_in_the_build_and_wired(self):
        cm = self.read("CMakeLists.txt")
        self.assertIn('"home_mic.c"', cm)
        self.assertIn('"home_mic_logic.c"', cm)
        self.assertIn("home_mic_tick();", self.read("watch.c"))

    def test_tap_is_a_talk_press(self):
        hm = self.read("home_mic.c")
        self.assertIn("app_post(EV_PTT_START, 3);", hm)
        self.assertIn("nav_home_drag_attach(b);", hm)   # a pull from either button still pulls

    def test_one_place_lower_right(self):
        h = self.read("home_mic.h")
        # 12:43 PM: lower and nearer the edge, a Sonos button mirroring it (68 px glass)
        # 12:52 PM: exactly the record screen's send arrow (15% larger, 58 px); Sonos mirrors it
        # 27 Dec: two 84 px clear glass circles, 6 px inside the rim (test_ui_frost.py checks the geometry)
        self.assertIn("#define HOME_MIC_CX   373", h)
        self.assertIn("#define HOME_MIC_CY   354", h)
        self.assertIn("#define HOME_MUSIC_CX (466 - HOME_MIC_CX)", h)
        self.assertIn("#define HOME_BTN_D    84", h)   # 62 -> 84
        self.assertEqual(self.read("home_mic.c").count("HOME_MIC_CX"), 2)   # the position and the log only

    def test_drawn_once_never_invalidated(self):
        hm = self.read("home_mic.c")
        self.assertNotIn("lv_obj_invalidate", hm)
        self.assertNotIn("lv_timer_create", hm)
        self.assertEqual(hm.count("lv_image_set_src(b, tile);"), 1)   # one picture per button, made on the Mac
        self.assertIn("if (at == s_shown) return;", hm)     # nothing changes unless it shows or hides
        self.assertIn("camplay_busy()", hm)


class CrispIcons(unittest.TestCase):
    """Owner, 19 Dec 11:32 AM: the mic looked pixelated. Material Symbols (pinned, Apache-2.0), made on
    the Mac at the exact size, A8, drawn 1:1 recoloured: no scaling, nothing made on the keychain."""

    def test_generated_file_is_current_and_pinned(self):
        r = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "make_vc_icons.py"), "--check"],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)   # also checks every SVG's sha256
        self.assertIn("10ecc14790612ca8fd164e3f4ffe9c16fc50d5b7", (ROOT / "tools" / "material-symbols" / "SOURCE.md").read_text())
        self.assertIn("Apache License", (ROOT / "docs" / "licenses" / "MaterialSymbols-Apache-2.0.txt").read_text())

    def test_a8_at_size(self):
        src = (FW / "vc_icons.c").read_text()
        for name, size in (("vc_icon_mic", 46), ("vc_icon_note", 46), ("vc_icon_arrow", 30)):   # 46 px glyph box (27 Dec)
            self.assertIn(f".cf = LV_COLOR_FORMAT_A8, .w = {size}, .h = {size}", src[src.index(f"const lv_image_dsc_t {name}"):])
        mic = src[src.index("vc_icon_arrow_px"):]
        vals = [int(v) for v in re.findall(r"\d+", mic[mic.index("{") + 1:mic.index("}")])]
        self.assertEqual(len(vals), 30 * 30)
        self.assertTrue(any(0 < v < 255 for v in vals))       # anti-aliased edges
        self.assertGreater(sum(v == 255 for v in vals), 60)   # a solid body

    def test_every_mic_and_glyph_uses_them(self):
        vc, hm = (FW / "voicechat.c").read_text(), (FW / "home_mic.c").read_text()
        self.assertIn("&vc_icon_mic, &ui_frost_clear", vc)       # Messages' mic: the clear glass, a white mic
        self.assertIn("glyph_obj(s_send, &vc_icon_arrow)", vc)
        self.assertIn("lv_obj_set_style_image_recolor(im, lv_color_white(), 0);", vc)
        self.assertIn("&vc_icon_mic, &ui_frost_clear", hm)       # the home mic: the same glass
        self.assertIn("&vc_icon_note, &ui_frost_clear", hm)      # and Sonos (27 Dec)
        self.assertIn("tile_button(&home_tile_sonos_on, HOME_MUSIC_CX", hm)   # its gradient while it plays
        for old in ("sprites_mic_glyph_render", "draw_glyphs", "s_mic_pic"):
            self.assertNotIn(old, vc)
            self.assertNotIn(old, hm)
        self.assertNotIn("lv_image_set_scale", vc[vc.index("static lv_obj_t *glyph_obj"):][:600])
        self.assertIn('"vc_icons.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()


class HomeTiles(unittest.TestCase):
    """The mic and Sonos buttons as the Apps drawer's round tiles (owner, 19 Dec 1:11 PM), made once on the Mac."""

    def test_generated_file_is_current(self):
        py = ROOT / "companion" / ".venv-voice" / "bin" / "python"
        if not py.exists():
            self.skipTest("no numpy venv")
        r = subprocess.run([str(py), "-I", str(ROOT / "tools" / "make_home_tiles.py"), "--check"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_tiles_at_size_round_and_coloured(self):
        src = (FW / "home_tiles.c").read_text()
        D = 84   # HOME_BTN_D (62 until 27 Dec); only the playing tile is a picture now, the rest is glass
        for name in ("home_tile_sonos_on",):
            self.assertIn(".cf = LV_COLOR_FORMAT_RGB565A8, .w = 84, .h = 84", src[src.index(f"const lv_image_dsc_t {name}"):])
            body = src[src.index(f"{name}_px["):]
            vals = [int(v) for v in re.findall(r"\d+", body[body.index("{") + 1:body.index("}")])]
            self.assertEqual(len(vals), D * D * 3)
            a = vals[D * D * 2:]
            self.assertEqual(a[0], 0)                      # round: the corners see-through
            self.assertEqual(a[(D // 2) * D + D // 2], 255)         # the middle solid
            px = lambda x, y: vals[(y * D + x) * 2] | vals[(y * D + x) * 2 + 1] << 8
            g = lambda c: ((c >> 5) & 63) * 4
            r = lambda c: (c >> 11) * 8
            edge = px(D // 2, 8)                               # inside the rim, above the glyph: the gradient's colour
            self.assertGreater(abs(g(edge) - r(edge)), 24)  # coloured, not grey
            white = sum(1 for y in range(22, 62) for x in range(22, 62) if r(px(x, y)) > 220 and g(px(x, y)) > 220)
            self.assertGreater(white, 80)                  # a white glyph in the middle

    def test_home_buttons_draw_the_tiles(self):
        hm = (FW / "home_mic.c").read_text()
        self.assertNotIn("gl_render", hm)                  # no per-boot glass maths, no PSRAM
        self.assertIn("lv_image_set_src(b, tile);", hm)
        self.assertIn('"home_tiles.c"', (FW / "CMakeLists.txt").read_text())
