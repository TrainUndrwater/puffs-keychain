"""A kid's "what's your favorite weather?" gets the pal's answer, not the forecast card
(owner, 11 Dec 6:42); real weather questions still get the card."""
import sys, unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from puffs_bridge import weather_ask


class WeatherChitChat(unittest.TestCase):
    def test_opinions_are_not_forecasts(self):
        for q in ("What's your favorite weather?", "what's your favourite weather", "Do you like snow?",
                  "do you love the rain", "Would you rather have snow or sun?", "Is rain fun?",
                  "what kind of weather do you like", "I like playing in the rain, do you?"):
            self.assertFalse(weather_ask(q), q)

    def test_real_weather_still_gets_the_card(self):
        for q in ("Is it raining?", "What's the weather today?", "Will it snow tomorrow?",
                  "Do I need a jacket?", "How cold is it outside?", "weather in Leavenworth",
                  "Is it going to rain this weekend?", "what's the forecast", "Do you like the weather today?"):
            self.assertTrue(weather_ask(q), q)

    def test_not_weather_at_all(self):
        self.assertFalse(weather_ask("What's your favorite color?"))

    def test_bridge_uses_it(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertNotIn("WEATHER_WORDS.search(question)", src)
        self.assertEqual(src.count("weather_ask(question)"), 2)


if __name__ == "__main__":
    unittest.main()
