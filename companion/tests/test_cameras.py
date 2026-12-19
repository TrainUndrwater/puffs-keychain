"""Google Home camera alerts (owner, 17 Dec 10:06 PM): events grouped with their clip,
the clip made once into keychain frames, family skipped, the rest join the alert stack."""
import json
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_cameras  # noqa: E402
import puffs_watch  # noqa: E402

DEV = "enterprises/p/devices/d1"

# Every test here gets a throwaway clip folder (owner, 18 Dec 10:38 AM: a test run that built
# Cameras without patching CACHE_DIR pruned the REAL ~/.cache/puffs/cameras and the Front Yard
# clip was gone). Tests that patch it themselves still can.
REAL_CACHE = puffs_cameras.CACHE_DIR
_cache_patch = None


def setUpModule():
    global _cache_patch
    _cache_patch = mock.patch.object(puffs_cameras, "CACHE_DIR", Path(tempfile.mkdtemp()) / "cameras")
    _cache_patch.start()


def tearDownModule():
    _cache_patch.stop()


def msg(events: dict, eid="e1"):
    return {"eventId": eid, "timestamp": "2026-12-18T06:00:00Z",
            "resourceUpdate": {"name": DEV, "events": events}}


PERSON = {"sdm.devices.events.CameraPerson.Person": {"eventSessionId": "s1", "eventId": "x"}}
CLIP = {"sdm.devices.events.CameraClipPreview.ClipPreview": {"eventSessionId": "s1", "previewUrl": "https://clip/1"}}
MOTION = {"sdm.devices.events.CameraMotion.Motion": {"eventSessionId": "s2", "eventId": "y"}}


class Clock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t


class EventsTest(unittest.TestCase):
    def test_parse(self):
        ev = puffs_cameras.parse_event(msg({**PERSON, **CLIP}))
        self.assertEqual(ev["kinds"], ["person"])
        self.assertEqual(ev["clip"], "https://clip/1")
        self.assertEqual(ev["session"], "s1")
        self.assertIsNone(puffs_cameras.parse_event({"relationUpdate": {}}))

    def test_clip_arriving_later_joins_its_person_event(self):
        clock = Clock()
        s = puffs_cameras.Sessions({"person", "chime"}, clock)
        s.add(puffs_cameras.parse_event(msg(PERSON)))
        self.assertEqual(s.ready(), [])   # waits for the clip
        s.add(puffs_cameras.parse_event(msg(CLIP, "e2")))
        got = s.ready()
        self.assertEqual(len(got), 1)
        self.assertEqual(got[0]["clip"], "https://clip/1")

    def test_session_keeps_googles_time(self):
        # 18 Dec evening, the Mac's log: every alert said "Google -> Mac 0.0s"; the session
        # dropped the event's timestamp, so the card's Nest time and the delay were lost
        clock = Clock()
        s = puffs_cameras.Sessions({"person", "chime"}, clock)
        m = msg(PERSON)
        m["timestamp"] = "2026-12-18T21:19:17.250Z"
        s.add(puffs_cameras.parse_event(m))
        s.add(puffs_cameras.parse_event(msg(CLIP, "e2")))
        self.assertEqual(s.ready()[0]["ts"], "2026-12-18T21:19:17.250Z")

    def test_a_session_alerts_once(self):
        # 18 Dec 7:03 AM, the first real walk-past: the camera sent the person event again as the
        # session updated, and it became a second alert 3 s later
        clock = Clock()
        s = puffs_cameras.Sessions({"person"}, clock)
        s.add(puffs_cameras.parse_event(msg(PERSON)))
        clock.t += puffs_cameras.CLIP_WAIT_S + 1
        self.assertEqual(len(s.ready()), 1)
        self.assertIsNone(s.add(puffs_cameras.parse_event(msg(PERSON, "e3"))))
        clock.t += puffs_cameras.CLIP_WAIT_S + 1
        self.assertEqual(s.ready(), [])

    def test_no_clip_goes_alone_after_the_wait(self):
        clock = Clock()
        s = puffs_cameras.Sessions({"person"}, clock)
        s.add(puffs_cameras.parse_event(msg(PERSON)))
        clock.t += puffs_cameras.CLIP_WAIT_S + 1
        self.assertEqual(len(s.ready()), 1)

    def test_motion_only_is_dropped(self):
        clock = Clock()
        s = puffs_cameras.Sessions({"person", "chime"}, clock)
        s.add(puffs_cameras.parse_event(msg(MOTION)))
        clock.t += puffs_cameras.CLIP_WAIT_S + 1
        self.assertEqual(s.ready(), [])
        self.assertEqual(s.open, {})


