"""One home for everything (owner, 22 Dec 3:38 PM: hard-code it to home): weather and the place card's
drive time both start from config.json's home_coords. Placeholder address and coordinates only."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import puffs_forecast  # noqa: E402
import puffs_place  # noqa: E402

HOME = [47.1234, -122.5678]     # placeholder, nowhere in particular


class OneHome(unittest.TestCase):
    def setUp(self):
        self.d = Path(tempfile.mkdtemp())
        self.cfg = {"home_address": "1 Example Street, Sampletown", "home_coords": HOME}
        (self.d / "config.json").write_text(json.dumps(self.cfg))
        (self.d / "weather.json").write_text(json.dumps({"city": "Sampletown", "lat": 10.0, "lon": 20.0,
                                                          "timezone": "America/Los_Angeles"}))
        self.saved = puffs_forecast.CONFIG_FILE, puffs_forecast.LOCATION_FILE
        puffs_forecast.CONFIG_FILE, puffs_forecast.LOCATION_FILE = self.d / "config.json", self.d / "weather.json"

    def tearDown(self):
        puffs_forecast.CONFIG_FILE, puffs_forecast.LOCATION_FILE = self.saved

    def test_weather_uses_home_coords_rounded(self):
        loc = puffs_forecast.location()
        self.assertEqual((loc["lat"], loc["lon"]), (47.12, -122.57))
        self.assertEqual((loc["city"], loc["timezone"]), ("Sampletown", "America/Los_Angeles"))

    def test_drive_time_starts_at_the_same_home_without_geocoding(self):
        asks = []
        p = puffs_place.Places(self.cfg, log=lambda *_: None, run_app=lambda a: asks.append(a) or None,
                               cache=self.d)
        p.show({"name": "Somewhere", "address": "2 Other Road"})
        self.assertEqual((asks[0]["home_lat"], asks[0]["home_lon"]), tuple(HOME))
        self.assertNotIn("home", asks[0])
        loc = puffs_forecast.location()
        self.assertEqual((round(asks[0]["home_lat"], 2), round(asks[0]["home_lon"], 2)), (loc["lat"], loc["lon"]))

    def test_without_home_coords_weather_json_still_works(self):
        (self.d / "config.json").write_text(json.dumps({"home_coords": []}))
        loc = puffs_forecast.location()
        self.assertEqual((loc["lat"], loc["lon"]), (10.0, 20.0))

    def test_bridge_default_has_the_setting(self):
        src = (Path(__file__).resolve().parent.parent / "puffs_bridge.py").read_text()
        self.assertIn('"home_coords": []', src)


if __name__ == "__main__":
    unittest.main()
