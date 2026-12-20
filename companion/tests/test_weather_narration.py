"""Weather voice right as the card appears (owner, 19 Dec 7:58 AM PT: "weather is also slow to
respond back with voice"). The bridge log showed the card going out at once but the first audio
3.6-11.2 s after the ask: Claude's first sentence (2.5-5.5 s) and then making the voice
(1.3-3.9 s). Now today's line is built from the forecast and made in Puffs' voice ahead of time,
so it plays as the card is sent; plain asks skip Claude, other asks get Claude after the line."""
import datetime as dt
import sys
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_forecast  # noqa: E402

SRC = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
HOURS = [f"2026-12-10T{h:02d}:00" for h in range(24)] + [f"2026-12-11T{h:02d}:00" for h in range(24)]
DATA = {
    "current": {"time": "2026-12-10T07:30", "temperature_2m": 44.4, "weather_code": 61},
    "hourly": {"time": HOURS, "temperature_2m": [44] * 48, "weather_code": [61] * 48},
    "daily": {"time": ["2026-12-10", "2026-12-11", "2026-12-12", "2026-12-13", "2026-12-14"],
              "temperature_2m_max": [47, 50, 51, 49, 48], "temperature_2m_min": [39, 40, 41, 38, 37],
              "weather_code": [61, 2, 0, 71, 95]},
}


class Narration(unittest.TestCase):
    def test_line_from_forecast(self):
        w = puffs_forecast.build(DATA, "Springfield, WA", dt.datetime(2026, 12, 10, 7, 30))
        self.assertEqual(w["say"], "It's 44 and light rain in Springfield, with a high of 47 and a low of 39.")

    def test_plain_vs_more(self):
        for q in ("What's the weather today?", "what's the weather", "Weather please"):
            self.assertTrue(puffs_bridge.weather_plain(q), q)
        for q in ("What's the weather tomorrow?", "Should I bring an umbrella?", "Weather this weekend?",
                  "Will it rain later?"):
            self.assertFalse(puffs_bridge.weather_plain(q), q)

    def test_prefetch_starts_at_once(self):
        started = []

        def gen():
            started.append(time.time())
            yield "say", "hi"

        it = puffs_bridge.prefetch(gen())
        time.sleep(0.05)
        self.assertTrue(started, "the generator must start before the first read")
        self.assertEqual(list(it), [("say", "hi")])

    def test_prefetch_raises(self):
        def gen():
            raise ValueError("x")
            yield
        with self.assertRaises(ValueError):
            list(puffs_bridge.prefetch(gen()))

    def test_wired_in(self):
        self.assertIn("narr = None if place_w else weather.narration()", SRC)
        self.assertIn("self._say(narr[0], shown=narr[0], pcm=narr[1])", SRC)
        self.assertIn("parts = prefetch(parts)", SRC)
        self.assertIn("threading.Thread(target=self.premake, daemon=True).start()", SRC)


if __name__ == "__main__":
    unittest.main()
