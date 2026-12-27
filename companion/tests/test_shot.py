"""A screenshot asked for on the Mac, sent by the keychain at its check-in (owner, 23 Dec 10:57 AM)."""
import struct
import sys
import tempfile
import unittest
from unittest import mock
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import puffs_shot  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]


class Shot(unittest.TestCase):
    def setUp(self):
        puffs_shot._want.clear(); puffs_shot._parts.clear(); puffs_shot._done.clear()

    def strip(self, sid, y, rows, w=4, h=6, colour=0xF800):
        q = {k: [str(v)] for k, v in dict(id=sid, y=y, rows=rows, w=w, h=h, stride=w * 2).items()}
        return q, struct.pack("<H", colour) * (w * rows)

    def test_only_when_asked_and_saved_whole(self):
        self.assertIsNone(puffs_shot.wanted())
        self.assertEqual(puffs_shot.part(*self.strip(1, 0, 3))[0], 409)   # nobody asked
        sid = puffs_shot.arm()
        self.assertEqual(puffs_shot.wanted(), sid)
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(puffs_shot.part(*self.strip(sid, 0, 3), out_dir=Path(d)), (200, "ok"))
            self.assertEqual(puffs_shot.part(*self.strip(sid, 3, 3), out_dir=Path(d)), (200, "saved"))
            png = Path(puffs_shot.status()["done"]["path"]).read_bytes()
            self.assertTrue(png.startswith(b"\x89PNG"))
            self.assertEqual(struct.unpack(">II", png[16:24]), (4, 6))
            idat = png[png.index(b"IDAT") + 4:]
            self.assertEqual(zlib.decompress(idat[:struct.unpack(">I", png[png.index(b"IDAT") - 4:png.index(b"IDAT")])[0]])[1:4], b"\xff\x00\x00")
        self.assertIsNone(puffs_shot.wanted())   # once

    def test_a_folder_it_cant_write_is_said_not_raised(self):
        # 23 Dec 11:16: the sandbox (bridge.sb) refused the repo and Application Support; the handler threw and nothing was said
        self.assertIn(".cache/puffs/screens", str(puffs_shot.SCREENS_DIR))
        sid = puffs_shot.arm()
        with tempfile.TemporaryDirectory() as d:
            blocked = Path(d) / "file"
            blocked.write_text("x")
            code, msg = puffs_shot.part(*self.strip(sid, 0, 6, h=6), out_dir=blocked / "sub")
        self.assertEqual((code, msg.split(" ")[0]), (500, "not"))

    def test_bad_strips_refused(self):
        sid = puffs_shot.arm()
        q, body = self.strip(sid, 0, 3)
        self.assertEqual(puffs_shot.part(q, body[:-2])[0], 400)
        q, body = self.strip(sid, 0, 3, w=5000)
        self.assertEqual(puffs_shot.part(q, body)[0], 400)
        self.assertEqual(puffs_shot.part({"id": ["x"]}, b"")[0], 400)

    def test_a_named_screen_only_from_the_list_and_never_at_night(self):
        # owner, 23 Dec 11:25 AM: "a screenshot of that specific screen"; no sound or buzz, never 9:30 PM-7 AM
        from unittest import mock
        with mock.patch.object(puffs_shot, "quiet_hours", return_value=False):
            sid = puffs_shot.arm("pals")
            self.assertTrue(sid)
            self.assertEqual(puffs_shot.screen(), "pals")
            self.assertEqual(puffs_shot.arm("loud"), 0)          # sound tests, perf commands: never
            self.assertEqual(puffs_shot.arm("draw:cat"), 0)
        with mock.patch.object(puffs_shot, "quiet_hours", return_value=True):
            self.assertEqual(puffs_shot.arm("home"), 0)
        import time as _t
        self.assertTrue(puffs_shot.quiet_hours(_t.mktime((2026, 12, 23, 22, 0, 0, 0, 0, -1))))
        self.assertTrue(puffs_shot.quiet_hours(_t.mktime((2026, 12, 23, 6, 59, 0, 0, 0, -1))))
        self.assertFalse(puffs_shot.quiet_hours(_t.mktime((2026, 12, 23, 11, 0, 0, 0, 0, -1))))
        sync = (ROOT / "firmware" / "main" / "sync.c").read_text()
        fw = sync[sync.index("SHOT_SCREENS[] = {"):sync.index("};", sync.index("SHOT_SCREENS[] = {"))]
        self.assertEqual(sorted(x for x in puffs_shot.SCREENS), sorted(fw.split("{", 1)[1].replace('"', "").replace(" ", "").replace("\n", "").split(",")))
        self.assertIn('nav_show("awake");', sync)
        self.assertIn('if (moved) nav_show_lvgl("home");', sync)
        self.assertIn('moved = nav_show_lvgl(s_shot_screen) && strcmp(s_shot_screen, "home");', sync)   # home is opened too

    def test_every_install_ends_with_a_picture(self):
        # owner, 23 Dec 11:25 AM: screenshots are part of deploying, not something they check by hand
        ota = (ROOT / "tools" / "puffs_ota.py").read_text()
        self.assertIn('ap.add_argument("--screens", default="home"', ota)
        self.assertIn("return screens_after(args.screens)", ota)
        self.assertIn('"--via-bridge", "--screen", name', ota)
        self.assertIn('".jpg.b64"', (ROOT / "tools" / "puffs_screen.py").read_text())   # ready to send to the thread

    def test_wired_in(self):
        bridge = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn('shot_id, shot_screen = puffs_shot.offer()', bridge)
        self.assertIn('extras["shot"] = shot_id', bridge)
        self.assertIn('"/shot/part"', bridge)
        self.assertIn('puffs_ota_relay.signed_ok(self.headers, "POST", self.path, False, cfg["token"])', bridge)
        ms = (ROOT / "firmware" / "main" / "mac_status.c").read_text()
        self.assertIn("sync_shot_wanted((long)shot->valuedouble, cJSON_IsString(shot_scr) ? shot_scr->valuestring : \"\");", ms)
        sync = (ROOT / "firmware" / "main" / "sync.c").read_text()
        self.assertIn("if (id == s_shot_done || s_shot_busy || watch_is_night()) return;", sync)   # once, never at night
        self.assertIn('"/shot/part?id=%ld&y=%d&rows=%d&w=%d&h=%d&stride=%d"', sync)
        self.assertIn("--via-bridge", (ROOT / "tools" / "puffs_screen.py").read_text())


    def test_offered_once(self):
        # Puffs crashed taking a Settings picture, and each restart took the same ask again (six resets
        # in two minutes). The bridge hands an ask out at one check-in only; its strips are still taken while it's fresh.
        puffs_shot._want.clear()
        with mock.patch.object(puffs_shot, "quiet_hours", return_value=False):
            sid = puffs_shot.arm("settings")
        self.assertEqual(puffs_shot.offer(), (sid, "settings"))
        self.assertEqual(puffs_shot.offer(), (None, ""))      # the next check-in: nothing
        self.assertEqual(puffs_shot.wanted(), sid)             # still fresh: its strips are still taken
        puffs_shot._want.clear()
        self.assertEqual(puffs_shot.offer(), (None, ""))

    def test_taken_once_across_resets_and_drawn_on_lvgl(self):
        sync = (ROOT / "firmware" / "main" / "sync.c").read_text()
        self.assertIn("static RTC_NOINIT_ATTR long s_shot_done;", sync)   # kept through a panic or restart
        b = sync[sync.index("void sync_shot_wanted("):]
        b = b[:b.index("\n}\n")]
        self.assertLess(b.index("s_shot_done = id;"), b.index("xTaskCreate(shot_task"))   # taken before the picture
        t = sync[sync.index("static void shot_task(void *arg)"):sync.index("void sync_shot_wanted(")]
        # nothing built or drawn on the small shot task: both on LVGL's own (Settings overflowed it)
        self.assertNotIn("shot_strip(scr", t)
        self.assertNotIn(" nav_show(s_shot_screen)", t)
        self.assertIn("shot_strip_lvgl(scr, buf, w, y, rows)", t)
        self.assertIn("lv_async_call(strip_on_lvgl, &j)", sync)
        self.assertIn("lv_async_call(nav_on_lvgl, &j)", sync)
        self.assertIn("uxTaskGetStackHighWaterMark(NULL), SHOT_STACK", t)   # measured on Puffs at every picture
        for caller in ("static esp_err_t h_screen(", "uint32_t sync_screen_crc("):
            c = sync[sync.index(caller):]
            c = c[:c.index("\n}\n")]
            self.assertNotIn("shot_strip(scr", c)
            self.assertIn("shot_strip_lvgl(", c)

    def test_pictures_only_after_marked_good_and_stop_at_a_miss(self):
        ota = (ROOT / "tools" / "puffs_ota.py").read_text()
        good = ota.index('elif state == "good":')
        self.assertGreater(ota.index("return screens_after(args.screens)"), good)   # never before Puffs marks it good
        self.assertEqual(ota.count("screens_after(args.screens)"), 1)
        self.assertIn("if r.returncode != 0 or \"saved\" not in last:", ota)       # one miss: nothing more asked
        self.assertIn("            break\n", ota[ota.index("def screens_after"):])


if __name__ == "__main__":
    unittest.main()


class NotesScreen(unittest.TestCase):
    """Voice notes: the list can be pictured like any screen, a note's own page never."""
    def test_the_list_only(self):
        import puffs_shot
        self.assertIn("notes", puffs_shot.SCREENS)
        self.assertFalse([s for s in puffs_shot.SCREENS if s.startswith("note") and s != "notes"])
