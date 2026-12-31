"""Face art stays off git: ignored, and check_secrets blocks it if it's ever staged."""
import pathlib
import subprocess
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_secrets  # noqa: E402


class AvatarPrivate(unittest.TestCase):
    def test_ignored(self):
        for p in ("avatar/some-face-v2/hero.png", "avatar/some-face/frames/0000.png", "avatar/some-face.zip"):
            r = subprocess.run(["git", "-C", str(ROOT), "check-ignore", "-q", "--no-index", p])
            self.assertEqual(r.returncode, 0, p)

    def test_checker_blocks_it(self):
        self.assertTrue(check_secrets.is_private_avatar("avatar/some-face-v2/hero.png"))
        self.assertTrue(check_secrets.is_private_avatar("avatar/some-face.zip"))
        self.assertFalse(check_secrets.is_private_avatar("avatar/.gitignore"))
        self.assertFalse(check_secrets.is_private_avatar("docs/guide.html"))
        self.assertIn('git("ls-files", "--cached", "--", "avatar")', (ROOT / "tools/check_secrets.py").read_text())

    def test_none_tracked(self):
        tracked = subprocess.run(["git", "-C", str(ROOT), "ls-files", "avatar"], capture_output=True, text=True).stdout
        self.assertEqual([p for p in tracked.split() if check_secrets.is_private_avatar(p)], [])


if __name__ == "__main__":
    unittest.main()
