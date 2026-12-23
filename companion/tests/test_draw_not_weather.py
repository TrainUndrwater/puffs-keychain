"""Asking for a picture is only a drawing (owner, 22 Dec 10:22 AM: "draw me a picture of the weather" gave the
weather and the drawing). "What's the weather?" still gets the card; a draw ask gets no card, no today's line and
no weather room, on the push-to-talk path and in a call."""
import sys
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_live  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_tools  # noqa: E402

DRAWS = ("Draw me a picture of the weather", "draw me a picture of the weather.", "sketch the rain",
         "paint me a sunny day", "Can you make an image of the snow?", "illustrate a storm", "doodle the forecast")
WEATHER = ("What's the weather?", "Tell me the weather", "what is the weather", "Is it going to rain today?")


class Words(unittest.TestCase):
    def test_draw_asks_are_drawings(self):
        for q in DRAWS:
            self.assertTrue(puffs_bridge.draw_intent(q), q)
            self.assertFalse(puffs_bridge.weather_ask(q), q)      # no card, no "S" line after the answer
            self.assertFalse(puffs_bridge.weather_plain(q), q)    # and Claude still answers, so the drawing happens

    def test_weather_asks_are_weather(self):
        for q in WEATHER:
            self.assertFalse(puffs_bridge.draw_intent(q), q)
            self.assertTrue(puffs_bridge.weather_ask(q), q)
        self.assertTrue(puffs_bridge.weather_plain("What's the weather?"))

    def test_not_fooled(self):
        for q in ("open the top drawer", "it's a withdrawal", "the painter came", "", None):
            self.assertFalse(puffs_bridge.draw_intent(q), q)

    def test_both_talk_path_checks_go_through_weather_ask(self):
        src = (Path(puffs_bridge.__file__)).read_text()
        self.assertEqual(src.count("weather_ask(question)"), 2)
        self.assertIn("or draw_intent(question)", src)


class InACall(unittest.TestCase):
    def test_no_card_for_a_drawing(self):
        shown, sky = [], types.SimpleNamespace(for_place=lambda q: None, for_question=lambda: {"city": "Home"},
                                               for_claude=lambda: "home weather")
        w = mem.Weather(sky, puffs_bridge.weather_ask, shown.append)
        look = w.lookup(lambda talk: (w.facts(), 0.0))
        look("Person: Draw me a picture of the weather\nPuffs: One sec")
        self.assertEqual(shown, [])
        look("Person: What's the weather?\nPuffs: One sec")
        self.assertEqual(shown, [{"city": "Home"}])

    def test_the_words_the_models_read(self):
        d = puffs_tools.DRAW_DESCRIPTION
        for w in ("draw", "sketch", "paint", "picture", "the weather included", "no weather report"):
            self.assertIn(w, d)
        draw = next(t for t in puffs_tools.TOOL_DEFS if t["name"] == "draw")
        self.assertEqual(draw["description"], d)
        self.assertIn("the weather included, is only a drawing: call draw and don't report the weather", puffs_live.LOOKUP)


if __name__ == "__main__":
    unittest.main()
