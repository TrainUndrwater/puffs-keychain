"""The Watch home screen (owner approved 18 Dec 2026, 8:37 PM: "Build it"; spec watch-home-kit/
WATCH-HOME-SPEC.md, the playground "Puffs Watch home screen"). Settings > Appearance > Home screen:
Pals (unchanged) or Watch. These checks fail if any piece goes missing from a branch: the setting,
the face, the Oswald digit font, the stack's order rule, the clock fitting beside the date, and the
performance rules (no pal behind the face, the minute repaints only the clock)."""
import ctypes
import hashlib
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "hw.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "home_watch_logic.c")], check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        lib.hw_stack_order.argtypes = [ctypes.POINTER(ctypes.c_int64), ctypes.POINTER(ctypes.c_int), ctypes.c_int,
                                       ctypes.c_bool, ctypes.c_bool, ctypes.c_bool, ctypes.c_void_p, ctypes.c_int]
        lib.hw_clock_text.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_char_p, ctypes.c_size_t]
        lib.hw_date_text.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_char_p, ctypes.c_size_t]
        lib.hw_flip.argtypes = [ctypes.c_int, ctypes.c_float, ctypes.c_int, ctypes.c_int]
        lib.hw_drag_t.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int]
        lib.hw_drag_t.restype = ctypes.c_float

    def order(self, at, age, upnext=False, weather=False, music=False):
        n = len(at)
        A = (ctypes.c_int64 * max(n, 1))(*at)
        G = (ctypes.c_int * max(n, 1))(*age)
        out = (ctypes.c_uint8 * 40)()
        k = self.lib.hw_stack_order(A, G, n, upnext, weather, music, out, 20)
        cards = []
        for i in range(k):
            kind, alert = out[2 * i], ctypes.c_int8(out[2 * i + 1]).value
            cards.append(("alert", alert) if kind == 0 else ("upnext", "weather", "music")[kind - 1])
        return cards

    def test_alerts_newest_first_then_weather_then_music(self):
        self.assertEqual(self.order([100, 300, 200], [5, 1, 3], weather=True, music=True),
                         [("alert", 1), ("alert", 2), ("alert", 0), "weather", "music"])

    def test_age_when_the_mac_sent_no_time(self):
        self.assertEqual(self.order([0, 0, 0], [30, 2, 9]), [("alert", 1), ("alert", 2), ("alert", 0)])

    def test_up_next_sits_between_alerts_and_weather(self):
        self.assertEqual(self.order([5], [0], upnext=True, weather=True), [("alert", 0), "upnext", "weather"])

    def test_nothing_but_weather_or_nothing(self):
        self.assertEqual(self.order([], [], weather=True), ["weather"])
        self.assertEqual(self.order([], []), [])

    def test_at_most_six_alerts(self):
        self.assertEqual(len(self.order(list(range(1, 10)), [0] * 9)), 6)

    def clock(self, h, m):
        b = ctypes.create_string_buffer(16)
        self.lib.hw_clock_text(h, m, b, 16)
        return b.value.decode()

    def test_clock_twelve_hour_no_leading_zero(self):
        self.assertEqual(self.clock(0, 5), "12:05")
        self.assertEqual(self.clock(9, 7), "9:07")
        self.assertEqual(self.clock(12, 59), "12:59")
        self.assertEqual(self.clock(23, 0), "11:00")

    def test_date_three_lines(self):
        b = ctypes.create_string_buffer(32)
        self.lib.hw_date_text(6, 11, 19, b, 32)
        self.assertEqual(b.value.decode(), "SAT\nDEC\n19")

    def test_flip_past_24_px_never_past_the_ends(self):
        f = self.lib.hw_flip
        self.assertEqual(f(-30, 0.0, 0, 3), 1)    # up: the next card
        self.assertEqual(f(30, 0.0, 1, 3), -1)    # down: the previous one
        self.assertEqual(f(-20, 0.0, 0, 3), 0)    # short and slow: stays
        self.assertEqual(f(-12, -0.8, 0, 3), 1)   # short but flicked
        self.assertEqual(f(-60, 0.0, 2, 3), 0)    # the last card
        self.assertEqual(f(60, 0.0, 0, 3), 0)     # the first card

    def test_drag_follows_with_little_give_at_the_ends(self):
        self.assertAlmostEqual(self.lib.hw_drag_t(-59, 0, 3), 0.5, places=2)
        self.assertLessEqual(self.lib.hw_drag_t(200, 0, 3), 0.1001)


