"""A camera that alerts only with a person in view (the front yard): nothing is said until its picture was looked at,
and an empty picture is never an alert. A person Google saw whose picture couldn't be checked still alerts."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_cameras  # noqa: E402

DEV = "enterprises/p/devices/fy"


def desc(people=None, kind="visitor", line="Someone at the gate", package=False):
    return {"line": line, "detail": "", "kind": kind, "carrier": "", "package": package, "known": "", "people": people}


class PeopleOnly(unittest.TestCase):
    def setUp(self):
        d = Path(tempfile.mkdtemp())
        for p in (mock.patch.object(puffs_cameras, "CACHE_DIR", d / "cameras"),
                  mock.patch.object(puffs_cameras, "convert", return_value={"frames": 25})):
            p.start()
            self.addCleanup(p.stop)
        self.t = [1_800_000_000.0]
        self.w = mock.Mock()
        self.c = puffs_cameras.Cameras({"cameras": {"settings_file": str(d / "s.json"), "notes_file": str(d / "n.json"),
                                                    "faces_dir": str(d / "faces")}}, self.w, google=mock.Mock(), now=lambda: self.t[0])
        self.c.settings.update(quiet=False, fullscreen=True, hide_family=False, deliveries_only=False)
        self.c.poke = mock.Mock()
        self.looks, self.n = [], 0

    def ev(self, d, kinds=("person",), where="2. Front Yard Camera", live=None, dt=30, **more):
        """live: what the live view gives (None: the event brings its own picture)."""
        self.t[0] += dt
        self.n += 1
        s = {"session": f"s{self.n}", "device": DEV, "where": where, "kinds": list(kinds), **more}
        s.update({"live": True} if live is not None else {"image": b"\xff\xd8x"})

        def frames(folder, pat):
            return iter([folder / "f0.jpg"]) if pat == "f[0-9].jpg" else iter([])

        def look(stills, *a, **k):
            self.looks.append(bool(stills))
            return d if stills else desc(line="Person at the front yard")

        def no_live(*a, failed=None, **k):
            if live == "failed":
                failed["live"] = True
            return None if live in ("failed", "gap") else Path("clip.mp4")
        with mock.patch.object(puffs_cameras, "describe", side_effect=look), mock.patch.object(Path, "glob", frames), \
                mock.patch.object(self.c, "_live", side_effect=no_live), \
                mock.patch.object(puffs_cameras.threading, "Timer") as self.timer:
            return self.c.handle(s)

    def test_nobody_in_view_is_never_shown(self):
        for i, d in enumerate((desc(False, "vehicle", "A parked car"), desc(False, "animal", "A cat"), desc(False, "nothing"),
                               desc(False, "delivery", "A box by the door", package=True), desc(False))):
            self.assertTrue(self.ev(d)["skipped"], i)     # 30 s apart: each one is looked at, no 5 minute wait
        self.w.add_camera_alert.assert_not_called()       # not even for the seconds the look takes
        self.c.poke.assert_not_called()
        self.assertEqual(self.looks, [True] * 5)
        self.c.google._names = {}
        self.c.google.device_name.return_value = ""
        self.assertEqual(self.c.overview()["today"], [])

    def test_someone_in_view_is_one_alert_after_the_look(self):
        self.assertEqual(self.ev(desc(True))["skipped"], "")
        self.w.add_camera_alert.assert_called_once()
        self.assertEqual(self.w.add_camera_alert.call_args.args[2], "Someone at the gate")
        self.c.poke.assert_called_once()

    def test_other_cameras_and_the_bell_are_as_before(self):
        self.assertEqual(self.ev(desc(False, "vehicle"), where="1. Driveway camera")["skipped"], "")
        self.assertEqual(self.w.add_camera_alert.call_args_list[0].args[2], "Person at the driveway")   # words first
        self.w.reset_mock()
        self.assertEqual(self.ev(desc(False), kinds=("chime",), dt=400)["skipped"], "")
        self.assertGreater(self.w.add_camera_alert.call_count, 1)

    def test_no_picture_waits_for_the_late_try_then_alerts(self):
        for i, live in enumerate(("failed", "gap")):
            self.w.reset_mock(), self.c.poke.reset_mock()
            self.assertEqual(self.ev(desc(True), live=live, dt=400)["skipped"], puffs_cameras.LOOKING_AGAIN)
            self.w.add_camera_alert.assert_not_called()
            self.timer.assert_called_once()
            rec = self.ev(desc(True), live="failed", retry=True, dt=20)
            self.assertEqual(rec["skipped"], "", live)     # couldn't be checked: a visitor is never hidden by a failure
            self.w.add_camera_alert.assert_called_once()
            self.c.poke.assert_called_once()

    def test_the_late_picture_decides(self):
        self.ev(desc(), live="failed")
        self.assertEqual(self.ev(desc(False, "vehicle"), live="ok", retry=True, dt=20)["skipped"], puffs_cameras.NOBODY)
        self.w.add_camera_alert.assert_not_called()
        self.ev(desc(), live="failed", dt=400)
        self.assertEqual(self.ev(desc(True), live="ok", retry=True, dt=20)["skipped"], "")
        self.w.add_camera_alert.assert_called_once()

    def test_a_look_that_fails_still_alerts_for_a_person_not_for_motion(self):
        self.assertEqual(self.ev(desc(None))["skipped"], "")
        self.assertEqual(self.ev(desc(None), kinds=("motion",), dt=400)["skipped"], puffs_cameras.NOBODY)
        self.assertEqual(self.ev(desc(True), kinds=("motion",), dt=400)["skipped"], "")

    def test_describe_passes_on_only_a_clear_answer(self):
        pic = Path(tempfile.mkdtemp()) / "f0.jpg"
        pic.write_bytes(b"x")
        for said, want in ((True, True), (False, False), ("no", None), (None, None)):
            with mock.patch.object(puffs_cameras, "_ask_json", return_value={"line": "A", "kind": "vehicle", "people": said}):
                self.assertIs(puffs_cameras.describe([pic], {}, "Yard", ["person"])["people"], want)
        self.assertIsNone(puffs_cameras.describe([], {}, "Yard", ["person"])["people"])
        self.assertIn('"people": true | false', puffs_cameras.DESCRIBE)


if __name__ == "__main__":
    unittest.main()
