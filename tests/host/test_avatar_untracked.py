"""avatar/ is local only: face frames, sheets and previews are never committed (26 Dec). The files tracked
before that rule stay as they are; nothing new may join them, and avatar/.gitignore keeps new ones out."""
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KNOWN = {
        "avatar/characters.html",
        "avatar/nav/1-tray-grey-card.png",
        "avatar/nav/1-tray.png",
        "avatar/nav/2-notetaker-amber-ready.png",
        "avatar/nav/2-notetaker-amber-rec.png",
        "avatar/nav/2-notetaker-ready.png",
        "avatar/nav/2-notetaker-rec.png",
        "avatar/nav/3-chat-big-bubbles.png",
        "avatar/nav/3-chat-history.png",
        "avatar/nav/4-settings.png",
        "avatar/nav/5-drag-midway.png",
        "avatar/nav/6-chat-scroll.png",
        "avatar/nav/nav-screens.png",
        "avatar/sheets/flurry-sleep8.png",
        "avatar/sheets/flurry.png",
        "avatar/sheets/juniper-sleep8.png",
        "avatar/sheets/juniper.png",
        "avatar/sheets/tansy-sleep8.png",
        "avatar/sheets/tansy.png",
    "avatar/.gitignore",
}


class AvatarLocal(unittest.TestCase):
    def test_nothing_new_tracked(self):
        out = subprocess.run(["git", "-C", str(ROOT), "ls-files", "avatar"], capture_output=True, text=True, check=True).stdout
        self.assertEqual(set(out.split()) - KNOWN, set())

    def test_new_files_ignored(self):
        r = subprocess.run(["git", "-C", str(ROOT), "check-ignore", "-q", "avatar/myface-v9/0000.png"])
        self.assertEqual(r.returncode, 0)


if __name__ == "__main__":
    unittest.main()
