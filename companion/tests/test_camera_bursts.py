"""Every kind of motion can alert. A burst from one camera is one alert that
updates in place; a person, delivery or the bell in it takes the title and buzzes once; motion-only alerts are
capped per camera per hour; quiet hours never buzz."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_cameras  # noqa: E402

DEV = "enterprises/p/devices/d1"


def desc(kind="nothing", line="", package=False, carrier=""):
    return {"line": line, "detail": "", "kind": kind, "carrier": carrier, "package": package, "known": ""}


class Bursts(unittest.TestCase):
    def setUp(self):
        self.p1 = mock.patch.object(puffs_cameras, "CACHE_DIR", Path(tempfile.mkdtemp()) / "cameras")
        self.p2 = mock.patch.object(puffs_cameras, "SETTINGS_FILE", str(Path(tempfile.mkdtemp()) / "s.json"))
        self.p1.start(), self.p2.start()
        self.addCleanup(self.p1.stop), self.addCleanup(self.p2.stop)
        self.t = [1_800_000_000.0]
        g = mock.Mock()
        g.device_name.return_value = "Driveway"
        self.w = mock.Mock()
        self.c = puffs_cameras.Cameras({"cameras": {"skip_kinds": []}}, self.w, google=g, now=lambda: self.t[0])
        self.c.settings.update(quiet=False, fullscreen=True, hide_family=False, deliveries_only=False)
        self.poked = []
        self.c.poke = self.poked.append
        self.n = 0

    def ev(self, kinds, d, dev=DEV, dt=30):
        self.t[0] += dt
        self.n += 1
        with mock.patch.object(puffs_cameras, "describe", return_value=d), \
                mock.patch.object(puffs_cameras, "convert", return_value={"frames": 25}), \
                mock.patch.object(self.c, "_may_look", return_value=True):
            s = {"session": f"s{self.n}", "device": dev, "where": "1. Driveway camera", "kinds": kinds,
                 "image": b"\xff\xd8x"}
            return self.c.handle(s)

    @property
    def pokes(self):   # a card buzzes once, when it first comes; a second poke of the same id only fills in its picture
        return list(dict.fromkeys(self.poked))

    def cards(self):
        return [(c.args[0], c.args[2]) for c in self.w.add_camera_alert.call_args_list]

    def test_motion_plain_line_says_motion(self):
        self.assertEqual(puffs_cameras.plain_line("1. Driveway camera", ["motion"]), "Motion at the driveway")
        self.assertEqual(puffs_cameras.plain_line("1. Driveway camera", ["person", "motion"]), "Person at the driveway")
        self.assertEqual(puffs_cameras.plain_line("1. Driveway camera", ["chime"]), "Doorbell at the driveway")

    def test_a_motion_burst_is_one_alert_one_buzz(self):
        first = self.ev(["motion"], desc("animal", "A cat on the driveway"))
        for _ in range(4):
            self.ev(["motion"], desc("nothing", "Leaves moving"), dt=40)
        heads = {c[0] for c in self.cards()}
        self.assertEqual(heads, {first["id"]})                  # every update on the burst's own card
        self.assertEqual(len(self.pokes), 1)
        self.assertEqual(self.cards()[-1][1], "Leaves moving")  # the newest words, in place

    def test_a_person_in_a_motion_burst_takes_the_title_and_buzzes_once(self):
        self.ev(["motion"], desc("vehicle", "A car going by"))
        p = self.ev(["person"], desc("visitor", "A person walking up"), dt=20)
        self.ev(["motion"], desc("nothing", "Nothing there"), dt=20)
        self.assertEqual(len(self.pokes), 2)
        self.assertEqual(self.pokes[-1], p["id"])
        self.assertEqual(self.cards()[-1][0], p["id"])          # later motion updates the person's card
        self.ev(["person"], desc("visitor", "Still there"), dt=20)
        self.assertEqual(len(self.pokes), 2)                     # a repeat in the burst never buzzes again

    def test_a_new_burst_after_two_minutes(self):
        self.ev(["motion"], desc("animal", "A cat"))
        self.ev(["motion"], desc("animal", "A cat again"), dt=puffs_cameras.BURST_S + 1)
        self.assertEqual(len(self.pokes), 2)

    def test_other_cameras_are_their_own(self):
        self.ev(["motion"], desc("animal", "A cat"))
        self.ev(["motion"], desc("animal", "A dog"), dev=DEV + "2", dt=5)
        self.assertEqual(len(self.pokes), 2)

    def test_motion_cap_per_camera_per_hour(self):
        for i in range(puffs_cameras.MOTION_PER_HOUR + 3):
            self.ev(["motion"], desc("animal", f"Motion {i}"), dt=puffs_cameras.BURST_S + 1)
        self.assertEqual(len(self.pokes), puffs_cameras.MOTION_PER_HOUR)
        self.assertTrue(self.cards()[-1][1].startswith("More motion at the"))
        self.ev(["person"], desc("visitor", "A person"), dt=10)   # a person still buzzes past the cap
        self.assertEqual(len(self.pokes), puffs_cameras.MOTION_PER_HOUR + 1)
        self.t[0] += 3600
        self.ev(["motion"], desc("animal", "Later"), dt=puffs_cameras.BURST_S + 1)
        self.assertEqual(len(self.pokes), puffs_cameras.MOTION_PER_HOUR + 2)

    def test_quiet_hours_never_buzz(self):
        self.c.settings["quiet"] = True
        with mock.patch.object(puffs_cameras, "in_quiet", return_value=True):
            self.ev(["motion"], desc("animal", "A fox"))
            self.ev(["person"], desc("visitor", "A person"), dt=puffs_cameras.BURST_S + 1)
        self.assertEqual(self.pokes, [])
        self.assertEqual(len({c[0] for c in self.cards()}), 2)   # they wait in the stack

    def test_you_said_and_mutes_still_skip(self):
        self.c.mute()
        r = self.ev(["motion"], desc("animal", "A cat"))
        self.assertEqual(r["skipped"], "muted")
        self.assertEqual((self.poked, self.cards()), ([], []))

    def test_the_card_sent_to_puffs_is_unchanged_in_shape(self):
        self.ev(["motion"], desc("animal", "A cat"))
        self.ev(["motion"], desc("animal", "A cat again"), dt=10)
        for c in self.w.add_camera_alert.call_args_list:
            self.assertEqual(set(c.kwargs), {"clip", "sub", "place", "at"})
            self.assertLessEqual(len(c.args), 3)

    def test_motion_live_views_are_rationed(self):
        lives = []
        self.c._live = lambda dev, folder, *a, **k: lives.append(dev)
        def go(kinds, dt):
            self.t[0] += dt
            self.n += 1
            with mock.patch.object(puffs_cameras, "describe", return_value=desc("animal", "x")), \
                    mock.patch.object(self.c, "_may_look", return_value=True):
                self.c.handle({"session": f"l{self.n}", "device": DEV, "where": "1. Driveway camera", "kinds": kinds,
                               "live": True})
        go(["motion"], 10)
        go(["motion"], 20)                     # inside the burst: no live view
        self.assertEqual(len(lives), 1)
        go(["person"], 5)                      # a person always gets one
        self.assertEqual(len(lives), 2)
        for _ in range(10):
            go(["motion"], puffs_cameras.BURST_S + 1)
        self.assertEqual(len(lives), 2 + puffs_cameras.MOTION_LIVE_PER_HOUR - 1)
        go(["person"], puffs_cameras.BURST_S + 1)
        self.assertEqual(len(lives), 2 + puffs_cameras.MOTION_LIVE_PER_HOUR)


if __name__ == "__main__":
    unittest.main()
