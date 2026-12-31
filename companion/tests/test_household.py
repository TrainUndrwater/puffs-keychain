"""The camera notes copied from Puffs (puffs_household, owner 22 Dec 8:54 AM). A temp folder; made-up names only."""
import json
import stat
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_cameras  # noqa: E402
import puffs_household as hh  # noqa: E402
import puffs_live  # noqa: E402

ON = {"voice_personal": True, "voice_cameras": True}


class Household(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.dir = Path(t.name)
        p = mock.patch.object(hh, "FILE", self.dir / "household.json")
        p.start()
        self.addCleanup(p.stop)
        self.notes = puffs_cameras.Notes(self.dir / "camera-notes.json")
        for i, (label, note, person) in enumerate([("mail truck", "comes at noon", False), ("Sam", "the neighbour", True), ("Rex", "their dog", False)]):
            self.notes.items.insert(0, {"id": f"n{i}", "label": label, "note": note, "person": person})

    def take(self, lines, **more):
        code, body = hh.take(json.dumps({"lines": lines, **more}).encode(), self.notes)
        self.assertEqual(code, 200)
        return json.loads(body)

    def test_first_time_the_macs_own_notes_come_back(self):
        got = self.take(["Kim: waters the plants"], new=True)
        self.assertEqual(got["lines"], ["mail truck: comes at noon", "Sam: the neighbour", "Rex: their dog"])
        self.assertEqual(hh.lines(), ["Kim: waters the plants", *got["lines"]])
        self.assertEqual(stat.S_IMODE(hh.FILE.stat().st_mode), 0o600)
        self.assertEqual(self.take(hh.lines()), {})            # after that Puffs' list is the one

    def test_a_deleted_line_takes_the_macs_note_with_it(self):
        self.take([], new=True)
        self.take(["Sam: the neighbour", "Rex: their dog"])
        self.assertEqual({n["label"] for n in self.notes.items}, {"Sam", "Rex"})
        self.take([])                                          # a person's stays: without it Sam would count as family
        self.assertEqual([n["label"] for n in self.notes.items], ["Sam"])
        self.assertEqual(hh.lines(), [])

    def test_a_reworded_line_deletes_nothing(self):
        self.take([], new=True)
        self.take(["The mail truck comes at two now", "Rex is their dog"])
        self.assertEqual(len(self.notes.items), 3)

    def test_a_new_sd_card_gets_the_list_back(self):
        self.take(["a", "b"], new=True)
        self.assertIn("a", self.take([], new=True)["lines"])

    def test_a_one_off_stays_one_when_it_comes_back(self):
        self.take(["Kim: waters the plants", "~ Robin: left a parcel"], new=True)
        self.assertEqual(hh.lines()[:2], ["Kim: waters the plants", "Robin: left a parcel"])   # the clips' words: no mark
        self.assertIn("~ Robin: left a parcel", self.take(["kim: waters the plants"], new=True)["lines"])
        self.assertNotIn("lines", self.take(["Robin: left a parcel"] + hh.lines(), new=True))   # there already

    def test_bad_bodies(self):
        for b in (b"", b"[]", b"{}", b'{"lines": 3}', b"\xff"):
            self.assertEqual(hh.take(b, self.notes)[0], 400, b)
        self.assertFalse(hh.FILE.exists())
        self.take([" x  y ", "", "é" * 100] + [str(i) for i in range(40)])
        self.assertEqual((hh.lines()[0], len(hh.lines()[1]), len(hh.lines())), ("x y", 60, 30))

    def test_in_a_call_only_when_allowed(self):
        self.assertEqual(hh.for_call(ON), "")
        self.take(["Kim: waters the plants"])
        self.assertIn("Kim: waters the plants", hh.for_call(ON))
        self.assertEqual(hh.for_call({**ON, "voice_cameras": False}), "")
        s = puffs_live.LiveSession.__new__(puffs_live.LiveSession)
        s.earlier, s.about, s.house = [], "about", "house"
        self.assertEqual([i["content"][0]["text"] for i in s._opening()["input"]], ["house", "about"])

    def test_with_a_clip(self):
        pic = self.dir / "a.jpg"
        pic.write_bytes(b"\xff\xd8x")
        with mock.patch.object(puffs_cameras, "_ask_json", return_value={"line": "Probably Kim with the hose"}) as ask:
            puffs_cameras.describe([pic], {}, "Yard", ["person"], house=["Kim: waters the plants"])
            kw = ask.call_args.kwargs
            self.assertIn("Kim: waters the plants", kw["messages"][0]["content"][0]["text"])
            self.assertIn("Probably", kw["system"])
            puffs_cameras.describe([pic], {}, "Yard", ["person"])
            self.assertEqual(ask.call_args.kwargs["system"], puffs_cameras.DESCRIBE)


if __name__ == "__main__":
    unittest.main()
