"""No weather rooms (owner, 22 Dec 12:00 PM: "drop the weather stuff from messages altogether ... the new backgrounds
the animated weather it's just too much ... the current weather card we have is good enough"). The sky pictures behind
Messages (room.c, its kept 106 KB PSRAM picture, the JPEGs in flash) and the drifting fog (room_fog.c, its timer and
"fog:" log line) are gone. The weather card stays as it was, and so do a weather turn's rules: no text bubble, the
300 ms word hold, a drawing ask never a weather ask (weather_turn_logic.c, run here compiled)."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


def tracked():
    return subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()


class NoRoomOrFogLeft(unittest.TestCase):
    def test_files_gone(self):
        for f in ("room.c", "room.h", "room_logic.c", "room_logic.h", "room_assets.c", "room_fog.c", "room_fog.h",
                  "room_fog_assets.c", "rooms"):
            self.assertFalse((FW / f).exists(), f)
        for f in ("make_fog.py", "make_rooms.py"):
            self.assertFalse((ROOT / "tools" / f).exists(), f)
        self.assertFalse(any(p.startswith("firmware/main/rooms/") for p in tracked()))

    def test_not_built(self):
        cm = read("CMakeLists.txt")
        self.assertNotRegex(cm, r'"room[^"]*\.c"')
        self.assertIn('"weather_turn_logic.c"', cm)
        self.assertNotIn(".jpg", cm)   # no sky JPEGs embedded

    def test_no_room_or_fog_code_in_the_firmware(self):
        bad = re.compile(r'room_logic|room_fog|ROOM_FOG|"room\.h"|room_chat_tick|room_want|room_create|room_tick|'
                         r'room_showing|s_room_(?:box|cur|glass|dot|aside|rows|who)|ROOM_PX|room_assets|room_weather_ask|ROOM_WEATHER_WORDS|row_set_room|'
                         r'room_for_card|chat_glass|s_tail_glass|"fog:')
        for f in sorted(FW.glob("*.[ch]")):
            m = bad.search(f.read_text(errors="ignore"))
            self.assertIsNone(m, f"{f.name}: {m and m.group(0)}")

    def test_nav_has_no_room_calls(self):
        n = read("nav.c")
        self.assertNotIn("the Room (weather only)", n)
        self.assertNotIn("room_back_now", n)
        self.assertNotIn("room_tap_cb", n)
        self.assertNotIn("room_slide", n)


class WeatherCardStays(unittest.TestCase):
    W, H, N = read("weather_card.c"), read("weather_card.h"), read("nav.c")

    def test_frosted_bubble_as_it_was(self):
        self.assertIn("#define WEATHER_CARD_TINT   0x1C1C1E", self.H)
        self.assertIn("#define WEATHER_CARD_TINT_A 165", self.H)
        self.assertIn("#define OPA_RIM     77", self.W)   # the 30% rim
        self.assertIn("#define CARD_W      MEDIA_BUBBLE_W   // 366", self.W)
        c = body(self.W, "lv_obj_t *weather_card_create(lv_obj_t *parent, const char *json, int radius)")
        self.assertIn("lv_obj_set_style_bg_opa(card, WEATHER_CARD_TINT_A, 0);", c)
        self.assertIn("lv_obj_set_style_border_opa(card, OPA_RIM, 0);", c)

    def test_its_own_icons(self):
        self.assertIn("IC_SUN, IC_MOON, IC_PARTLY", self.W)
        self.assertIn('"sun", "moon", "partly", "partly_night", "cloud", "fog"', self.W)

    def test_frosted_tail_still_made(self):
        self.assertIn("make_see_through_tail(&s_tail_frost, WEATHER_CARD_TINT, WEATHER_CARD_TINT_A);",
                      body(self.N, "static void build_chat(void)"))
        self.assertIn("s_tail_frost.data ? &s_tail_frost : NULL",
                      body(self.N, "static lv_obj_t *chat_card_create(lv_obj_t *row, const char *json)"))

    def test_reads_over_the_plain_gradient(self):   # the card's sums, over Messages' own background now
        def lin(c):
            c /= 255
            return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

        def lum(rgb): return 0.2126 * lin(rgb[0]) + 0.7152 * lin(rgb[1]) + 0.0722 * lin(rgb[2])
        def mix(fg, bg, a): return tuple(round(f * a / 255 + b * (255 - a) / 255) for f, b in zip(fg, bg))
        tint = (0x1C, 0x1C, 0x1E)
        # the gradient is the monster's purple (PUFFS_PURPLE_*, 22 Dec); 0xA6 grey: brighter than any of it
        for bg in ((0xA6, 0xA6, 0xA6), (0x78, 0x64, 0x74), (0x94, 0x7D, 0x86), (0x47, 0x3A, 0x49), (0, 0, 0)):
            card = mix(tint, bg, 165)
            words = mix((255, 255, 255), card, 199)   # the 78% secondary words
            self.assertGreaterEqual(1.05 / (lum(card) + 0.05), 7.0, bg)
            self.assertGreaterEqual((lum(words) + 0.05) / (lum(card) + 0.05), 4.5, bg)
        self.assertIn("PUFFS_PURPLE_TL", self.N)
        self.assertIn("8.4:1", self.W)


class WeatherTurnRules(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "l.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-I", str(FW),
                        str(FW / "weather_turn_logic.c"), str(FW / "draw_logic.c"), "-o", str(so)], check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.weather_turn_ask.restype = ctypes.c_bool
        cls.c.weather_turn_ask.argtypes = [ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_weather_asks(self):
        for q in ("What's the weather?", "will it be raining", "Forecast for Chicago", "do I need an umbrella"):
            self.assertTrue(self.c.weather_turn_ask(q.encode()), q)
        for q in ("Tell me a joke", "brain teaser", "", "draw me a picture of the weather"):
            self.assertFalse(self.c.weather_turn_ask(q.encode()), q)   # a drawing ask wins over the weather
        self.assertFalse(self.c.weather_turn_ask(None))

    def test_hold_and_no_bubble_in_nav(self):
        n = read("nav.c")
        self.assertIn("#define CHAT_WEATHER_HOLD_MS 300", n)
        self.assertIn("s_weather_ask = weather_turn_ask(text);", body(n, "static void you_set(const char *text)"))
        self.assertIn("if (s_turn != TURN_NONE && !music_card_json(json)) s_said_by_card = true;",
                      body(n, "void nav_chat_weather(const char *json)"))
        self.assertIn('#include "weather_turn_logic.h"', n)


if __name__ == "__main__":
    unittest.main()
