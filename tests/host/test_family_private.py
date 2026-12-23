"""Family pictures stay off git (owner, 21 Dec 2:38 PM): ignored, and check_secrets blocks them if ever staged."""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_secrets  # noqa: E402


class FamilyPrivate(unittest.TestCase):
    def test_ignored(self):
        for p in ("avatar/family-adventure-v2/hero.png", "avatar/family-x/frames/0000.png", "avatar/Puffs-family-x.zip"):
            r = subprocess.run(["git", "-C", str(ROOT), "check-ignore", "-q", "--no-index", p])
            self.assertEqual(r.returncode, 0, p)

    def test_checker_blocks_them(self):
        self.assertTrue(check_secrets.is_private_avatar("avatar/family-adventure-v2/hero.png"))
        self.assertTrue(check_secrets.is_private_avatar("avatar/Puffs-family-home-loop-v1.zip"))
        self.assertFalse(check_secrets.is_private_avatar("avatar/characters.html"))
        self.assertIn('git("ls-files", "--cached", "--", "avatar")', (ROOT / "tools/check_secrets.py").read_text())

    def test_none_tracked(self):
        tracked = subprocess.run(["git", "-C", str(ROOT), "ls-files", "avatar"], capture_output=True, text=True).stdout
        self.assertEqual([p for p in tracked.split() if check_secrets.is_private_avatar(p)], [])


if __name__ == "__main__":
    unittest.main()
