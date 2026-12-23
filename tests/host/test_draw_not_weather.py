"""Asking for a picture is only a drawing (owner, 22 Dec 10:22 AM: "draw me a picture of the weather" gave the
weather and the drawing). On Puffs: no 300 ms weather hold for a draw ask, no weather card in a call it started by
itself, and the two tools' words tell GPT which is which. The C runs here compiled."""
import ctypes
import json
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731

DRAWS = ("Draw me a picture of the weather", "sketch the rain", "paint me a sunny day", "DRAW the snow",
         "make an image of a storm", "illustrate the forecast", "a picture of rain please", "draw.")
WEATHER = ("What's the weather?", "Tell me the weather", "Is it going to rain today", "Forecast for Chicago")


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


def tool(header, name):   # a #define'd tool's JSON, as the C compiler joins it
    m = re.search(r"#define %s \\\n((?:\s*\".*\"\s*\\?\n)+)" % name, read(header))
    return json.loads("".join(json.loads(x) for x in re.findall(r'"(?:[^"\\]|\\.)*"', m.group(1))))


class Words(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "l.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-I", str(FW),
                        *(str(FW / f) for f in ("weather_turn_logic.c", "draw_logic.c")), "-o", str(so)], check=True)
        cls.c = ctypes.CDLL(str(so))
        for f in ("draw_intent", "weather_turn_ask"):
            getattr(cls.c, f).restype = ctypes.c_bool
            getattr(cls.c, f).argtypes = [ctypes.c_char_p]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_a_draw_ask_is_no_weather_ask(self):
        for q in DRAWS:
            self.assertTrue(self.c.draw_intent(q.encode()), q)
            self.assertFalse(self.c.weather_turn_ask(q.encode()), q)   # no hold, so no weather card is waited for

    def test_weather_asks_still_are(self):
        for q in WEATHER:
            self.assertFalse(self.c.draw_intent(q.encode()), q)
            self.assertTrue(self.c.weather_turn_ask(q.encode()), q)

    def test_whole_words_only(self):
        for q in ("the top drawer", "a withdrawal", "the painter", "drawn", "", "raw"):
            self.assertFalse(self.c.draw_intent(q.encode()), q)
        self.assertFalse(self.c.draw_intent(None))

    def test_one_list_each_side(self):
        self.assertEqual(read("draw_logic.c").count("DRAW_WORDS[]"), 1)
        self.assertIn("if (!you || draw_intent(you)) return false;", body(read("weather_turn_logic.c"), "bool weather_turn_ask(const char *you)"))


class InACallByItself(unittest.TestCase):
    def test_no_card_for_a_drawing(self):
        lv = read("live.c")
        self.assertIn("if (you) atomic_store(&s_draw_ask, draw_intent(s_words));", body(lv, "static void words(bool you, const char *t)"))
        show = body(lv, "void live_show_card(const char *json)")
        self.assertLess(show.index("if (atomic_load(&s_draw_ask)) return;"), show.index("heap_caps_malloc"))
        self.assertIn("atomic_store(&s_draw_ask, false);", lv)   # each call starts clear

    def test_the_tools_say_which_is_which(self):
        w = tool("live_tools_logic.h", "LT_WEATHER_JSON")["description"]
        self.assertIn("Not when they ask for a drawing, even of the weather: use draw then.", w)
        d = tool("draw_logic.h", "DRAW_TOOL_JSON")["description"]
        for word in ("draw", "sketch", "paint", "picture", "the weather included", "draw only"):
            self.assertIn(word, d)
        self.assertIn("the weather too", read("draw_logic.h"))   # DRAW_TOOL_HINT


if __name__ == "__main__":
    unittest.main()
