"""Weather for a town named in the question (owner, 11 Dec 7:38: "weather in
<town>, <state>" showed the home card, then Claude timed out looking it up)."""
import io
import json
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_forecast  # noqa: E402
import puffs_bridge  # noqa: E402

GEO = {"results": [
    {"name": "Springfield", "latitude": 39.8, "longitude": -89.64, "timezone": "America/Chicago", "admin1": "Illinois", "country": "United States", "country_code": "US"},
    {"name": "Springfield", "latitude": 37.21, "longitude": -93.29, "timezone": "America/Chicago", "admin1": "Missouri", "country": "United States", "country_code": "US"},
]}
HOURS = [f"2026-12-10T{h:02d}:00" for h in range(24)] + [f"2026-12-11T{h:02d}:00" for h in range(24)]
FORECAST = {
    "current": {"time": "2026-12-10T07:30", "temperature_2m": 33.0, "weather_code": 71},
    "hourly": {"time": HOURS, "temperature_2m": [30] * 48, "weather_code": [71] * 48, "precipitation_probability": [80] * 48},
    "daily": {"time": ["2026-12-10", "2026-12-11", "2026-12-12", "2026-12-13", "2026-12-14", "2026-12-15"],
              "temperature_2m_max": [35] * 6, "temperature_2m_min": [25] * 6, "weather_code": [71] * 6},
}


def fake_urlopen(req, timeout=0):
    url = req.full_url
    if "geocoding" in url:
        body = GEO if "Springfield" in url else {}
    else:
        body = FORECAST
    return io.BytesIO(json.dumps(body).encode())


class PlaceInTest(unittest.TestCase):
    def test_named_places(self):
        self.assertEqual(puffs_forecast.place_in("What is the weather in Springfield, Missouri?"), ("Springfield", "Missouri"))
        self.assertEqual(puffs_forecast.place_in("weather in Springfield Missouri"), ("Springfield", "Missouri"))
        self.assertEqual(puffs_forecast.place_in("forecast for Paris"), ("Paris", ""))
        self.assertEqual(puffs_forecast.place_in("weather in Salt Lake City"), ("Salt Lake City", ""))

    def test_no_place(self):
        for q in ("what's the weather", "is it going to rain tomorrow", "weather for today", "weather in the morning"):
            self.assertIsNone(puffs_forecast.place_in(q), q)


class GeocodeTest(unittest.TestCase):
    def test_region_picks_the_right_town(self):
        with mock.patch.object(puffs_forecast.urllib.request, "urlopen", fake_urlopen):
            loc = puffs_forecast.geocode("Springfield", "Missouri")
        self.assertEqual((loc["lat"], loc["lon"]), (37.21, -93.29))
        with mock.patch.object(puffs_forecast.urllib.request, "urlopen", fake_urlopen):
            self.assertEqual(puffs_forecast.geocode("Springfield")["lat"], 39.8)

    def test_unknown_town(self):
        with mock.patch.object(puffs_forecast.urllib.request, "urlopen", fake_urlopen):
            self.assertIsNone(puffs_forecast.geocode("Nowhereville"))


class ForPlaceTest(unittest.TestCase):
    def setUp(self):
        self.w = puffs_bridge.Weather({})
        p = mock.patch.object(puffs_forecast, "location",
                              lambda: {"city": "Hometown", "lat": 1.0, "lon": 2.0, "timezone": "America/Chicago"})
        p.start()
        self.addCleanup(p.stop)

    def test_named_town_gets_its_own_card(self):
        with mock.patch.object(puffs_forecast.urllib.request, "urlopen", fake_urlopen):
            got = self.w.for_place("What's the weather in Springfield, Missouri?")
        self.assertEqual(got["card"]["city"], "Springfield")
        self.assertEqual(got["card"]["temp"], 33)
        self.assertIn("Springfield", got["claude"])   # Claude gets the numbers: no slow lookup

    def test_home_or_no_place_uses_home(self):
        with mock.patch.object(puffs_forecast.urllib.request, "urlopen", fake_urlopen):
            self.assertIsNone(self.w.for_place("what's the weather"))
            self.assertIsNone(self.w.for_place("weather in Hometown"))
            self.assertIsNone(self.w.for_place("weather in Nowhereville"))


class BridgeWiringTest(unittest.TestCase):
    def test_answer_uses_the_place(self):
        src = Path(puffs_bridge.__file__).read_text()
        self.assertIn("weather.for_place(question)", src)
        self.assertIn("Weather there from Open-Meteo", src)


if __name__ == "__main__":
    unittest.main()
