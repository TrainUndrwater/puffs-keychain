"""A talk that began over a drawing (firmware gallery_talk.c), through the Mac: the call is told which one, "change" goes to
the keychain whole, one ask is one change, and it costs what OpenAI says it did. No network, no key, no mail."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import puffs_bridge  # noqa: E402
import puffs_live_memory as mem  # noqa: E402
import puffs_tools  # noqa: E402
import test_live_link as tl  # noqa: E402


class Offer(unittest.TestCase):
    def test_the_line_is_read_and_taken_out(self):
        offer, d = mem.drawing_of("v=0\r\na=x-puffs-drawing:moving A%20fox%2C%20%22red%22%0Ahat\r\nm=audio\r\n")
        self.assertEqual((offer, d), ("v=0\r\nm=audio\r\n", (True, "A fox,  red  hat")))   # (no quote or line break gets through)
        self.assertEqual(mem.drawing_of("v=0\r\n"), ("v=0\r\n", None))
        self.assertIsNone(mem.drawing_of("a=x-puffs-drawing:odd x\r\n")[1])
        self.assertEqual(mem.drawing_of("a=x-puffs-drawing:still " + "y" * 900)[1], (False, "y" * mem.DRAWING_NAME_MAX))


class Changes(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.tools, self.told = puffs_tools.Tools({"vault": t.name, "folder": ""}, lambda what, result: None), []
        self.c = mem.CallTools(self.tools, mem.About({}, ""), {}, lambda **k: self.told.append(k))
        self.c.drawing = True

    def ask(self, change, n, subject="a dragon"):
        self.c.said = (n, "their words")
        return self.c.run("draw", {"subject": subject, "change": change})

    def drawn(self):
        return [k["change"] for k in self.told if k.get("draw") and "change" in k]

    def test_each_change_goes_through_within_the_three_minutes(self):
        for i, c in enumerate(("give it a hat", "a red cape", "give it a hat"), 1):   # the last one asked for again, later
            self.assertEqual(self.ask(c, i), (puffs_tools.DRAW_CHANGE_SAID, False))
        self.assertEqual(self.drawn(), ["give it a hat", "a red cape", "give it a hat"])
        self.assertEqual(mem.drawing_line(self.c.asked), "gtalk mac: c3 e0/0/0/0")

    def test_the_same_one_twice_for_one_ask_is_one(self):
        self.ask("give it a hat", 1)
        self.ask("Give it  a hat", 1)
        self.assertEqual(self.drawn(), ["give it a hat"])

    def test_in_any_other_talk_it_is_a_new_drawing(self):
        self.c.drawing = False
        self.ask("give it a hat", 1)
        self.assertTrue([k for k in self.told if k.get("draw")])
        self.assertEqual(self.drawn(), [])

    def test_emails_are_counted_by_how_they_went(self):
        said = iter(["Sent to them.", "There was no yes, so it was saved as a draft."])
        self.tools.run = lambda name, args: (next(said), False)
        for _ in range(2):
            self.c.run("email_picture", {"to": "someone"})
        self.assertEqual(mem.drawing_line(self.c.asked), "gtalk mac: c0 e2/1/1/0")


class Link(tl.LinkTest):
    """The keychain's call, end to end over the sealed link (test_live_link.py's stand-in for the voice)."""
    def test_the_call_hears_which_drawing_and_openai_never_sees_the_line(self):
        heard = []
        tl.Talker.over_drawing = lambda s, moving, name: heard.append((moving, name, s.offer))
        self.addCleanup(lambda: delattr(tl.Talker, "over_drawing"))
        _, got, _, _ = self.call(offer=b"v=0 offer\r\na=x-puffs-drawing:still A%20dragon\r\n")
        tl.until(lambda: got)
        self.assertEqual(heard, [(False, "A dragon", None)])              # before the voice starts
        self.assertEqual(tl.Talker.made[0].offer, "v=0 offer\r\n")

    def test_a_change_reaches_the_keychain_and_one_asked_at_the_end_is_kept(self):
        self.link.drew = lambda *a: None
        _, got, done, _ = self.call()
        tl.until(lambda: got)
        t = tl.Talker.made[0]
        t.s("looking", draw="a dragon", change="give it a hat")
        tl.until(lambda: any(b'"change": "give it a hat"' in b for _, b in got))
        t.stop()
        self.assertTrue(done.wait(5))
        tl.until(lambda: self.link.now is None)
        t.s("looking", draw="a dragon", change="a red cape")
        self.assertEqual(self.link.pending_draw[4], "a red cape")
        self.assertEqual(self.link.status_draw()["change"], "a red cape")


for _n in [n for n in dir(tl.LinkTest) if n.startswith("test_")]:   # its own run in test_live_link.py
    setattr(Link, _n, None)


class Paid(unittest.TestCase):
    def test_openais_own_count_once(self):
        a = '2026-12-29 18:00:00 +90s drawing paid: still change, text 100 image 1000 out 824\n'
        self.assertAlmostEqual(puffs_bridge.drawing_usd(a), 100 * 5e-6 + 1000 * 8e-6 + 824 * 30e-6)
        self.assertEqual(puffs_bridge.drawing_usd(a), 0)
        self.assertEqual(puffs_bridge.drawing_usd('2026-12-29 18:00:09 +99s drawing paid: moving change, not read\n'), puffs_bridge.DRAW_USD_CHANGE)

    def test_a_change_is_not_counted_twice_and_practice_never(self):
        for w in ("(changed)", "(changed, animated)", "(practice)"):
            self.assertEqual(puffs_bridge.drawing_usd(f'2026-12-29 18:00:00 +90s drawing {w} "a dragon": drawn, 200 in 31000 ms, 1 try, 90 KB\n'), 0, w)


if __name__ == "__main__":
    unittest.main()
