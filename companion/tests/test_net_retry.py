"""One retry for the forecast and for Gmail's IMAP connect (owner, 11 Dec: Open-Meteo
handshake timeouts, Gmail TimeoutError); the last weather card stays if both fail."""
import sys, unittest
from pathlib import Path
from unittest import mock
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_bridge, puffs_mail


class Retries(unittest.TestCase):
    def test_forecast_retries_once(self):
        w = puffs_bridge.Weather.__new__(puffs_bridge.Weather)
        w.cfg, w.failed, w.checked, w.card, w.current = {}, False, 0, {"temp": 40}, None
        import threading; w._lock = threading.Lock()
        calls = []
        def fetch():
            calls.append(1)
            raise TimeoutError("handshake")
        with mock.patch.object(w, "open_meteo", lambda: True), \
             mock.patch.object(puffs_bridge.puffs_forecast, "fetch_raw", fetch), \
             mock.patch.object(puffs_bridge.time, "sleep", lambda s: None), \
             mock.patch.object(puffs_bridge, "log", lambda *a: None):
            self.assertIsNone(w.refresh())
        self.assertEqual(len(calls), 2)
        self.assertEqual(w.card, {"temp": 40})   # the last card stays

    def test_imap_connect_retries_once(self):
        src = Path(puffs_mail.__file__).read_text()
        self.assertRegex(src, r"except OSError:[^\n]*\n\s+time\.sleep\(2\)\n\s+c = imaplib\.IMAP4_SSL")


if __name__ == "__main__":
    unittest.main()
