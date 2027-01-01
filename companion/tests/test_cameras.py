"""Google Home camera alerts (17 Dec): events grouped with their clip,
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

# Every test here gets a throwaway clip folder (18 Dec: a test run that built
# Cameras without patching CACHE_DIR pruned the REAL ~/.cache/puffs/cameras and the Front Yard
# clip was gone). Tests that patch it themselves still can.
REAL_CACHE = puffs_cameras.CACHE_DIR
_cache_patch = None
_settings_patch = None


def setUpModule():
    global _cache_patch, _settings_patch
    _cache_patch = mock.patch.object(puffs_cameras, "CACHE_DIR", Path(tempfile.mkdtemp()) / "cameras")
    _cache_patch.start()
    # never the real switches either (23 Dec: "deliveries only" on in the Cameras app made three clip tests skip
    # their Driveway alert as "not a delivery"): every Cameras here starts from the defaults
    _settings_patch = mock.patch.object(puffs_cameras, "SETTINGS_FILE", str(Path(tempfile.mkdtemp()) / "cameras-settings.json"))
    _settings_patch.start()
    # and never the real Tell Puffs notes or faces: a real note about a camera changed how a test alert was judged
    d = Path(tempfile.mkdtemp())
    _others[:] = [mock.patch.object(puffs_cameras, "NOTES_FILE", str(d / "camera-notes.json")),
                  mock.patch.object(puffs_cameras, "FACES_DIR", str(d / "faces"))]
    for p in _others:
        p.start()


_others: list = []


def tearDownModule():
    _cache_patch.stop()
    _settings_patch.stop()
    for p in _others:
        p.stop()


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
        # 18 Dec, the first real walk-past: the camera sent the person event again as the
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
        # 18 Dec: "Just the yard inflatable, nobody around" alerted. Once Claude has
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

    def _blob_clip(self, name: str, x: str) -> Path:
        mp4 = self.tmp / name
        subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
                        f"color=c=0x406040:s=640x360:r=4:d=4[bg];color=c=white:s=36x90:r=4:d=4[b];[bg][b]overlay=x='{x}':y=140",
                        "-pix_fmt", "yuv420p", str(mp4)], check=True)
        return mp4

    def test_crop_follows_movement_at_the_left_edge(self):
        # option 3 (19 Dec): a walker was at the far left,
        # outside the centre square; the crop slides to the movement, one x for the whole event
        mp4 = self._blob_clip("left.mp4", "10+6*n")   # walks right from x=10 to ~100
        f, iw, ih = puffs_cameras.motion_centre(mp4, ["-f", "mp4"])
        self.assertEqual((iw, ih), (640, 360))
        self.assertLess(f, 0.25)
        out = self.tmp / "left"
        with mock.patch.object(puffs_cameras, "log") as lg:
            meta = puffs_cameras.convert(mp4, out, 160)
        self.assertEqual(meta["crop_x"], 0)   # clamped: the square starts at the left edge
        self.assertTrue(any("crop x=0 of 280 (motion)" in str(c) for c in lg.call_args_list))
        # the blob is in the keychain's still: its left part is bright where the blob walked
        grey = subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(out / "still.jpg"), "-vf",
                               "scale=16:16,format=gray", "-f", "rawvideo", "-"], capture_output=True, check=True).stdout
        self.assertGreater(max(grey[16 * 7: 16 * 9][:4] + grey[16 * 8: 16 * 9][:4]), 120)
        self.assertTrue((out / "f0.jpg").is_file())   # Claude still gets the uncropped frames
        w = int(subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width",
                                "-of", "csv=p=0", str(out / "f0.jpg")], capture_output=True, text=True).stdout.strip() or 0)
        self.assertEqual(w, 640)

    def test_no_movement_keeps_the_centre(self):
        mp4 = self._blob_clip("still.mp4", "300")   # nothing moves
        f, iw, ih = puffs_cameras.motion_centre(mp4, ["-f", "mp4"])
        self.assertIsNone(f)
        meta = puffs_cameras.convert(mp4, self.tmp / "mid", 160)
        self.assertEqual(meta["crop_x"], 140)   # (640 - 360) / 2

    def test_crop_follows_movement_at_the_right_edge(self):
        mp4 = self._blob_clip("right.mp4", "590-6*n")
        f, _, _ = puffs_cameras.motion_centre(mp4, ["-f", "mp4"])
        self.assertGreater(f, 0.75)
        self.assertEqual(puffs_cameras.convert(mp4, self.tmp / "right", 160)["crop_x"], 280)

    def test_a_camera_can_always_show_its_right_side(self):   # 29 Dec: half of one view is blocked
        mp4 = self._blob_clip("tarp.mp4", "10+6*n")            # what moves is at the far left
        meta = puffs_cameras.convert(mp4, self.tmp / "fixed", 160, crop="right")
        self.assertEqual((meta["crop_x"], meta["crop_f"], meta["frames"]), (280, 1.0, 16))
        want = self.tmp / "want.jpg"                           # the still is that very square, not stretched
        n = puffs_cameras.STILL_PX
        subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(mp4), "-vf", f"crop=360:360:280:0,scale={n}:{n}:flags=area,unsharp=5:5:0.6",
                        "-frames:v", "1", "-q:v", "3", str(want)], check=True)
        self.assertEqual((self.tmp / "fixed" / "still.jpg").read_bytes(), want.read_bytes())
        self.assertEqual(puffs_cameras.convert(mp4, self.tmp / "asked", 160, crop="up")["crop_x"], 0)   # no such side: as before
        cams = puffs_cameras.Cameras({"cameras": {"crop": {"Side Gate": "right", "Porch": "sideways"}}}, None, google=mock.Mock())
        self.assertEqual(cams.crop, {"side gate": "right"})
        src = Path(puffs_cameras.__file__).read_text()
        self.assertIn('crop=self.crop.get(place.lower(), "")', src)   # every event's pictures

    def test_old_alert_gets_a_still_from_its_frames(self):
        # 18 Dec: an alert cached before the still existed showed a black square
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
        self.assertTrue((out / "still.jpg").is_file())   # the alert's one sharp picture (18 Dec)
        self.assertEqual((out / "frames.rgb565").stat().st_size, 10 * 224 * 224 * 2)
        # the keychain plays JPEG frames (18 Dec: raw frames were ~0.5 fps over Wi-Fi)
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
            # the clip in one answer (31 Dec): how many, then each frame's length and its JPEG
            whole = b"".join(c.frames_from("out", 0))
            self.assertEqual(whole[:6], b"PCF1" + (10).to_bytes(2, "little"))
            at, got = 6, []
            while at < len(whole):
                k = int.from_bytes(whole[at:at + 4], "little")
                got.append(whole[at + 4:at + 4 + k])
                at += 4 + k
            self.assertEqual(got, [j.read_bytes() for j in jpgs])
            self.assertEqual(len(c.frames_from("out", 7)), 1 + 3)   # cut short: the rest
            for eid, i in (("out", 10), ("out", -1), ("../x", 0), ("none", 0)):
                self.assertIsNone(c.frames_from(eid, i))
            (out / "meta.json").rename(out / "m")   # still being made: nothing yet, never a short clip
            self.assertIsNone(c.frames_from("out", 0))
            (out / "m").rename(out / "meta.json")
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

    def test_convert_alert_part_first(self):
        # 19 Dec (always faster): what the alert needs comes back first, the raw
        # frames, H.264 clip and GIF follow on a thread
        import threading
        gate = threading.Event()
        real = puffs_cameras.subprocess.run
        def run(argv, **kw):
            if any(str(a).endswith((".part", ".gif")) for a in argv):
                gate.wait(10)   # hold the background half until the fast half is checked
            return real(argv, **kw)
        out = self.tmp / "fast"
        with mock.patch.object(puffs_cameras.subprocess, "run", side_effect=run):
            meta = puffs_cameras.convert(self.mp4, out, 160, rest_in_background=True)
            self.assertEqual(meta["frames"], 10)
            for name in ("still.jpg", "j09.jpg", "thumb.rgb565", "thumbs.rgb565", "f2.jpg", "meta.json"):
                self.assertTrue((out / name).is_file(), name)
            self.assertFalse((out / "clip.h264").exists())
            gate.set()
            t = next(t for t in threading.enumerate() if t.name == "convert-fast")
            t.join(30)
        self.assertEqual((out / "frames.rgb565").stat().st_size, 10 * 160 * 160 * 2)
        self.assertEqual((out / "clip.h264").read_bytes()[:4], b"\x00\x00\x00\x01")
        self.assertTrue((out / "preview.gif").read_bytes().startswith(b"GIF89a"))
        self.assertFalse(list(out.glob("*.part")))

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
        # 18 Dec: the driveway camera's clip was called "the back patio"
        self.assertIn("never name the spot", puffs_cameras.DESCRIBE)
        self.assertNotIn("porch", puffs_cameras.DESCRIBE.split("Then one short detail")[0])

    def test_google_person_wins_over_a_late_frame(self):
        # owner's card 18 Dec (Google's label is trusted): a 1:19:17 walk-by, live view at 1:19:44
        # showed only the car, and the alert said "Car pulled up". Google's person wins; the card
        # carries Nest's own time, not the Mac's.
        cache = self.tmp / "cache"
        w_tmp = self.tmp / "watch2.json"
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache), \
             mock.patch.object(puffs_watch, "STATE_PATH", w_tmp), \
             mock.patch.object(puffs_cameras, "describe", side_effect=lambda imgs, *a, **k: {
                 "line": "Car pulled up on the driveway", "detail": "", "kind": "vehicle", "carrier": "",
                 "package": False} if imgs else {"line": "Person at the driveway", "detail": "", "kind": "visitor",
                                                 "carrier": "", "package": False, "known": ""}):
            watcher = puffs_watch.Watcher({})
            cams = puffs_cameras.Cameras({"cameras": {"size": 160}}, watcher, google=mock.Mock())
            t = cams.now()
            ts = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(t - 37))
            rec = cams.handle({"session": "s9", "device": DEV, "where": "1. Driveway camera", "kinds": ["person"],
                               "ts": ts}, mp4=self.mp4)
            self.assertEqual(rec["skipped"], "")
            self.assertEqual(rec["line"], "Person at the driveway")
            item = watcher.summary()["items"][0]
            # Google saw a person, the frames a car: Google's words stay the headline
            self.assertEqual((item["title"], item["question"]), ("Person at the driveway", "Driveway"))
            self.assertLess(abs(item["at"] - (t - 37)), 3)

    def test_headline_is_claudes_line_capped_and_no_picture_kept(self):
        # 19 Dec: one headline (what happened), where underneath, said once
        cache = self.tmp / "cache"
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache), \
             mock.patch.object(puffs_watch, "STATE_PATH", self.tmp / "watch-title.json"), \
             mock.patch.object(puffs_cameras, "in_quiet", return_value=False):
            watcher = puffs_watch.Watcher({})
            cams = puffs_cameras.Cameras({"cameras": {"size": 160}}, watcher, google=mock.Mock())
            cams.poke = mock.Mock()
            cams.notes.shown_people = lambda: []
            long = "A delivery driver in a brown uniform left two boxes on the porch steps"
            with mock.patch.object(puffs_cameras, "describe", return_value={
                    "line": long, "detail": "", "kind": "delivery", "carrier": "UPS", "package": True, "known": ""}):
                cams.handle({"session": "t1", "device": DEV, "where": "2. Front Yard Camera", "kinds": ["person"]},
                            mp4=self.mp4)
            item = watcher.summary()["items"][0]
            self.assertEqual(item["title"], long[:39].rstrip() + "\u2026" if len(long) > 40 else long)
            self.assertLessEqual(len(item["title"]), 40)
            self.assertEqual(item["question"], "Front Yard")
            self.assertNotIn("Person at", item["title"])
            # no picture: the plain words, "no picture" under it as before
            with mock.patch.object(puffs_cameras, "describe", return_value={
                    "line": "", "detail": "", "kind": "visitor", "carrier": "", "package": False, "known": ""}):
                cams.live_at.clear()
                cams.handle({"session": "t2", "device": DEV + "x", "where": "1. Driveway camera", "kinds": ["person"]})
            item = [i for i in watcher.summary()["items"] if i["source"] == "Driveway"][0]
            self.assertEqual((item["title"], item["question"]), ("Person at the driveway", "Driveway \u00b7 no picture"))

    def test_words_first_then_still_then_claude(self):
        # the sharp still comes first, live on a tap (18 Dec, camera-still-live.png): the alert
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
                rec = cams.handle({"session": "w1", "device": DEV, "where": "1. Driveway camera", "kinds": ["person"]},
                                  mp4=self.mp4)
            self.assertEqual(seen[0], [("Person at the driveway", "Driveway")])   # before Claude looked
            self.assertGreaterEqual(cams.poke.call_count, 2)
            self.assertTrue(cams.still_jpg(rec["id"]).startswith(b"\xff\xd8"))
            item = watcher.summary()["items"][0]
            self.assertEqual((item["title"], item["question"]), ("Someone carrying a box", "Driveway"))   # once Claude looked (19 Dec)
            with mock.patch.object(puffs_cameras, "describe", return_value={
                    "line": "Just the yard", "detail": "", "kind": "nothing", "carrier": "", "package": False}):
                cams.looks.clear()
                rec2 = cams.handle({"session": "w2", "device": DEV + "2", "where": "2. Front Yard Camera", "kinds": ["person"]},
                                   mp4=self.mp4)
            self.assertEqual(rec2["skipped"], "nothing")
            self.assertEqual([i["source"] for i in watcher.summary()["items"]], ["Driveway"])   # taken back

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
            # the card (18 Dec): what happened, then where and one detail, no repeats
            # camera-still-live.png (18 Dec): Google's words as the headline, Claude's line second
            # 19 Dec: what happened is the headline, where is the line under it
            self.assertEqual(items[0]["title"], "UPS driver dropped off a package")
            self.assertEqual(items[0]["question"], "Front door")
            self.assertEqual(items[0]["source"], "Front door")
            puffs_cameras.wait_converts()   # the raw frames come on a thread after the alert part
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
                 "line": "Someone at the driveway", "kind": "visitor", "carrier": "", "package": False}):
            cams = puffs_cameras.Cameras({"cameras": {}}, None, google=g)
            s = cams.sessions.add(puffs_cameras.parse_event(msg(PERSON)))
            cams._snap(s)
            g.snapshot.assert_called_once_with(DEV, "x")
            ready = cams.sessions.ready()   # no 12 s wait for a clip that never comes
            self.assertEqual(len(ready), 1)
            rec = cams.handle(dict(ready[0], where="Driveway"))
            self.assertEqual(rec["frames"], 1)
            puffs_cameras.wait_converts()   # the raw frames come on a thread after the alert part
            self.assertEqual(len(cams.frame(rec["id"], 0)), 288 * 288 * 2)
            t = cams.thumb(rec["id"])   # the card's picture, corners baked in the card's grey
            self.assertEqual(len(t), 72 * 72 * 2)
            self.assertEqual(t[:2], t[(72 * 72 - 1) * 2:])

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
        g.device_name.return_value = "Driveway"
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
            rec = c.handle({"session": "s1", "device": DEV, "kinds": ["person"], "where": "Driveway"})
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
            c.flush_pokes()
        req = op.open.call_args[0][0]
        self.assertEqual(req.full_url, "http://puffs.local/api/show")
        self.assertEqual(req.data, b"camera c1234abcd")
        with mock.patch("puffs_sync._NO_REDIRECT") as op:
            c.poke("../x")
        op.open.assert_not_called()

    def test_poke_never_holds_up_the_caller_and_keeps_order(self):
        # 19 Dec: a slow /api/show kept the live view 5 s behind a black screen
        import threading
        c = puffs_cameras.Cameras({"cameras": {}, "device": "http://puffs.local", "token": "t"}, None, google=mock.Mock())
        gate, sent = threading.Event(), []
        def slow(req, timeout):
            gate.wait(5)
            sent.append(req.data)
            return mock.Mock(read=lambda: b"")
        with mock.patch("puffs_sync._NO_REDIRECT") as op:
            op.open.side_effect = slow
            t = time.monotonic()
            c.poke("cfirst")
            c.poke("csecond")
            self.assertLess(time.monotonic() - t, 0.5)   # back at once, the keychain still answering
            self.assertEqual(c.poked[0], "csecond")      # pending() sees it at once too
            gate.set()
            c.flush_pokes()
        self.assertEqual(sent, [b"camera cfirst", b"camera csecond"])

    def test_poke_failure_is_logged(self):
        c = puffs_cameras.Cameras({"cameras": {}, "device": "http://puffs.local", "token": "t"}, None, google=mock.Mock())
        with mock.patch("puffs_sync._NO_REDIRECT") as op, mock.patch.object(puffs_cameras, "log") as lg:
            op.open.side_effect = OSError("No route to host")
            c.poke("cabc")
            c.flush_pokes()
        self.assertTrue(any("keychain not told about cabc" in str(x) for x in lg.call_args_list))


class AppTest(unittest.TestCase):
    """The Cameras app (mockup cameras-app.png, OK'd 17 Dec): screens 1, 2 and 4."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        g = mock.Mock()
        g._names = {"enterprises/p/devices/a": "1. Driveway camera", "enterprises/p/devices/b": "2. Front Yard Camera"}
        g.device_name.side_effect = lambda d: g._names.get(d, "Camera")
        self.t = [1797573600.0]
        self.c = puffs_cameras.Cameras({"cameras": {"settings_file": str(self.tmp / "s.json")}}, None,
                                       google=g, now=lambda: self.t[0])

    def test_overview(self):
        self.c.recent = [{"id": "c1", "where": "2. Front Yard Camera", "device": "enterprises/p/devices/b",
                          "line": "UPS driver", "skipped": "", "ts": self.t[0] - 120, "frames": 1},
                         {"id": "c2", "where": "1. Driveway camera", "device": "enterprises/p/devices/a",
                          "line": "", "skipped": "family: Sam", "ts": self.t[0] - 60, "frames": 1}]
        o = self.c.overview()
        self.assertEqual([c["name"] for c in o["cameras"]], ["1. Driveway camera", "2. Front Yard Camera"])
        self.assertEqual([c["key"] for c in o["cameras"]], [puffs_cameras.cam_key("enterprises/p/devices/" + x) for x in "ab"])
        self.assertEqual([e["id"] for e in o["today"]], ["c1"])   # family never listed, only counted
        self.assertEqual(o["family_hidden"], 1)

    def test_deliveries_only_still_lists_the_day(self):   # Today must not say "Nothing yet today" when events were held back
        self.c.set_setting("deliveries_only", True)
        self.c.recent = [{"id": "c3", "where": "1. Driveway camera", "device": "enterprises/p/devices/a",
                          "line": "Someone walked through", "skipped": puffs_cameras.DELIVERIES_ONLY, "ts": self.t[0] - 30, "frames": 1},
                         {"id": "c4", "where": "1. Driveway camera", "device": "enterprises/p/devices/a",
                          "line": "x", "skipped": "muted", "ts": self.t[0] - 40, "frames": 1},
                         {"id": "c5", "where": "1. Driveway camera", "device": "enterprises/p/devices/a",
                          "line": "", "skipped": "family: Sam", "ts": self.t[0] - 50, "frames": 1}]
        o = self.c.overview()
        self.assertEqual([e["id"] for e in o["today"]], ["c3"])            # Today isn't empty; family and muted stay out
        self.assertEqual(set(o["today"][0]), {"id", "where", "line", "at", "pic"})   # the rows 44f209e already draws
        self.assertEqual(o["family_hidden"], 1)
        self.c.recent = [dict(self.c.recent[0], id=f"c{i}", ts=self.t[0] - i) for i in range(20)]
        self.assertEqual(len(self.c.overview()["today"]), 8)                 # the same 8-row limit

    def test_mute_one_camera_and_pause_all(self):
        self.assertTrue(self.c.set_mute(0, 60))
        self.assertFalse(self.c.set_mute(9, 60))
        self.assertEqual(self.c.overview()["cameras"][0]["muted_min"], 60)
        self.c.pause(60)
        self.assertEqual(self.c.overview()["paused_min"], 60)

    def test_mutes_to_and_from_puffs(self):   # the newest stands (31 Dec); every order of the two: tests/host/test_cam_own.py
        now, a, b = int(self.t[0]), *(puffs_cameras.cam_key("enterprises/p/devices/" + x) for x in "ab")
        self.assertEqual(self.c.mutes_out(), {})
        self.assertEqual(self.c.take_mutes({a: [now + 600, now - 5], "p": [0, now - 9]}), {a: [now + 600, now - 5], "p": [0, now - 9]})
        self.assertEqual((self.c.muted("enterprises/p/devices/a"), self.c.muted("enterprises/p/devices/b")), (True, False))
        self.c.set_mute(0, 0)
        self.c.take_mutes({a: [now + 600, now - 5]})           # older than the one here
        self.assertFalse(self.c.muted("enterprises/p/devices/a"))
        self.c.take_mutes({a: [now + 600, now]})               # the same second: Puffs'
        self.assertTrue(self.c.muted("enterprises/p/devices/a"))
        self.c.mute()                                          # "Stop watching"
        self.assertEqual(self.c.mutes_out()["p"], [now + 3600, now])
        self.t[0] += 3601
        self.assertFalse(self.c.muted("enterprises/p/devices/b"))
        self.c.take_mutes({"p": [puffs_cameras.FOREVER, now + 9]})
        self.assertTrue(self.c.muted("enterprises/p/devices/b"))
        body = {"tasks": [], "mutes": {k: [puffs_cameras.FOREVER, now] for k in ("p", *(puffs_cameras.cam_key(str(i)) for i in range(8)))}}
        self.assertLess(len(json.dumps(body["mutes"])), 400)   # a check-in's answer is 2 KB at the most on Puffs (mac_status.c BODY_MAX)
        self.assertNotIn(b, self.c.mutes_out())

    def test_settings_saved_privately(self):
        self.assertTrue(self.c.set_setting("deliveries_only", True))
        self.assertFalse(self.c.set_setting("evil", True))
        f = self.tmp / "s.json"
        self.assertEqual(f.stat().st_mode & 0o777, 0o600)
        self.assertTrue(json.loads(f.read_text())["deliveries_only"])

    def test_quiet_hours_no_full_screen(self):
        self.assertTrue(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 23, 30, 0, 0, 0, -1))))
        self.assertFalse(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 9, 0, 0, 0, 0, -1))))
        self.assertTrue(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 21, 30, 0, 0, 0, -1))))   # owner
        self.assertFalse(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 21, 29, 0, 0, 0, -1))))
        self.assertTrue(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 6, 59, 0, 0, 0, -1))))
        self.assertFalse(puffs_cameras.in_quiet(time.mktime((2026, 12, 18, 7, 0, 0, 0, 0, -1))))

    def test_bridge_routes(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        for r in ('"/camera/app"', '"/camera/mute"', '"/camera/pause"', '"/camera/settings"', '"/camera/mutes"', 'extras["mutes"] = cameras.mutes_out()'):
            self.assertIn(r, src)


class TeachTest(unittest.TestCase):
    """Tell Puffs (18 Dec, mockup camera-teach.png): one optional button; what you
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
                                              "person": False, "skip": False}
        self.said["that's the mail truck, don't tell me"] = {"teach": True, "label": "Mail truck", "note": "USPS truck",
                                                            "person": False, "skip": True}
        self.assertTrue(self.c.knows("c1"))
        self.assertFalse(self.c.knows("w123"))
        self.assertEqual(self.c.teach("c1", "that's the mail truck"), puffs_cameras.NOTE_SAVED)
        self.assertEqual(self.c.notes.for_claude(), [("mail truck: USPS truck, most days at 11", None)])
        self.assertEqual((self.tmp / "camera-notes.json").stat().st_mode & 0o777, 0o600)
        self.c.teach("c1", "that's the mail truck, don't tell me")
        self.assertEqual(len(self.c.notes.items), 1)   # the same label replaces, newest wins
        self.assertTrue(self.c.notes.find("mail truck")["skip"])

    def test_a_correction_replaces_what_was_misheard(self):
        # 20 Dec: it heard wrong, and a correction had nothing to do with the video any more
        self.said["that's a stranger"] = {"teach": True, "label": "a stranger", "note": "at the mailbox", "person": False}
        fixed = "no, that's Alex (putting right what they said just before: that's a stranger)"
        self.said[fixed] = {"teach": True, "label": "Alex", "note": "lives here", "person": False}
        self.c.teach("c1", "that's a stranger")
        self.assertEqual(self.c.teach("c1", "no, that's Alex", fix="that's a stranger"), puffs_cameras.NOTE_SAVED)
        self.assertEqual([n["label"] for n in self.c.notes.items], ["Alex"])
        self.assertEqual(self.c.about("c1"), '(about the camera video "Someone in a uniform at the mailbox", 2. Front Yard Camera)')
        self.assertEqual(self.c.about("c9"), "")
        a = self.c.asking("c1")   # Claude answers from the alert's words (20 Dec: "I can't see the camera feed")
        self.assertIn('"Someone in a uniform at the mailbox"', a)
        self.assertIn("just watched that video", a)
        self.assertEqual((a[0], a[-1], a.count("(")), ("(", ")", 1))
        self.assertEqual(self.c.asking("c9"), "")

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
                                                  "skip": False}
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
        self.assertEqual(puffs_cameras.short_where("1. Driveway camera"), "Driveway")
        self.assertEqual(puffs_cameras.short_where("2. Front Yard Camera"), "Front Yard")
        self.assertEqual(puffs_cameras.short_where("Front door"), "Front door")
        self.assertEqual(puffs_cameras.describe([], {}, "1. Driveway camera", ["person"])["line"], "Person at the driveway")

    def test_live_view_cameras(self):
        g = puffs_cameras.Google({})
        g._traits = {"d": {puffs_cameras.LIVE_TRAIT: {"supportedProtocols": ["WEB_RTC"]}}}
        self.assertEqual(g.media("d"), "live")
        g._traits["e"] = {puffs_cameras.IMAGE_TRAIT: {}}
        self.assertEqual(g.media("e"), "image")

    def test_live_view_frames_become_a_clip(self):
        # 18 Dec: the cameras only have a live view; 2.5 s at 10 fps becomes the clip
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
        self.assertEqual(meta["frames"], len(puffs_cameras.LIVE_AT))   # a still + a few for Claude (18 Dec)
        self.assertTrue((folder / "still.jpg").is_file())
        self.assertEqual(len(puffs_cameras.LIVE_AT), 25)   # smooth: 10 a second (18 Dec)
        size = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "stream=width", "-of", "csv=p=0",
                               str(folder / "j00.jpg")], check=True, capture_output=True, text=True).stdout.strip()
        self.assertEqual(size, str(puffs_cameras.ALERT_PX))   # the clip fills the round screen (19 Dec)

    def test_live_view_tries_twice(self):
        # 18 Dec: the helper timed out connecting once; a second, fresh stream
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
        # 18 Dec: Wi-Fi off while resting on battery; it asks every 5 minutes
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

    def test_an_alert_taken_back_doesnt_hide_the_one_before(self):
        # 21 Dec: a real alert, then 45 s later one that was dropped; the dot's check saw neither
        self.c.settings["quiet"] = False
        self.c.cfg = {}
        for eid in ("creal1", "cdrop2", "cdrop3"):
            self.c.poke(eid)
        self.c.poke("cdrop3")                                    # its picture: still the same one
        self.c.unpoke("cdrop2")
        self.assertEqual(self.c.pending()["id"], "cdrop3")
        self.c.unpoke("cdrop3")
        self.assertEqual(self.c.pending()["id"], "creal1")
        self.c.unpoke("creal1")
        self.assertEqual(self.c.pending(), {})
        src = (Path(__file__).resolve().parents[1] / "puffs_cameras.py").read_text()
        self.assertIn("self.watcher.remove_camera_alert(eid)\n            self.unpoke(eid)", src)

    def test_bridge_hook(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_bridge.py").read_text()
        self.assertIn("cameras.teach(about, question)", src)


    def test_a_tell_puffs_call_gpt_never_noted_leaves_exactly_one_note(self):
        """Few notes were kept in calls about an alert. The after-call fallback, on the real notes
        file: words but no video_note leave one note (one, also if run again); a plain question leaves none; no words
        heard says so. One count-only line per call."""
        import puffs_live_memory as mem
        self.said["That was the meter reader checking the gas meter"] = {"teach": True, "label": "meter reader", "note": "checks the gas meter",
                                                       "person": False, "skip": False}
        self.said["who is that?"] = {"teach": False}

        def call(said):
            on = mem.About({}, "")
            on.eid, on.cameras = "c1", self.c
            on.keep_unnoted(said)
            return on.tell_line()

        line = call([["you", "That was the meter reader "], ["you", "checking the gas meter"], ["puffs", "Okay."]])
        self.assertEqual(line, "tell puffs (Mac): your turns 2, notes in the call 0, kept after the call")
        on_disk = json.loads((self.tmp / "camera-notes.json").read_text())["notes"]
        self.assertEqual([(n["event"], n["skip"]) for n in on_disk], [("c1", False)])
        call([["you", "That was the meter reader checking the gas meter"]])                 # the same said again: still one
        self.assertEqual(len(json.loads((self.tmp / "camera-notes.json").read_text())["notes"]), 1)
        self.assertEqual(call([["you", "who is that?"]]), "tell puffs (Mac): your turns 1, notes in the call 0, a question: nothing kept")
        self.assertEqual(call([["puffs", "Hi."]]), "tell puffs (Mac): your turns 0, notes in the call 0, no words heard: nothing to keep")
        self.assertEqual(len(json.loads((self.tmp / "camera-notes.json").read_text())["notes"]), 1)
        link = (Path(__file__).resolve().parents[1] / "puffs_live_link.py").read_text()
        self.assertIn("line = on.tell_line() if on is not None else None", link)
        self.assertIn('n["tell_puffs"] = on.outcome', link)   # on the call's live-calls.jsonl entry


class ClipInOneAnswer(unittest.TestCase):
    """31 Dec: GET /camera/frame?..&f=jpg&all=1, as the keychain asks it: signed, the answer sealed."""

    def test_sealed_and_an_older_keychain(self):
        import http.client
        import http.server
        import threading
        import puffs_away
        import puffs_bridge
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from test_away import Client
        token = "made-up-" * 3
        key = puffs_away.home_key(token)
        cams = mock.Mock()
        jpgs = [b"\xff\xd8" + bytes([k]) * (20000 + k) for k in range(25)]
        parts = [b"PCF1\x19\x00"] + [len(j).to_bytes(4, "little") + j for j in jpgs]
        cams.frames_from = lambda eid, i: parts if i == 0 else None
        cams.frame_jpg = lambda eid, i: jpgs[i]
        plain = puffs_bridge.make_handler(dict(puffs_bridge.BRIDGE_DEFAULTS, token=token), mock.Mock(), cameras=cams)
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), puffs_away.home_handler(plain, puffs_away.Guard(key)))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        try:
            time.sleep(1.1)   # signatures must be newer than the start

            def get(path):
                cl = Client(key, "GET", path, False)
                c = http.client.HTTPConnection("127.0.0.1", srv.server_port, timeout=10)
                c.request("GET", path, headers={"X-Puffs-Auth": cl.header})
                r = c.getresponse()
                body = r.read()
                c.close()
                return r.status, cl.open(r.status, body)
            base = "/camera/frame?id=c1&f=jpg&i="
            self.assertEqual(get(base + "0&all=1"), (200, b"".join(parts)))
            self.assertEqual(get(base + "25&all=1")[0], 404)
            self.assertEqual(get(base + "3"), (200, jpgs[3]))   # a Puffs from before: one frame
        finally:
            srv.shutdown()
            srv.server_close()


class ClipsAreSafe(unittest.TestCase):
    """18 Dec: a Front Yard alert had no video. Its clip was made, then a test run
    wiped the real clip folder, and a bridge restart forgot the event."""

    def test_tests_never_touch_the_real_clip_folder(self):
        self.assertNotEqual(puffs_cameras.CACHE_DIR, REAL_CACHE)
        self.assertNotIn(str(Path.home()), str(puffs_cameras.CACHE_DIR))

    def test_tests_never_read_the_real_switches(self):
        self.assertNotIn(".config/puffs", puffs_cameras.SETTINGS_FILE)
        self.assertEqual(puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock()).settings, puffs_cameras.SETTINGS)

    def test_recent_events_survive_a_restart(self):
        cache = Path(tempfile.mkdtemp()) / "cameras"
        with mock.patch.object(puffs_cameras, "CACHE_DIR", cache):
            cache.mkdir()
            (cache / "abc123").mkdir()
            a = puffs_cameras.Cameras({"cameras": {}}, None, google=mock.Mock())
            a.recent = [{"id": "abc123", "where": "Front Yard"}, {"id": "gone99", "where": "Driveway"}]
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
            got = puffs_cameras.parse_teach("that was me and the kids", "Person at the driveway", "Driveway", {})
        self.assertEqual(got, {"label": "me", "people": []})
        self.assertEqual(client.messages.create.call_count, 2)
        self.assertIn("stop end_turn", log.call_args_list[0].args[0])
        self.assertEqual(client.messages.create.call_args_list[0].kwargs["thinking"], {"type": "disabled"})
        second = client.messages.create.call_args_list[1].kwargs["messages"]
        self.assertEqual(second[-1]["role"], "user")

    def test_gives_up_after_two_and_falls_back(self):
        client, patch = self._fake("", "still nothing")
        with patch, mock.patch.object(puffs_cameras, "log"):
            self.assertIsNone(puffs_cameras.parse_teach("hi", "Person", "Driveway", {}))
        self.assertEqual(client.messages.create.call_count, 2)   # never more than two calls ($5 budget)


class BackgroundExtrasArePartFiles(unittest.TestCase):
    """The background thread writes each extra as .part and renames it when whole, so a crash
    never leaves a half file under a name the bridge serves (clip.h264, frames.rgb565)."""

    def test_every_extra_is_written_as_part_then_renamed(self):
        src = Path(puffs_cameras.__file__).read_text()
        rest = src[src.index("    def rest() -> None:"):src.index("    if rest_in_background:")]
        for name in ("frames.rgb565", "clip.h264", "preview.gif"):
            self.assertIn(f'str(out / "{name}.part")', rest)
            self.assertIn(f'(out / "{name}.part").replace(out / "{name}")', rest)


@unittest.skipUnless(shutil.which("ffmpeg"), "needs ffmpeg")
class LateLiveTry(unittest.TestCase):
    """19 Dec: the Front Yard live view failed twice (TimeoutError, then
    MediaStreamError) and the player opened on a dark square. Now one more try LIVE_RETRY_S later, in
    the background; a picture it gets goes through the same face check first, then fills in the
    alert and tells the keychain again. Temp cache only."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        p = mock.patch.object(puffs_cameras, "CACHE_DIR", self.tmp / "cache")
        p.start()
        self.addCleanup(p.stop)
        self.mp4 = self.tmp / "clip.mp4"
        subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc=size=640x480:rate=4",
                        "-frames:v", "10", "-pix_fmt", "yuv420p", str(self.mp4)], check=True)
        self.w = mock.Mock()
        self.c = puffs_cameras.Cameras({"cameras": {"size": 160, "settings_file": str(self.tmp / "s.json"),
                                                    "notes_file": str(self.tmp / "camera-notes.json"),
                                                    "faces_dir": str(self.tmp / "faces")}}, self.w, google=mock.Mock())
        self.c.settings.update(fullscreen=True, quiet=False, hide_family=True, deliveries_only=False)
        self.c.notes.shown_people = lambda: set()
        self.c.faces.who = mock.Mock(return_value=[])
        self.c.poke = mock.Mock()
        self.lives = []
        def live(device, folder, t=None, failed=None, again=False):
            self.lives.append(again)
            if again and self.late_ok:
                return self.mp4
            failed["live"] = True
            return None
        self.c._live = live
        self.late_ok = True
        self.ev = {"session": "fy1", "device": "enterprises/p/devices/fy", "where": "1. Driveway camera",
                   "kinds": ["person"], "live": True}
        self.addCleanup(puffs_cameras.wait_converts)

    def first(self):
        with mock.patch.object(puffs_cameras.threading, "Timer") as timer, \
             mock.patch.object(puffs_cameras, "describe", return_value={"line": "", "detail": "", "kind": "visitor",
                                                                        "carrier": "", "package": False}):
            rec = self.c.handle(dict(self.ev))
        self.assertFalse(rec["clip"])
        self.assertEqual(timer.call_args.args[0], puffs_cameras.LIVE_RETRY_S)
        self.assertEqual(puffs_cameras.LIVE_RETRY_S, 20)
        fn, (late,) = timer.call_args.args[1], timer.call_args.args[2]
        self.assertTrue(late["retry"])
        self.assertTrue(timer.return_value.daemon)
        self.w.reset_mock()
        self.c.poke.reset_mock()
        return fn, late

    def test_a_late_picture_fills_in_the_alert_and_pokes_again(self):
        fn, late = self.first()
        with mock.patch.object(puffs_cameras.threading, "Timer") as timer, \
             mock.patch.object(puffs_cameras, "describe", return_value={"line": "A person at the gate", "detail": "",
                                                                        "kind": "visitor", "carrier": "", "package": False}):
            fn(late)
        timer.assert_not_called()   # only one late try, ever
        self.assertEqual(self.lives, [False, True])
        adds = self.w.add_camera_alert.call_args_list
        self.assertEqual(len(adds), 1)   # no second words-first alert
        self.assertTrue(adds[0].kwargs["clip"])
        self.assertEqual(adds[0].args[2], "A person at the gate")
        self.c.poke.assert_called_once()
        self.c.faces.who.assert_called()
        self.assertTrue(self.c.recent[0]["clip"])

    def test_family_on_the_late_picture_takes_the_alert_back(self):
        fn, late = self.first()
        self.c.faces.who.return_value = ["Grandma"]
        with mock.patch.object(puffs_cameras, "describe") as d:
            fn(late)
        d.assert_not_called()   # family pictures never go to Claude
        self.w.add_camera_alert.assert_not_called()
        self.c.poke.assert_not_called()
        self.w.remove_camera_alert.assert_called_once()

    # 21 Dec: GPT may get the pictures. The same rule for both: the face check on the Mac comes first
    def one_clip(self, names=(), failed=False, kinds=("person",)):
        """One event with a clip, down to the real call to a model. -> what happened, in order"""
        import puffs_llm
        did = []
        def who(stills):
            did.append(f"faces {len(stills)}")
            self.c.faces.failed = failed
            return list(names)
        def client(pictures=False, **kw):
            did.append("pictures to a model" if pictures else "words to a model")
            raise RuntimeError("no network in a test")
        self.c.faces.who = who
        self.c._live = lambda *a, **k: self.mp4
        with mock.patch.object(puffs_llm, "client", client):
            rec = self.c.handle({**self.ev, "kinds": list(kinds)})
        return did, rec

    def test_the_face_check_comes_before_any_picture_leaves_the_mac(self):
        did, _ = self.one_clip()
        self.assertEqual(did, ["faces 3", "pictures to a model"])

    def test_family_pictures_go_to_no_model_and_make_no_alert(self):
        did, rec = self.one_clip(names=["Grandma"])
        self.assertEqual(did, ["faces 3"])
        self.assertEqual(rec["skipped"], "family: Grandma")

    def test_a_face_check_that_fails_keeps_the_picture_on_the_mac(self):
        did, rec = self.one_clip(failed=True)
        self.assertEqual(did, ["faces 3"])
        self.assertEqual(rec["skipped"], "")         # still an alert, in Google's words

    def test_the_face_check_says_when_it_could_not_look(self):
        (self.tmp / "faces" / "Grandma").mkdir(parents=True)
        f = puffs_cameras.Faces(self.tmp / "faces")
        f.helper = mock.Mock()
        f.helper.call.return_value = {"seen": []}
        self.assertEqual((f.who([self.mp4]), f.failed), ([], False))
        f.helper.call.side_effect = puffs_cameras.CameraError("it stopped")
        self.assertEqual((f.who([self.mp4]), f.failed), ([], True))
        f.helper = f.lib = None                      # set up once, and now it doesn't start
        self.assertEqual((f.who([self.mp4]), f.failed), ([], True))
        f.folder = self.tmp / "none"                 # no family faces on this Mac: nothing to check
        self.assertEqual((f.who([self.mp4]), f.failed), ([], False))

    def test_a_late_try_that_fails_too_leaves_the_alert_as_it_was(self):
        fn, late = self.first()
        self.late_ok = False
        with mock.patch.object(puffs_cameras.threading, "Timer") as timer, mock.patch.object(puffs_cameras, "log") as lg:
            fn(late)
        timer.assert_not_called()
        self.w.add_camera_alert.assert_not_called()
        self.w.remove_camera_alert.assert_not_called()
        self.c.poke.assert_not_called()
        self.assertTrue(any("still no picture" in str(x) for x in lg.call_args_list))

    def test_live_view_late_try_is_one_attempt_past_the_gap(self):
        src = (Path(__file__).resolve().parents[1] / "puffs_cameras.py").read_text()
        self.assertIn("for attempt in ((3,) if again else (1, 2)):", src)
        self.assertIn("if not again and self.now() - self.live_at.get(device, -1e9) < LIVE_GAP_S:", src)
