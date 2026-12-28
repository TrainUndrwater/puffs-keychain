"""26 Dec, night: an install over Wi-Fi was turned down with "no memory" because Music was left open (docked, in
the Z's, PSRAM's largest block 108 KB; the fetch needs one 128 KB piece). Resting, Puffs now closes the open app as a
pull down would and tries once more. Never in use, and closing Music sends nothing to the speakers."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda f: (FW / f).read_text()


def body(src, sig):
    i = src.index(sig)
    j = src.index("{", i)
    depth = 0
    for k in range(j, len(src)):
        depth += {"{": 1, "}": -1}.get(src[k], 0)
        if depth == 0:
            return src[j:k + 1]
    raise AssertionError(sig)


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "r.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "ota_retry_logic.c")], check=True)
        f = ctypes.CDLL(str(so)).ota_mem_retry_ok
        f.argtypes = [ctypes.c_bool, ctypes.c_int64] + [ctypes.c_bool] * 7
        f.restype = ctypes.c_bool
        cls.f = f

    def ok(self, **kw):
        a = dict(awake=False, idle=10 * 60 * 1000, usb=True, app=True, talk=False, live=False, cam=False, note=False,
                 tried=False)
        a.update(kw)
        return self.f(*a.values())

    def test_RestingDockedWithAnAppOpen(self):
        self.assertTrue(self.ok())
        self.assertTrue(self.ok(idle=2 * 60 * 1000))

    def test_NeverInUse(self):
        self.assertFalse(self.ok(awake=True))           # the screen up
        self.assertFalse(self.ok(idle=30 * 1000))        # touched half a minute ago
        self.assertFalse(self.ok(talk=True))             # an ask or its answer
        self.assertFalse(self.ok(live=True))             # a call
        self.assertFalse(self.ok(cam=True))              # the camera player or a clip
        self.assertFalse(self.ok(note=True))             # a note recording

    def test_OnceOnlyOnTheChargerWithSomethingToClose(self):
        self.assertFalse(self.ok(tried=True))
        self.assertFalse(self.ok(usb=False))
        self.assertFalse(self.ok(app=False))


class WiredIn(unittest.TestCase):
    def test_OtaRetriesOnceAfterTheClose(self):
        o = rd("ota.c")
        pull = body(o, "static void pull_task(void *arg)")
        self.assertIn("if (!buf && rest_close_for_room()) {", pull)
        self.assertEqual(pull.count("take_bufs(&buf, &buf2, &chunk);"), 1)   # the one retry (28 Dec: the first is ota_face_take)
        self.assertEqual(pull.count("ota_face_take("), 1)
        r = body(o, "static bool rest_close_for_room(void)")
        self.assertIn("ota_mem_retry_ok(app_screen_awake(), app_idle_ms(), !app_on_battery()", r)
        self.assertIn("!strcmp(s_mem_tried, s_offer)", r)   # once per build
        self.assertIn('use_log("ota: no memory while resting, closing %s and trying once more", app);', r)
        self.assertIn('"ota: app closed, PSRAM largest %u KB: %s"', pull)
        self.assertIn('"ota_retry_logic.c"', rd("CMakeLists.txt"))

    def test_MainClosesItOnlyWhileResting(self):
        m = rd("main.c")
        i = m.index("if (ota_take_close()) {")
        blk = m[i:m.index("ota_close_done(resting);", i)]
        self.assertIn("bool resting = talk == TALK_IDLE && (s_screen != SCREEN_AWAKE || ota_close_any());", blk)   # (an install taken: awake too, 27 Dec)
        self.assertIn("if (resting) nav_close_extras();", blk)
        self.assertIn("const char *nav_app_name(void)", rd("nav.c"))


class CloseSendsNothingToTheSpeakers(unittest.TestCase):
    """The close path (nav_close_extras -> panel_close_now -> panel_closed -> music_hidden) must make no Sonos,
    volume, transport or voice call: it only frees pictures and hides the panel."""
    BAD = re.compile(r"\b(sd_\w+|sonos_\w+|voice_\w+|post_job|vp_\w+\(|talk_\w+|audio_\w+|\w*volume\w*\(|\w*transport\w*\()")

    def check(self, src, sig):
        b = body(src, sig)
        hits = [h for h in self.BAD.findall(b)]
        self.assertEqual(hits, [], f"{sig}: {hits}")

    def test_CloseChain(self):
        n = rd("nav.c")
        self.check(n, "void nav_close_extras(void)")
        self.check(n, "static void panel_close_now(void)")
        self.check(n, "static void panel_closed(lv_anim_t *a)")
        m = rd("music.c")
        self.check(m, "void music_hidden(void)")
        for helper in ("static void pc_only(uint32_t key)", "static void jpg_drop(void)", "static void bands_free(void)",
                       "static void pic_free(uint16_t **px, lv_image_dsc_t *d)",
                       "static void pic_keep(uint16_t **px, lv_image_dsc_t *d, uint32_t key, int n)"):
            self.check(m, helper)
        self.check(rd("music_logic.c"), "void music_snooze_start(music_snooze_t *z, bool playing, const char *what)")


if __name__ == "__main__":
    unittest.main()
