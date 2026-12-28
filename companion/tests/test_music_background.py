"""Music asked for in a call outlives it (27 Dec: closing Messages seemed to cancel it; it ran). Only
"never mind" (action cancel) or pause lets go of what waits on the keychain; hanging up never does. Made-up rooms,
no speakers."""
import json
import sys
import types
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_live_memory as mem  # noqa: E402
import puffs_tools  # noqa: E402


class Cancel(unittest.TestCase):
    ASK = {"action": "play_recent", "query": "made-up harbor band", "room": "Attic"}

    def setUp(self):
        self.ran, self.told = [], []
        self.tools = types.SimpleNamespace(run=lambda n, a: (self.ran.append((n, a)), ("Mac.", False))[1], music_card=None,
                                           ACTION_TOOLS=(), definitions=lambda: [{"name": "music", "description": "old"}])
        self.f = mem.Finder()
        self.f.on = True

        def tell(**k):
            self.told.append(k)
            if k["find"]["id"]:
                self.f.answer(json.dumps({"id": k["find"]["id"], "text": "Not playing yet. You can hang up now."}).encode())
        self.t = mem.CallTools(self.tools, mem.About({}, ""), {}, tell, finder=self.f)

    def test_never_mind_lets_go_of_the_waiting_one(self):
        self.t.run("music", self.ASK)
        out, bad = self.t.run("music", {"action": "cancel"})
        self.assertFalse(bad)
        self.assertIn("won't start", out)
        self.assertEqual([k["find"]["query"] for k in self.told], ["the playlist made-up harbor band", ""])   # "" = the keychain drops it
        self.assertEqual(self.ran, [])            # nothing else is touched: no pause on the speakers

    def test_never_mind_with_nothing_waiting_changes_nothing(self):
        out, _ = self.t.run("music", {"action": "cancel"})
        self.assertIn("Nothing was waiting", out)
        self.assertEqual((self.told, self.ran), ([], []))

    def test_only_words_cancel_it(self):
        """Nothing in the call's end or Messages closing reaches Finder.drop: the only callers are cancel and pause."""
        src = (Path(mem.__file__)).read_text()
        self.assertEqual(src.count("self._find.drop("), 2)
        self.assertIn("never calls this", src)

    def test_the_tools_offer_cancel(self):
        d = next(d for d in puffs_tools.TOOL_DEFS if d["name"] == "music")
        self.assertIn("cancel", d["input_schema"]["properties"]["action"]["enum"])
        self.assertIn("never mind", self.t.ANY_MUSIC)
        self.assertIn("leave Messages", self.t.ANY_MUSIC)

    def test_talk_button_cancel_is_harmless(self):
        t = puffs_tools.Tools.__new__(puffs_tools.Tools) if hasattr(puffs_tools, "Tools") else None
        if t is None:
            self.skipTest("no Tools class")
        t.sonos = object()                        # never asked: cancel touches no speaker
        self.assertIn("Nothing was waiting", t.t_music("cancel"))


if __name__ == "__main__":
    unittest.main()
