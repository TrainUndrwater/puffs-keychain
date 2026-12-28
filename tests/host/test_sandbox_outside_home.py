"""26 Dec: bridge.sb never lets the bridge write where unsandboxed code loads from (Homebrew's Python, git, gh,
/Applications...), the daily jobs run in the launcher from a job name only, and the backup settings live outside
~/.config/puffs. Presence checks; companion/tests and tests/host/test_private_backup.py test the behaviour."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


class OutsideHome(unittest.TestCase):
    def test_profile_denies_code_places(self):
        sb = (ROOT / "companion" / "bridge.sb").read_text()
        tail = sb.split("(deny file-write* file-link", 1)[1]
        for place in ("/opt", "/usr/local", "/Applications", "/Library", "/private/etc"):
            self.assertIn(f'(subpath "{place}")', tail.split("\n\n", 1)[0])
        self.assertNotIn("(allow file-write", tail)

    def test_daily_jobs_through_the_launcher(self):
        launch = (ROOT / "companion" / "puffs_launch.py").read_text()
        self.assertIn('if op == "daily":', launch)
        self.assertIn("self.jobs.claim(", launch)
        self.assertIn('ln.ask({"op": "daily", "name": name}, [w])', (ROOT / "companion" / "puffs_helpers.py").read_text())

    def test_backup_settings_moved(self):
        src = (ROOT / "tools" / "private_backup.py").read_text()
        self.assertIn('"~/Library/Application Support/Puffs/backup"', src)
        self.assertIn("os.O_NOFOLLOW", src)


if __name__ == "__main__":
    unittest.main()
