"""30 Dec 7:09 AM: a silent speaker was asked for the same list four times, 10 s each, long after Puffs had given up. No answer is no
refusal: the first silence ends it. A refusal still tries the other forms. Made-up speaker, nothing is sent."""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_sonos as S  # noqa: E402

URI = "x-rincon-cpcontainer:1006206cplaylist%3apl.made-up?sid=204&flags=8300&sn=2"


class Replay(unittest.TestCase):
    def play(self, says):
        asked = []

        def avt(z, action, args=None):
            asked.append(action)
            if action == "AddURIToQueue":
                raise S.SonosError(says)
            return {}
        me = SimpleNamespace(current=lambda z: z, coordinator=lambda z: z, log=lambda m: None, accounts={}, _avt=avt, favorite_like=lambda e: None, later=lambda *a: None)
        with self.assertRaises(S.SonosError):
            S.Sonos._play_entry(me, {"uri": URI, "meta": "", "title": "t", "tracks": [("a", "b")]}, {"name": "Den", "uuid": "L"})
        return asked

    def test_silent_is_asked_once(self):
        self.assertEqual(self.play("AddURIToQueue: speaker didn't answer (timed out)"), ["AddURIToQueue"])

    def test_refused_tries_its_other_forms(self):
        self.assertGreater(len(self.play("AddURIToQueue: speaker said 500 (UPnP 800)")), 1)


if __name__ == "__main__":
    unittest.main()