class Presence(unittest.TestCase):
    def setUp(self):
        self.hw = (FW / "home_watch.c").read_text()
        self.nav = (FW / "nav.c").read_text()
        self.main = (FW / "main.c").read_text()
        self.avatar = (FW / "avatar.c").read_text()
        self.watch = (FW / "watch.c").read_text()
        self.cmake = (FW / "CMakeLists.txt").read_text()

    def test_setting_saved_and_in_appearance(self):
        self.assertIn('nvs_set_u8(n, "home_layout", watch ? 1 : 0);', self.hw)
        self.assertIn('nvs_get_u8(n, "home_layout", &v);', self.hw)
        look = self.nav[self.nav.index("// DISPLAY (was Appearance)"):self.nav.index("// SOUND & VOICE")]
        self.assertIn('m_group(pg, "HOME SCREEN");', look)
        self.assertIn('s_home_pick = m_choice(pg, "Characters", "Watch", home_watch_on(), home_pick_cb, 0);', look)   # 21 Dec 12:53 PM
        self.assertIn("home_watch_set(", self.nav)

    def test_face_built_and_ticked(self):
        self.assertIn("home_watch_init();", self.nav)
        self.assertIn("home_watch_tick(", self.main)
        for f in ("home_watch.c", "home_watch_logic.c", "oswald_110_clock.c", "inter_medium_40_date.c", "inter_semibold_27.c"):
            self.assertIn(f'"{f}"', self.cmake)

    def test_oswald_digits_only_and_licensed(self):
        src = (FW / "oswald_110_clock.c").read_text()
        self.assertIn("--symbols 0123456789: --size 110", src)
        self.assertEqual(len(re.findall(r"/\* U\+[0-9A-F]+ ", src)), 11)   # ten digits and the colon
        fonts = ROOT / "firmware" / "fonts"
        self.assertEqual(hashlib.sha256((fonts / "Oswald-wght.ttf").read_bytes()).hexdigest(),
                         "5b38c246e255a12f5712d640d56bcced0472466fc68983d2d0410ec0457c2817")
        self.assertIn("SIL OPEN FONT LICENSE", (fonts / "OFL-Oswald.txt").read_text().upper())

    @staticmethod
    def advances(path):
        t = path.read_text()
        syms = re.findall(r'/\* U\+([0-9A-F]+) ', t)
        adv = [int(a) / 16 for a in re.findall(r'\.adv_w = (\d+), \.box_w', t)][1:]   # [0] is the reserved glyph
        return {chr(int(s, 16)): a for s, a in zip(syms, adv)}

    def test_clock_fits_beside_the_date(self):
        osw = self.advances(FW / "oswald_110_clock.c")
        inter = self.advances(FW / "inter_medium_40_date.c")
        widest_clock = max(sum(osw[c] for c in f"{h}:{m:02d}") - 4 for h in range(1, 13) for m in range(60))   # -1 px tracking
        words = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT", "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                 "JUL", "AUG", "SEP", "OCT", "NOV", "DEC", "28", "30"]
        widest_date = max(sum(inter[c] for c in w) for w in words)
        rx = int(re.search(r"#define CLOCK_RX\s+(\d+)", self.hw).group(1))
        clock_left = 466 - rx - widest_clock
        self.assertGreater(clock_left, 62 + widest_date, (clock_left, 62 + widest_date))

    def test_no_pal_behind_the_face(self):
        self.assertIn("bool off = s_covered || s_rest_stage || s_face;", self.avatar)
        self.assertIn("sprites_hold(128, off);", self.avatar)
        self.assertIn("avatar_face(on);", self.hw)

    def test_minute_repaints_only_the_clock(self):
        body = self.hw[self.hw.index("static void clock_refresh"):self.hw.index("static void clock_timer_cb")]
        self.assertIn("if (force || m != s_shown_min)", body)
        self.assertNotIn("lv_obj_invalidate", body)

    def test_backdrop_made_once_not_live(self):
        self.assertIn("backdrop_request(pal)", self.hw)
        self.assertIn("strcmp(pal ? pal : \"\", s_bd_pal)", self.hw)   # again only for another pal
        self.assertIn("lv_snapshot_take(o, LV_COLOR_FORMAT_ARGB8888)", self.hw)   # cards pictured once

    def test_badge_not_on_the_face_and_taps_open(self):
        self.assertIn("|| home_watch_shown() || vface);", self.watch)
        self.assertIn("watch_open_alert_id(c->id);", self.hw)
        self.assertIn("nav_open_music();", self.hw)


if __name__ == "__main__":
    unittest.main()