class DecideTest(unittest.TestCase):
    def d(self, **k):
        base = {"line": "x", "kind": "visitor", "carrier": "", "package": False}
        base.update(k)
        return base

    def test_family_is_skipped_but_the_doorbell_still_rings(self):
        self.assertTrue(puffs_cameras.decide(self.d(), ["Sam"], ["person"], {"household"}).startswith("family"))
        self.assertEqual(puffs_cameras.decide(self.d(), ["Sam"], ["person", "chime"], {"household"}), "")

    def test_delivery_shows(self):
        self.assertEqual(puffs_cameras.decide(self.d(kind="delivery", carrier="UPS"), [], ["person"], {"household"}), "")

    def test_household_and_nothing_quiet_motion_only(self):
        sk = {"household", "nothing"}
        self.assertEqual(puffs_cameras.decide(self.d(kind="household"), [], ["motion"], sk), "household")
        self.assertEqual(puffs_cameras.decide(self.d(kind="nothing"), [], ["motion"], sk), "nothing")
        # audit 18 Dec: a label alone never hides a person Google saw (a sign could steer it)
        self.assertEqual(puffs_cameras.decide(self.d(kind="nothing"), [], ["person"], sk), "")
        # owner 18 Dec 8:34 AM: "Just the yard inflatable, nobody around" alerted. Once Claude has
        # seen the clip's own frames, "nothing" is skipped even when Google said person
        self.assertEqual(puffs_cameras.decide(self.d(kind="nothing"), [], ["person"], sk, looked=True), "nothing")
        self.assertEqual(puffs_cameras.decide(self.d(kind="nothing", package=True), [], ["person"], sk, looked=True), "")
        self.assertEqual(puffs_cameras.decide(self.d(kind="household"), [], ["person"], sk, looked=True), "")   # you can still teach it


