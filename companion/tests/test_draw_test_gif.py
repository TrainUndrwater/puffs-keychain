"""The animated drawings' test GIF (23 Dec): the bridge hands a sample GIF to the keychain in 48 KB pieces when its screen
test asks (/draw/test?part=N), and nothing when there's none, so the real path is tried with no paid request."""
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import puffs_bridge  # noqa: E402
import puffs_shot  # noqa: E402


class Pieces(unittest.TestCase):
    def test_pieces_then_short_then_gone(self):
        with tempfile.TemporaryDirectory() as t:
            p = pathlib.Path(t) / "draw-test.gif"
            self.assertEqual(puffs_bridge.draw_test_piece({"part": ["0"]}, p), (404, b""))   # none left there
            data = b"GIF89a" + bytes(range(256)) * 400   # ~100 KB: two whole pieces and a short one
            p.write_bytes(data)
            got, part = b"", 0
            while True:
                code, b = puffs_bridge.draw_test_piece({"part": [str(part)]}, p)
                self.assertEqual(code, 200)
                got += b
                part += 1
                if len(b) < puffs_bridge.DRAW_TEST_PIECE:
                    break
            self.assertEqual(got, data)
            self.assertEqual(part, 3)
            self.assertEqual(puffs_bridge.draw_test_piece({"part": ["x"]}, p)[0], 400)
            self.assertEqual(puffs_bridge.draw_test_piece({"part": ["64"]}, p)[0], 404)
            self.assertEqual(puffs_bridge.draw_test_piece({"part": ["-1"]}, p)[0], 404)

    def test_in_the_sandbox_and_not_away(self):
        self.assertEqual(puffs_bridge.DRAW_TEST_GIF, pathlib.Path("~/.cache/puffs/draw-test.gif").expanduser())
        import puffs_away
        self.assertFalse(puffs_away.away_allowed("GET", "/draw/test?part=0"))   # home only

    def test_drawtest_shot_waits_longer(self):
        self.assertIn("drawtest", puffs_shot.SCREENS)
        from unittest import mock
        self.enterContext(mock.patch.object(puffs_shot, "quiet_hours", lambda *a: False))   # not the clock: failed after 9:30 PM
        puffs_shot.arm("drawtest")
        self.assertEqual(puffs_shot._want["life"], puffs_shot.WANT_DRAWTEST_S)
        puffs_shot.arm("home")
        self.assertEqual(puffs_shot._want["life"], puffs_shot.WANT_S)
        puffs_shot._want.clear()


if __name__ == "__main__":
    unittest.main()
