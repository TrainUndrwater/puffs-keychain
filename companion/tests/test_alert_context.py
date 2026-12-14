"""Ask under an alert (owner, 11 Dec 9:36): "who is Sam and what is the spring meetup?"
got "I'm not sure". A spoken question asked with Ask carries the alert's id, and the
bridge hands the brain that alert's own words and details."""
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_watch  # noqa: E402


class AlertContextTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        p = mock.patch.object(puffs_watch, "STATE_PATH", Path(self.tmp.name) / "watch.json")
        p.start()
        self.addCleanup(p.stop)
        self.addCleanup(self.tmp.cleanup)
        self.w = puffs_watch.Watcher({})
        self.w.state["items"] = [{"id": "m1", "key": "k", "source": "Mail", "title": "Spring meetup",
                                  "question": "Sam asked about the spring meetup. Want me to draft a reply?",
                                  "to_name": "Sam Rivera", "to_addr": "sam@example.com",  # puffs-allow-secret
                                  "subject": "Meetup", "context": "The spring meetup moved to the park pavilion.",
                                  "ts": time.time()}]

    def test_about_alert_has_its_details(self):
        t = self.w.about_alert("m1")
        self.assertIn("Sam asked about the spring meetup", t)
        self.assertIn("park pavilion", t)
        self.assertIn("Sam Rivera", t)
        self.assertEqual(self.w.about_alert("gone"), "")

    def test_bridge_wires_it(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn('self._answer(body, about=self.headers.get("X-Puffs-Alert", "")[:24])', src)
        self.assertIn('said = f"{question} {watcher.about_alert(about)}"', src)


if __name__ == "__main__":
    unittest.main()