@unittest.skipUnless(shutil.which("ffmpeg"), "needs ffmpeg")
class ClipTest(unittest.TestCase):
    """The 10-frame preview, made once on the Mac into what the keychain shows."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.mp4 = self.tmp / "clip.mp4"
        subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc=size=640x480:rate=4",
                        "-frames:v", "10", "-pix_fmt", "yuv420p", str(self.mp4)], check=True)

    def test_old_alert_gets_a_still_from_its_frames(self):
        # owner, 18 Dec 6:42 PM: an alert cached before the still existed showed a black square
        ev = self.tmp / "cold1"
        ev.mkdir()
        subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc=size=640x480",
                        "-frames:v", "1", str(ev / "g0.jpg")], check=True)
        with mock.patch.object(puffs_cameras, "CACHE_DIR", self.tmp):
            c = puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock())
            jpg = c.still_jpg("cold1")
            self.assertIsNotNone(jpg)
            self.assertEqual(jpg[:2], b"\xff\xd8")
            out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=width,height", "-of", "csv=p=0",
                                  str(ev / "still.jpg")], check=True, capture_output=True, text=True).stdout.strip()
            self.assertEqual(out, f"{puffs_cameras.STILL_PX},{puffs_cameras.STILL_PX}")
            self.assertIsNone(c.still_jpg("nothing"))   # no frames at all: still none

    def test_convert(self):
        meta = puffs_cameras.convert(self.mp4, self.tmp / "out", 230)   # rounds down to a multiple of 16
        self.assertEqual(meta["size"], 224)
        self.assertEqual(meta["frames"], 10)
        out = self.tmp / "out"
        self.assertTrue((out / "still.jpg").is_file())   # the alert's one sharp picture (18 Dec 5:21 PM)
        self.assertEqual((out / "frames.rgb565").stat().st_size, 10 * 224 * 224 * 2)
        # the keychain plays JPEG frames (owner, 18 Dec 10:56 AM: raw frames were ~0.5 fps over Wi-Fi)
        jpgs = sorted(out.glob("j[0-9][0-9].jpg"))
        self.assertEqual([j.name for j in jpgs][:2], ["j00.jpg", "j01.jpg"])
        self.assertEqual(len(jpgs), 10)
        self.assertTrue(all(j.read_bytes()[:2] == b"\xff\xd8" for j in jpgs))
        self.assertLess(max(j.stat().st_size for j in jpgs), 224 * 224 * 2 // 4)
        with mock.patch.object(puffs_cameras, "CACHE_DIR", self.tmp):
            c = puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock())
            self.assertEqual(c.frame_jpg("out", 1), (out / "j01.jpg").read_bytes())
            self.assertIsNone(c.frame_jpg("out", 10))
            self.assertIsNone(c.frame_jpg("../x", 0))
        h264 = (out / "clip.h264").read_bytes()
        self.assertEqual(h264[:4], b"\x00\x00\x00\x01")
        self.assertLess(len(h264), 120_000)   # far smaller than the raw frames: one download
        self.assertEqual(len(list(out.glob("f[0-9].jpg"))), 3)
        self.assertTrue((out / "preview.gif").read_bytes().startswith(b"GIF89a"))
        # the card's thumbnail plays: every frame at 72 px, each frame's corners baked (18 Dec)
        strip = (out / "thumbs.rgb565").read_bytes()
        self.assertEqual(len(strip), 10 * 72 * 72 * 2)
        last = 9 * 72 * 72 * 2
        self.assertEqual(strip[last:last + 2], strip[:2])

    def test_playing_thumbnail_frames(self):
        cache = self.tmp / "cache"
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache):
            puffs_cameras.convert(self.mp4, cache / "ev1", 160)
            cams = puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock())
            self.assertEqual(len(cams.thumb("ev1", 9)), 72 * 72 * 2)
            self.assertIsNone(cams.thumb("ev1", 10))   # past the last: the keychain loops
            self.assertNotEqual(cams.thumb("ev1", 0), cams.thumb("ev1", 5))
            (cache / "ev1" / "thumbs.rgb565").unlink()   # an event from before: frame 0 only
            self.assertEqual(cams.thumb("ev1", 0), cams.thumb("ev1"))
            self.assertIsNone(cams.thumb("ev1", 1))
            self.assertIsNone(cams.thumb("../x", 0))

    def test_describe_never_names_the_spot(self):
        # owner 18 Dec 8:30 AM: the carport camera's clip was called "the back patio"
        self.assertIn("never name the spot", puffs_cameras.DESCRIBE)
        self.assertNotIn("porch", puffs_cameras.DESCRIBE.split("Then one short detail")[0])

    def test_google_person_wins_over_a_late_frame(self):
        # owner's card 18 Dec 1:25 PM ("Trust Google's label"): a 1:19:17 walk-by, live view at 1:19:44
        # showed only the car, and the alert said "Car pulled up". Google's person wins; the card
        # carries Nest's own time, not the Mac's.
        cache = self.tmp / "cache"
        w_tmp = self.tmp / "watch2.json"
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache), \
             mock.patch.object(puffs_watch, "STATE_PATH", w_tmp), \
             mock.patch.object(puffs_cameras, "describe", side_effect=lambda imgs, *a, **k: {
                 "line": "Car pulled up on the driveway", "detail": "", "kind": "vehicle", "carrier": "",
                 "package": False} if imgs else {"line": "Person at the carport", "detail": "", "kind": "visitor",
                                                 "carrier": "", "package": False, "known": ""}):
            watcher = puffs_watch.Watcher({})
            cams = puffs_cameras.Cameras({"cameras": {"size": 160}}, watcher, google=mock.Mock())
            t = cams.now()
            ts = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(t - 37))
            rec = cams.handle({"session": "s9", "device": DEV, "where": "1. Carport camera", "kinds": ["person"],
                               "ts": ts}, mp4=self.mp4)
            self.assertEqual(rec["skipped"], "")
            self.assertEqual(rec["line"], "Person at the carport")
            item = watcher.summary()["items"][0]
            self.assertLess(abs(item["at"] - (t - 37)), 3)

    def test_words_first_then_still_then_claude(self):
        # owner picked "Sharp still + Live on tap" (18 Dec 5:21 PM, camera-still-live.png): the alert
        # goes out on Google's words before the picture or Claude, then fills in; a later skip takes it back
        cache = self.tmp / "cache"
        w_tmp = self.tmp / "watch3.json"
        seen = []
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache), \
             mock.patch.object(puffs_watch, "STATE_PATH", w_tmp), \
             mock.patch.object(puffs_cameras, "in_quiet", return_value=False):
            watcher = puffs_watch.Watcher({})
            cams = puffs_cameras.Cameras({"cameras": {"size": 160}}, watcher, google=mock.Mock())
            cams.poke = mock.Mock()
            def look(imgs, *a, **k):
                seen.append([(i["title"], i["question"]) for i in watcher.summary()["items"]])
                return {"line": "Someone carrying a box", "detail": "", "kind": "delivery", "carrier": "", "package": True}
            with mock.patch.object(puffs_cameras, "describe", side_effect=look):
                rec = cams.handle({"session": "w1", "device": DEV, "where": "1. Carport camera", "kinds": ["person"]},
                                  mp4=self.mp4)
            self.assertEqual(seen[0], [("Person at the carport", "Carport")])   # before Claude looked
            self.assertGreaterEqual(cams.poke.call_count, 2)
            self.assertTrue(cams.still_jpg(rec["id"]).startswith(b"\xff\xd8"))
            item = watcher.summary()["items"][0]
            self.assertEqual((item["title"], item["question"]), ("Person at the carport", "Carport \u00b7 Someone carrying a box"))
            with mock.patch.object(puffs_cameras, "describe", return_value={
                    "line": "Just the yard", "detail": "", "kind": "nothing", "carrier": "", "package": False}):
                cams.looks.clear()
                rec2 = cams.handle({"session": "w2", "device": DEV + "2", "where": "2. Front Yard Camera", "kinds": ["person"]},
                                   mp4=self.mp4)
            self.assertEqual(rec2["skipped"], "nothing")
            self.assertEqual([i["source"] for i in watcher.summary()["items"]], ["Carport"])   # taken back

    def test_handle_end_to_end(self):
        cache = self.tmp / "cache"
        w_tmp = self.tmp / "watch.json"
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache), \
             mock.patch.object(puffs_watch, "STATE_PATH", w_tmp), \
             mock.patch.object(puffs_cameras, "describe", return_value={
                 "line": "UPS driver dropped off a package", "detail": "Left it on the chair",
                 "kind": "delivery", "carrier": "UPS", "package": True}):
            watcher = puffs_watch.Watcher({})
            cams = puffs_cameras.Cameras({"cameras": {"size": 160}}, watcher, google=mock.Mock())
            watcher.camera_mute = cams.mute
            rec = cams.handle({"session": "s1", "device": DEV, "where": "Front door", "kinds": ["person"]},
                              mp4=self.mp4)
            self.assertEqual(rec["skipped"], "")
            self.assertEqual(rec["frames"], 10)
            items = watcher.summary()["items"]
            self.assertEqual(len(items), 1)
            self.assertEqual(items[0]["type"], "watch")   # Stop watching / Got it, no firmware change
            # the card (owner, 18 Dec 7:08 AM): what happened, then where and one detail, no repeats
            # camera-still-live.png (18 Dec 5:21 PM): Google's words as the headline, Claude's line second
            self.assertEqual(items[0]["title"], "Person at the front door")
            self.assertEqual(items[0]["question"], "Front door \u00b7 UPS driver dropped off a package")
            self.assertEqual(items[0]["source"], "Front door")
            self.assertEqual(len(cams.frame(rec["id"], 3)), 160 * 160 * 2)
            self.assertIsNone(cams.frame(rec["id"], 10))
            self.assertTrue(cams.clip(rec["id"]))
            self.assertIsNone(cams.clip("../etc"))
            # Stop watching mutes cameras for an hour; the next one is skipped
            self.assertIn("hour", watcher.tap(items[0]["id"], "Stop watching"))
            rec2 = cams.handle({"session": "s2", "device": DEV, "where": "Front door", "kinds": ["person"]})
            self.assertEqual(rec2["skipped"], "muted")
            self.assertEqual(watcher.summary()["items"], [])


@unittest.skipUnless(shutil.which("ffmpeg"), "needs ffmpeg")
class SnapshotTest(unittest.TestCase):
    """The person's four cameras have no clip, only a snapshot asked for within 30 s (18 Dec)."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        jpg = self.tmp / "s.jpg"
        subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc=size=640x360",
                        "-frames:v", "1", str(jpg)], check=True)
        self.jpg = jpg.read_bytes()

    def test_snapshot_asked_at_once_and_made_into_one_frame(self):
        g = mock.Mock()
        g.media.return_value = "image"
        g.snapshot.return_value = self.jpg
        with mock.patch.object(puffs_cameras, "CACHE_DIR", self.tmp / "cache"), \
             mock.patch.object(puffs_cameras, "describe", return_value={
                 "line": "Someone at the carport", "kind": "visitor", "carrier": "", "package": False}):
            cams = puffs_cameras.Cameras({"cameras": {}}, None, google=g)
            s = cams.sessions.add(puffs_cameras.parse_event(msg(PERSON)))
            cams._snap(s)
            g.snapshot.assert_called_once_with(DEV, "x")
            ready = cams.sessions.ready()   # no 12 s wait for a clip that never comes
            self.assertEqual(len(ready), 1)
            rec = cams.handle(dict(ready[0], where="Carport"))
            self.assertEqual(rec["frames"], 1)
            self.assertEqual(len(cams.frame(rec["id"], 0)), 288 * 288 * 2)
            t = cams.thumb(rec["id"])   # the card's picture, corners baked in the card's grey
            self.assertEqual(len(t), 72 * 72 * 2)
            self.assertEqual(t[:2], t[(72 * 72 - 1) * 2:])
            self.assertEqual(len(cams.tile(rec["id"])), 160 * 96 * 2)   # the Cameras app's tile

    def test_no_media_goes_as_text_at_once(self):
        g = mock.Mock()
        g.media.return_value = ""
        cams = puffs_cameras.Cameras({"cameras": {}}, None, google=g)
        cams._snap(cams.sessions.add(puffs_cameras.parse_event(msg(PERSON))))
        self.assertEqual(len(cams.sessions.ready()), 1)
        g.snapshot.assert_not_called()


