"""Bridge log lines carry the date (26 Dec: an undated [HH:MM:SS] line from an earlier night was read as tonight's)."""
import re
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_sync  # noqa: E402

DATED = re.compile(r"^\[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\] ")


class Dated(unittest.TestCase):
    def test_sync_log_line_dated(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "bridge.log"
            with mock.patch.object(puffs_sync, "LOG_FILE", f), mock.patch("builtins.print"):
                puffs_sync.log("probe line")
            self.assertRegex(f.read_text().splitlines()[-1], DATED)

    def test_launch_log_line_dated(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_launch.py").read_text()
        self.assertIn('f"[{dt.datetime.now():%Y-%m-%d %H:%M:%S}] launch: {msg}"', src)


if __name__ == "__main__":
    unittest.main()
