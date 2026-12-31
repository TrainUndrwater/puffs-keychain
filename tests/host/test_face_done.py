"""28 Dec: Fishy Otter was drawn at 82 % and ~11 fps because the bridge cut the face settings at 2000 bytes, and nothing
said so. Comments stay on the Mac, too long is an error and never a
cut, and a new face isn't done until Puffs' log shows its own size and speed."""
import pathlib, sys, tempfile, unittest
from unittest import mock

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "companion")]
import puffs_add_face as paf
import puffs_faces as F

T = "2026-12-28 07:%02d:%02d +1s "


def loop(name, ms, target, n, late, at):
    return (T % at + f"pal: {name} idle loop {ms} ms (target {target}), {n} frames, card read 8 ms a frame\n"
            + T % at + f"pal: ms avg/max read 1/2 unpack 7/10 box 0/0 draw 30/46 glass 30/46; {late} late, gap 80\n")


def placed(name, scale, how, at=(30, 0)):
    return T % at + f"face {name}: art 361x327 in its 456x380 frame, shown at {scale}% from y 142{how}\n"


SET = ", profile: width=361 bottom=465"
GOOD = (placed("fishy-otter", 100, SET) + loop("fishy-otter", 9900, 7667, 115, 40, (30, 10))
        + loop("fishy-otter", 7667, 7667, 115, 0, (30, 18)) + loop("fishy-otter", 7690, 7667, 115, 1, (30, 26)))


class Settings(unittest.TestCase):
    def file(self, text):
        p = pathlib.Path(tempfile.mkdtemp()) / "face-profiles.txt"
        p.write_text(text)
        return p

    def test_long_comments_never_cost_a_face_its_line(self):
        """That morning's file: 2.3 KB with its comments, the last faces past byte 2000."""
        p = self.file("# head\n\n" + "".join(f"face{i} width=300 bottom=466   # {'why ' * 40}\n" for i in range(18))
                      + "fishy-otter width=361 bottom=465 start=1   # last\n")
        self.assertGreater(p.read_text().index("fishy-otter"), 2000)
        stamp, data, err = F.to_send(p)
        self.assertEqual((err, len(stamp)), ("", 12))
        self.assertTrue(F.has_line(data, "fishy-otter"))
        self.assertNotIn(b"#", data)
        self.assertEqual(paf.reaches(p, "fishy-otter"), "")

    def test_too_long_is_an_error_and_nothing_is_cut(self):
        p = self.file("".join(f"face{i} width=300 bottom=466 dx=1\n" for i in range(80)))
        stamp, data, err = F.to_send(p)
        self.assertEqual((stamp, data), ("", b""))
        self.assertIn("NOT sent", err)
        self.assertIn("NOT sent", paf.reaches(p, "face1"))
        self.assertIn("no line", paf.reaches(self.file("pip width=3\n"), "pi"))
        self.assertEqual(F.to_send(p.parent / "none.txt"), ("", b"", ""))

    def test_the_tool_stops_before_an_upload_that_would_lose_its_line(self):
        s = (ROOT / "tools" / "puffs_add_face.py").read_text()
        self.assertLess(s.index("reaches(a.profiles_file"), s.index('"tools" / "puffs_upload_pals.py"), "--src"'))
        self.assertIn("return up.returncode or check_drawn(a.name, since)", s)

    def test_bridge_uses_it(self):
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        i = b.index("def face_profiles(")
        self.assertIn("puffs_faces.to_send(path)", b[i:i + 700])
        self.assertIn('log("ERROR " + err)', b[i:i + 700])
        self.assertNotIn("[:2000]", b[i:i + 700])


class Drawn(unittest.TestCase):
    def test_its_own_size_and_speed(self):
        r = F.drawn(GOOD, "fishy-otter")
        self.assertIs(r["ok"], True, r)
        self.assertEqual([x["late"] for x in r["loops"]], [40, 0, 1])   # the slow first loop is kept, not judged

    def test_automatic_or_scaled_fails(self):
        self.assertIn("NO settings", F.drawn(GOOD.replace(SET, " (automatic)"), "fishy-otter")["why"])
        self.assertIs(F.drawn(placed("dog", 114, SET), "dog")["ok"], False)

    def test_slow_fails_at_the_arts_own_speed(self):
        slow = placed("a", 100, SET) + "".join(loop("a", 9732, 7667, 115, 74, (31, i)) for i in range(3))
        self.assertIn("TOO SLOW", F.drawn(slow, "a")["why"])
        dog = placed("dog", 100, SET) + "".join(loop("dog", 2600, 2600, 36, 0, (31, i)) for i in range(3))
        self.assertIs(F.drawn(dog, "dog")["ok"], True)   # made for 13.8 fps

    def test_not_enough_is_not_a_pass(self):
        self.assertIsNone(F.drawn(placed("a", 100, SET) + loop("a", 7667, 7667, 115, 0, (31, 0)), "a")["ok"])
        self.assertIsNone(F.drawn(GOOD, "fishy-otter", "2026-12-28 08:00:00")["ok"])   # only what came after the upload
        self.assertIsNone(F.drawn(GOOD, "fishy")["ok"])                                # another face's lines

    def test_after_an_upload(self):
        log = pathlib.Path(tempfile.mkdtemp()) / "log"
        sent = []
        ask = lambda c: sent.append(c) or 0
        with mock.patch("builtins.print"):
            log.write_text(GOOD)
            self.assertEqual(paf.check_drawn("fishy-otter", "", 0, log, ask), 0)
            self.assertEqual(sent, ["awake", "home", "face fishy-otter"])   # shown, never saved
            log.write_text(GOOD.replace("100%", "82%"))
            self.assertEqual(paf.check_drawn("fishy-otter", "", 0, log, ask), 1)
            self.assertEqual(paf.check_drawn("fishy-otter", "", 0, log, lambda c: 3), 2)   # in use: not done


if __name__ == "__main__":
    unittest.main()