class FacesTest(unittest.TestCase):
    def test_off_without_the_package_or_folder(self):
        f = puffs_cameras.Faces(Path(tempfile.gettempdir()) / "no-such-faces")
        self.assertFalse(f.available)
        self.assertEqual(f.who([Path("x.jpg")]), [])


class DescribeTest(unittest.TestCase):
    def test_falls_back_to_a_plain_line(self):
        self.assertEqual(puffs_cameras.describe([], {}, "Front door", ["chime"])["line"], "Doorbell at the front door")


class PresenceTest(unittest.TestCase):
    """Preflash presence: the bridge routes the camera endpoints and starts cameras from config."""

    def test_bridge_wiring(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn('CAMERA_GET = ("/camera", "/camera/clip", "/camera/frame"', src)
        self.assertIn("def _camera(self, path", src)
        self.assertIn("puffs_cameras.Cameras(cfg, watcher)", src)
        self.assertIn("watcher.camera_mute = cameras.mute", src)


if __name__ == "__main__":
    unittest.main()


class AuditTest(unittest.TestCase):
    """Fixes from the 18 Dec security and spend audit."""

    def cams(self, now):
        g = mock.Mock()
        g.device_name.return_value = "Carport"
        return puffs_cameras.Cameras({"cameras": {}}, None, google=g, now=now)

    def test_media_links_only_to_google(self):
        ok = puffs_cameras.media_url_ok
        self.assertTrue(ok("https://nest-camera-frontend.googleapis.com/frame/x"))
        self.assertFalse(ok("http://nest-camera-frontend.googleapis.com/frame/x"))
        self.assertFalse(ok("https://evil.example/googleapis.com"))
        self.assertFalse(ok("https://googleapis.com.evil.example/x"))

    def test_old_and_repeated_events_dropped(self):
        t = puffs_cameras.age_s
        now = 1797573600.0   # 2026-12-18T06:00:00Z
        self.assertAlmostEqual(t("2026-12-18T06:00:00Z", now), 0, delta=1)
        c = self.cams(lambda: now + 30)
        ev = puffs_cameras.parse_event(msg(PERSON))
        self.assertTrue(c.fresh(ev))
        self.assertFalse(c.fresh(ev))   # Pub/Sub delivered it twice
        c2 = self.cams(lambda: now + 600)
        self.assertFalse(c2.fresh(puffs_cameras.parse_event(msg(PERSON, eid="e2"))))

    def test_muted_never_asks_claude(self):
        c = self.cams(lambda: 1000.0)
        c.mute()
        with mock.patch.object(puffs_cameras, "describe") as d:
            rec = c.handle({"session": "s1", "device": DEV, "kinds": ["person"], "where": "Carport"})
        d.assert_not_called()
        self.assertEqual(rec["skipped"], "muted")

    def test_cooldown_and_daily_cap(self):
        t = [1000.0]
        c = self.cams(lambda: t[0])
        self.assertTrue(c._may_look(DEV, ["person"]))
        self.assertFalse(c._may_look(DEV, ["person"]))        # same camera within 5 min
        self.assertTrue(c._may_look("other", ["person"]))
        self.assertTrue(c._may_look(DEV, ["chime"]))          # a ring always gets a look
        t[0] += puffs_cameras.COOLDOWN_S + 1
        self.assertTrue(c._may_look(DEV, ["person"]))
        c.day_looks = puffs_cameras.DAILY_LOOKS
        self.assertFalse(c._may_look("third", ["person"]))

    def test_bridge_rejects_a_bad_frame_number(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn('b"bad frame number"', src)


class PokeTest(unittest.TestCase):
    def test_keychain_told_at_once(self):
        c = puffs_cameras.Cameras({"cameras": {}, "device": "http://puffs.local", "token": "t"}, None, google=mock.Mock())
        with mock.patch("puffs_sync._NO_REDIRECT") as op:
            c.poke("c1234abcd")
        req = op.open.call_args[0][0]
        self.assertEqual(req.full_url, "http://puffs.local/api/show")
        self.assertEqual(req.data, b"camera c1234abcd")
        with mock.patch("puffs_sync._NO_REDIRECT") as op:
            c.poke("../x")
        op.open.assert_not_called()


class AppTest(unittest.TestCase):
    """The Cameras app (mockup cameras-app.png, OK'd 17 Dec 10:58 PM): screens 1, 2 and 4."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        g = mock.Mock()
        g._names = {"enterprises/p/devices/a": "1. Carport camera", "enterprises/p/devices/b": "2. Front Yard Camera"}
        g.device_name.side_effect = lambda d: g._names.get(d, "Camera")
        self.t = [1797573600.0]
        self.c = puffs_cameras.Cameras({"cameras": {"settings_file": str(self.tmp / "s.json")}}, None,
                                       google=g, now=lambda: self.t[0])

    def test_overview(self):
        self.c.recent = [{"id": "c1", "where": "2. Front Yard Camera", "device": "enterprises/p/devices/b",
                          "line": "UPS driver", "skipped": "", "ts": self.t[0] - 120, "frames": 1},
                         {"id": "c2", "where": "1. Carport camera", "device": "enterprises/p/devices/a",
                          "line": "", "skipped": "family: Sam", "ts": self.t[0] - 60, "frames": 1}]
        o = self.c.overview()
        self.assertEqual([c["name"] for c in o["cameras"]], ["1. Carport camera", "2. Front Yard Camera"])
        self.assertEqual(o["cameras"][1]["pic"], "c1")
        self.assertEqual(o["cameras"][1]["ago_min"], 2)
        self.assertEqual([e["id"] for e in o["today"]], ["c1"])   # family never listed, only counted
        self.assertEqual(o["family_hidden"], 1)

    def test_mute_one_camera_and_pause_all(self):
        self.assertTrue(self.c.set_mute(0, 60))
        self.assertFalse(self.c.set_mute(9, 60))
        self.assertEqual(self.c.overview()["cameras"][0]["muted_min"], 60)
        self.c.pause(60)
        self.assertEqual(self.c.overview()["paused_min"], 60)

    def test_settings_saved_privately(self):
        self.assertTrue(self.c.set_setting("deliveries_only", True))
        self.assertFalse(self.c.set_setting("evil", True))
        f = self.tmp / "s.json"
        self.assertEqual(f.stat().st_mode & 0o777, 0o600)
        self.assertTrue(json.loads(f.read_text())["deliveries_only"])

    def test_quiet_hours_no_full_screen(self):
        self.assertTrue(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 23, 30, 0, 0, 0, -1))))
        self.assertFalse(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 9, 0, 0, 0, 0, -1))))
        self.assertTrue(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 21, 30, 0, 0, 0, -1))))   # owner 8:59 AM
        self.assertFalse(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 21, 29, 0, 0, 0, -1))))
        self.assertTrue(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 6, 59, 0, 0, 0, -1))))
        self.assertFalse(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 7, 0, 0, 0, 0, -1))))

    def test_bridge_routes(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        for r in ('"/camera/app"', '"/camera/mute"', '"/camera/pause"', '"/camera/settings"', '== "tile"'):
            self.assertIn(r, src)


class TeachTest(unittest.TestCase):
    """Tell Puffs (owner, 18 Dec 6:51 AM, mockup camera-teach.png): one optional button; what you
    say about a camera alert is kept on the Mac and read on every later look."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        p = mock.patch.object(puffs_cameras, "CACHE_DIR", self.tmp / "cache")
        p.start()
        self.addCleanup(p.stop)
        g = mock.Mock()
        g.device_name.return_value = "2. Front Yard Camera"
        self.c = puffs_cameras.Cameras({"cameras": {"settings_file": str(self.tmp / "s.json"),
                                                    "notes_file": str(self.tmp / "camera-notes.json"),
                                                    "faces_dir": str(self.tmp / "faces")}}, None, google=g)
        self.c.faces.lib = None
        self.c.recent = [{"id": "c1", "where": "2. Front Yard Camera", "line": "Someone in a uniform at the mailbox"}]
        self.said = {}
        self.c.parse = lambda text, line, where, cfg: self.said.get(text)

    def test_a_thing_is_remembered_privately_and_replaced_when_said_again(self):
        self.said["that's the mail truck"] = {"teach": True, "label": "mail truck", "note": "USPS truck, most days at 11",
                                              "person": False, "skip": False, "reply": "Got it, I'll remember the mail truck."}
        self.said["that's the mail truck, don't tell me"] = {"teach": True, "label": "Mail truck", "note": "USPS truck",
                                                            "person": False, "skip": True}
        self.assertTrue(self.c.knows("c1"))
        self.assertFalse(self.c.knows("w123"))
        self.assertEqual(self.c.teach("c1", "that's the mail truck"), "Got it, I'll remember the mail truck.")
        self.assertEqual(self.c.notes.for_claude(), [("mail truck: USPS truck, most days at 11", None)])
        self.assertEqual((self.tmp / "camera-notes.json").stat().st_mode & 0o777, 0o600)
        self.c.teach("c1", "that's the mail truck, don't tell me")
        self.assertEqual(len(self.c.notes.items), 1)   # the same label replaces, newest wins
        self.assertTrue(self.c.notes.find("mail truck")["skip"])

    def test_a_question_is_a_normal_ask(self):
        self.said["what was he holding"] = {"teach": False}
        self.assertIsNone(self.c.teach("c1", "what was he holding"))
        self.assertIsNone(self.c.teach("c9", "that's the mail truck"))   # not a camera alert
        self.assertIsNone(self.c.teach("c1", "offline"))   # Haiku unreachable: a normal ask

    def test_forget(self):
        self.said["that's our dog"] = {"teach": True, "label": "our dog", "note": "black lab", "person": False}
        self.said["forget that"] = {"forget": True}
        self.c.teach("c1", "that's our dog")
        self.assertEqual(self.c.teach("c1", "forget that"), "OK, I've forgotten our dog.")
        self.assertEqual(self.c.notes.items, [])

    def test_a_person_is_never_sent_to_claude_and_waits_for_the_face_matcher(self):
        self.said["that's Sam from next door"] = {"teach": True, "label": "Sam", "note": "neighbour", "person": True,
                                                  "skip": False, "reply": "Got it, that's Sam."}
        self.c.faces.helper = self.c.faces.lib = None   # a Mac without a face matcher (on GF's Mac it's installed)
        got = self.c.teach("c1", "that's Sam from next door")
        self.assertIn("face matching", got)
        self.assertEqual(self.c.notes.for_claude(), [])   # people: the Mac's matcher, never Claude's guess
        self.assertEqual(self.c.notes.shown_people(), {"Sam"})   # a neighbour still alerts
        self.assertEqual(puffs_cameras._clean_name("../../etc/x"), "etcx")

    def test_said_dont_tell_me_skips_it_next_time(self):
        self.said["mail truck, skip"] = {"teach": True, "label": "mail truck", "note": "USPS", "skip": True}
        self.c.teach("c1", "mail truck, skip")
        desc = {"line": "Mail truck came", "kind": "vehicle", "carrier": "USPS", "package": False, "known": "mail truck"}
        with mock.patch.object(puffs_cameras, "describe", return_value=desc) as d:
            rec = self.c.handle({"session": "s9", "device": DEV, "kinds": ["person"], "where": "2. Front Yard Camera"})
        self.assertEqual(rec["skipped"], "you said: mail truck")
        self.assertEqual(d.call_args.args[4], [("mail truck: USPS (don't alert about it)", None)])

    def test_short_names(self):
        self.assertEqual(puffs_cameras.short_where("1. Carport camera"), "Carport")
        self.assertEqual(puffs_cameras.short_where("2. Front Yard Camera"), "Front Yard")
        self.assertEqual(puffs_cameras.short_where("Front door"), "Front door")
        self.assertEqual(puffs_cameras.describe([], {}, "1. Carport camera", ["person"])["line"], "Person at the carport")

    def test_live_view_cameras(self):
        g = puffs_cameras.Google({})
        g._traits = {"d": {puffs_cameras.LIVE_TRAIT: {"supportedProtocols": ["WEB_RTC"]}}}
        self.assertEqual(g.media("d"), "live")
        g._traits["e"] = {puffs_cameras.IMAGE_TRAIT: {}}
        self.assertEqual(g.media("e"), "image")

    def test_live_view_frames_become_a_clip(self):
        # 18 Dec: the cameras only have a live view; 2.5 s at 10 fps becomes the clip (9:02 PM)
        folder = self.tmp / "cache" / "c5"
        def call(cmd, timeout=60, **req):
            if cmd == "offer":
                return {"sdp": "v=0 offer"}
            Path(req["out"]).mkdir(parents=True, exist_ok=True)
            files = []
            for i, _ in enumerate(req["at"]):
                f = Path(req["out"]) / f"g{i}.jpg"
                subprocess.run([puffs_cameras.ffmpeg(), "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                                f"color=c=0x{(9 * i) % 256:02x}4060:s=320x240", "-frames:v", "1", str(f)], check=True)
                files.append(str(f))
            return {"files": files}
        self.c.helper = mock.Mock(ok=True, call=mock.Mock(side_effect=call))
        self.c.google.webrtc.return_value = ("v=0 answer", "sess1")
        with mock.patch.object(puffs_cameras.threading, "Timer") as timer:
            clip = self.c._live("enterprises/p/devices/d1", folder)
            self.assertIsNone(self.c._live("enterprises/p/devices/d1", folder))   # one live view a minute
        self.assertTrue(clip.is_file())
        self.assertEqual(timer.call_args.args[0], puffs_cameras.LIVE_AFTER_S + 5)   # stopped after the after-frame
        meta = puffs_cameras.convert(clip, folder, 160)
        self.assertEqual(meta["frames"], len(puffs_cameras.LIVE_AT))   # a still + a few for Claude (18 Dec 5:21 PM)
        self.assertTrue((folder / "still.jpg").is_file())
        self.assertEqual(len(puffs_cameras.LIVE_AT), 25)   # smooth: 10 a second (owner, 18 Dec 9:02 PM)
        size = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=width", "-of", "csv=p=0",
                               str(folder / "j00.jpg")], check=True, capture_output=True, text=True).stdout.strip()
        self.assertEqual(size, str(puffs_cameras.STILL_PX))   # the clip's frames at the still's size

    def test_live_view_tries_twice(self):
        # owner 18 Dec 8:42 AM: the helper timed out connecting once; a second, fresh stream
        folder = self.tmp / "cache" / "c6"
        tries = []
        def call(cmd, timeout=60, **req):
            if cmd == "offer":
                return {"sdp": "v=0 offer"}
            tries.append(1)
            if len(tries) == 1:
                raise puffs_cameras.CameraError("helper: TimeoutError")
            Path(req["out"]).mkdir(parents=True, exist_ok=True)
            f = Path(req["out"]) / "g0.jpg"
            subprocess.run([puffs_cameras.ffmpeg(), "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                            "color=c=0x204060:s=320x240", "-frames:v", "1", str(f)], check=True)
            return {"files": [str(f)]}
        self.c.helper = mock.Mock(ok=True, call=mock.Mock(side_effect=call))
        self.c.google.webrtc.side_effect = [("v=0 answer", "s1"), ("v=0 answer", "s2")]
        with mock.patch.object(puffs_cameras.threading, "Timer") as timer:
            clip = self.c._live("enterprises/p/devices/d2", folder)
        self.assertTrue(clip.is_file())
        self.assertEqual(len(tries), 2)
        self.assertEqual([c.args[0] for c in timer.call_args_list], [0, puffs_cameras.LIVE_AFTER_S + 5])   # the failed stream stopped at once

    def test_pending_for_a_resting_keychain(self):
        # owner 18 Dec 8:47 AM: Wi-Fi off while resting on battery; it asks every 5 minutes
        self.c.settings["quiet"] = False
        self.assertEqual(self.c.pending(), {})
        self.c.cfg = {}
        self.c.poke("cabc123")
        got = self.c.pending()
        self.assertEqual(got["id"], "cabc123")
        self.c.poked = ("cabc123", self.c.now() - 11 * 60)   # older than 10 minutes: the card only
        self.assertEqual(self.c.pending(), {})
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn('"/camera/pending"', src)

    def test_bridge_hook(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn("cameras.teach(about, question)", src)


class ClipsAreSafe(unittest.TestCase):
    """Owner, 18 Dec 10:38 AM: a Front Yard alert had no video. Its clip was made, then a test run
    wiped the real clip folder, and a bridge restart forgot the event."""

    def test_tests_never_touch_the_real_clip_folder(self):
        self.assertNotEqual(puffs_cameras.CACHE_DIR, REAL_CACHE)
        self.assertNotIn(str(Path.home()), str(puffs_cameras.CACHE_DIR))

    def test_recent_events_survive_a_restart(self):
        cache = Path(tempfile.mkdtemp()) / "cameras"
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache):
            cache.mkdir()
            (cache / "abc123").mkdir()
            a = puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock())
            a.recent = [{"id": "abc123", "where": "Front Yard"}, {"id": "gone99", "where": "Carport"}]
            a._save_recent()
            self.assertEqual((cache / "recent.json").stat().st_mode & 0o777, 0o600)
            b = puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock())
            self.assertEqual([r["id"] for r in b.recent], ["abc123"])   # only events whose clip is still there
            (cache / "recent.json").write_text("not json")
            self.assertEqual(puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock()).recent, [])


class HaikuJsonTest(unittest.TestCase):
    """18 Dec: "describe / tell puffs: Expecting value" when Haiku answered with no JSON."""

    def _resp(self, text, stop="end_turn"):
        return mock.Mock(content=[mock.Mock(type="text", text=text)], stop_reason=stop)

    def _fake(self, *answers):
        client = mock.Mock()
        client.messages.create.side_effect = [self._resp(a) for a in answers]
        mod = mock.Mock(Anthropic=mock.Mock(return_value=client))
        return client, mock.patch.dict(sys.modules, {"anthropic": mod})

    def test_asks_again_once_when_there_is_no_json(self):
        client, patch = self._fake("Sure! It looks like a person.", 'Here: {"label": "me", "people": []}')
        with patch, mock.patch.object(puffs_cameras, "log") as log:
            got = puffs_cameras.parse_teach("that was me and the kids", "Person at the carport", "Carport", {})
        self.assertEqual(got, {"label": "me", "people": []})
        self.assertEqual(client.messages.create.call_count, 2)
        self.assertIn("stop end_turn", log.call_args_list[0].args[0])
        self.assertEqual(client.messages.create.call_args_list[0].kwargs["thinking"], {"type": "disabled"})
        second = client.messages.create.call_args_list[1].kwargs["messages"]
        self.assertEqual(second[-1]["role"], "user")

    def test_gives_up_after_two_and_falls_back(self):
        client, patch = self._fake("", "still nothing")
        with patch, mock.patch.object(puffs_cameras, "log"):
            self.assertIsNone(puffs_cameras.parse_teach("hi", "Person", "Carport", {}))
        self.assertEqual(client.messages.create.call_count, 2)   # never more than two calls ($5 budget)
