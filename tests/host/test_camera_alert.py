"""Camera alerts full screen (owner, 17 Dec 10:32 PM, mockup camera-alerts-v2.png): the bridge's
picture fills an awake home for 30 s, then slides into the alert stack. No sound, no buzz
(owner, 17 Dec night). cam_alert_logic.c is compiled and run here."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "cam.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "cam_alert_logic.c")], check=True)
        cls.lib = lib = ctypes.CDLL(str(so))
        lib.cam_alert_may_show.argtypes = [ctypes.c_bool] * 5
        lib.cam_alert_may_show.restype = ctypes.c_bool
        lib.cam_alert_parse.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]
        lib.cam_alert_parse.restype = ctypes.c_bool
        lib.cam_alert_ring_deg.argtypes = [ctypes.c_int64, ctypes.c_int]
        lib.cam_alert_pending.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_bool, ctypes.c_int64]

    def test_only_on_a_plain_awake_home(self):
        ok = self.lib.cam_alert_may_show
        self.assertTrue(ok(True, True, False, False, False))
        self.assertFalse(ok(False, True, False, False, False))   # dozing or dark: card only
        self.assertFalse(ok(True, False, False, False, False))   # chat or an app open
        self.assertFalse(ok(True, True, True, False, False))     # an ask or Watching
        self.assertFalse(ok(True, True, False, True, False))     # Music

    def test_parse_the_bridge_poke(self):
        buf = ctypes.create_string_buffer(24)
        self.assertTrue(self.lib.cam_alert_parse(b"camera c1a2b3c4d5", buf, 24))
        self.assertEqual(buf.value, b"c1a2b3c4d5")
        for bad in (b"camera ", b"camera ../x", b"camera a b", b"camera " + b"a" * 21, b"cam c1"):
            self.assertFalse(self.lib.cam_alert_parse(bad, buf, 24), bad)

    def test_a_sleeping_keychain(self):
        # owner, 18 Dec 7:06 AM: plugged in, the alert wakes the screen; on battery it doesn't,
        # but shows if you wake it within 5 minutes; older, the card only
        WAIT, TRY, DROP, WAKE = 0, 1, 2, 3
        p = self.lib.cam_alert_pending
        self.assertEqual(p(True, True, False, 0), TRY)
        self.assertEqual(p(False, False, False, 0), WAKE)
        self.assertEqual(p(False, False, True, 1000), WAIT)
        self.assertEqual(p(False, False, True, 6000), DROP)
        # owner 18 Dec 8:47 AM: on battery it wakes the screen too
        self.assertEqual(p(False, True, False, 0), WAKE)
        self.assertEqual(p(False, True, True, 6000), WAIT)        # didn't wake: shows if you wake it soon
        self.assertEqual(p(False, True, True, 299000), WAIT)
        self.assertEqual(p(False, True, True, 301000), DROP)
        self.assertEqual(p(True, True, False, 240000), TRY)       # you woke it 4 min later: it shows

    def test_ring_counts_down_30_s(self):
        r = self.lib.cam_alert_ring_deg
        self.assertEqual(r(0, 30000), 360)
        self.assertEqual(r(15000, 30000), 180)
        self.assertEqual(r(30000, 30000), 0)


class App(unittest.TestCase):
    """The Cameras app (mockup cameras-app.png, OK'd 17 Dec 10:58 PM): screens 1, 2 and 4."""

    def test_in_the_drawer_and_freed_on_close(self):
        n = (FW / "nav.c").read_text()
        self.assertIn('&icon_cameras, "Cameras"', n)
        self.assertIn("case TILE_CAMS: cams_open_panel(); break;", n)
        self.assertEqual(n.count("camapp_hidden();"), 2)   # closed to home, or covered by another app
        self.assertIn('"cameras_app.c" "icon_cameras.c"', (FW / "CMakeLists.txt").read_text())

    def test_pages_and_routes(self):
        a = (FW / "cameras_app.c").read_text()
        for r in ('"/camera/app"', '"/camera/mute?i=%d&min=%d"', '"/camera/pause?min=%d"', '"/camera/settings?k=%s&on=%d"',
                  '"s=thumb"', "cam_alert_replay("):
            self.assertIn(r, a)
        self.assertIsNone(re.search(r"\b(audio_|haptic_|chime)", a))   # no sound, no buzz
        self.assertNotIn('"s=tile"', a)   # no grid, no tiles fetched (owner's card, 18 Dec 9:40 PM)

    def test_id_check(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "c.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "cam_alert_logic.c")], check=True)
        lib = ctypes.CDLL(str(so))
        lib.cam_alert_id_ok.restype = ctypes.c_bool
        self.assertTrue(lib.cam_alert_id_ok(b"c1234abcd"))
        for bad in (b"", b"../a", b"a&b=1", b"x" * 21):
            self.assertFalse(lib.cam_alert_id_ok(bad), bad)


class Presence(unittest.TestCase):
    def test_wired_in(self):
        self.assertIn('"camera "', (FW / "nav.c").read_text())
        self.assertIn("cam_alert_tick();", (FW / "main.c").read_text())
        self.assertIn('"cam_alert.c"', (FW / "CMakeLists.txt").read_text())
        w = (FW / "watch.c").read_text()
        self.assertIn("/camera/frame?id=%s&f=still", w)
        self.assertIn("cam_alert_offer(", w)

    def test_card_picture_never_freed_under_a_card(self):
        w = (FW / "watch.c").read_text()
        self.assertIn("/camera/frame?id=%s&s=thumb", w)
        self.assertIn("fresh |= thumb_take();", w)   # copied in on the UI side, under the display lock
        take = w[w.index("static bool thumb_take(void)"):]
        take = take[:take.index("\n}\n")]
        self.assertNotIn("heap_caps_free(s_thumb[", take)   # slots are reused, never freed

    def test_silent_and_timed(self):
        src = (FW / "cam_alert.c").read_text()
        self.assertIsNone(re.search(r"\b(audio_|haptic_|chime)", src))   # no sound, no buzz
        self.assertIn("CAM_ALERT_MS", src)
        self.assertIn("30000", (FW / "cam_alert_logic.h").read_text())

    def test_tell_puffs_opens_messages_listening(self):
        # owner, 18 Dec 6:51 AM: one Tell Puffs button on the full screen; Messages opens with the
        # alert and listens about it (Ask's path), instead of the pal reading the alert out
        src = (FW / "cam_alert.c").read_text()
        self.assertIn('"Tell Puffs"', src)
        self.assertIn("watch_open_alert_listen(id);", src)
        w = (FW / "watch.c").read_text()
        post = w[w.index("static void post_alerts(void)"):]
        post = post[:post.index("\n}\n")]
        self.assertIn('nav_chat_tap_inject(id, "Ask");', post)
        self.assertIn("} else if (!perf_alert(id)) post_job(J_SAY", post)
        self.assertIn('if (!strcmp(word, "Ask") || !strcmp(word, "Tell Puffs"))', (FW.parent / "main" / "main.c").read_text())

    def test_wake_wired(self):
        m = (FW / "main.c").read_text()
        self.assertIn("case EV_CAMERA_WAKE:", m)
        self.assertIn("screen_wake();   // plugged in or on battery", m)
        self.assertIn("app_post(EV_CAMERA_WAKE, 0);", (FW / "cam_alert.c").read_text())



class Surfaces(unittest.TestCase):
    """Owner, 18 Dec 8:30-8:38 AM (camera-surfaces.png, camera-replay-banner.png): the clip plays
    on the full screen, the newest card and the Messages card; replay from the first frame;
    tapping a camera alert opens the Messages card; a small pill on other screens (option A),
    never over the app drawer."""
    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()
        self.nav = (FW / "nav.c").read_text()
        self.watch = (FW / "watch.c").read_text()
        self.play = (FW / "camplay.c").read_text()

    def test_one_clip_two_frames(self):
        self.assertIn('"camplay.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("uint16_t *px[2];", self.play)
        self.assertIn("lv_image_cache_drop(&s.dsc[k]);", self.play)
        self.assertIn("if (talk_busy()) return;", self.play)   # an ask keeps the Wi-Fi
        self.assertIn("LV_EVENT_DELETE", self.play)             # the image going stops it

    # test_full_screen_plays_twice_with_replay: retired 18 Dec evening (no clips: Sharp still + Live on tap, camera-still-live.png)

    def test_messages_card(self):
        post = self.watch[self.watch.index("static void post_alerts(void)"):]
        self.assertIn("nav_chat_camera(id, title, sub, when, true)", post[:post.index("\n}\n")])
        card = self.nav[self.nav.index("bool nav_chat_camera("):]
        card = card[:card.index("\n}\n")]
        self.assertIn('chat_pill(act, id, "Tell Puffs", 0x3A3A3C);', card)
        self.assertNotIn("camplay_start", card)   # its own still, from the worker (nav_chat_camera_set)
        self.assertNotIn("lv_image_set_scale", card)

    # test_newest_card_thumbnail_plays: retired 18 Dec evening (no clips: Sharp still + Live on tap, camera-still-live.png)

    def test_messages_clip_keeps_playing(self):
        # owner, 18 Dec 10:56 AM: the clip played on home but not in Messages. The stack's thumbnail,
        # rebuilt behind Messages, took the one player away from the card.
        play = (FW / "camplay.c").read_text()
        self.assertIn("if (size == CAMPLAY_THUMB && big) return;", play)

    def test_jpeg_frames(self):
        # owner, 18 Dec 10:56 AM: ~0.5 fps. Raw 166 KB frames -> ~20 KB JPEGs decoded on the keychain;
        # an older event (no JPEGs) falls back to raw; the gap counts from the request
        play = (FW / "camplay.c").read_text()
        self.assertIn('"/camera/frame?id=%s&i=%d&f=jpg"', play)
        # owner's photo 12:39 PM: the decoder's own 565 output had wrong colours and a dot grid
        self.assertIn("cfg.output_type = JPEG_PIXEL_FORMAT_RGB888;", play)
        self.assertNotIn("JPEG_PIXEL_FORMAT_RGB565", play)
        self.assertIn("((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3)", play)
        self.assertIn("else if (i == 0) raw = true;", play)
        self.assertIn("s.due = t0 + GAP_MS;", play)
        self.assertIn("heap_caps_aligned_alloc(16,", play)
        self.assertIn("esp_new_jpeg", (FW / "CMakeLists.txt").read_text())

    def test_clips_on_the_sd_card(self):
        # owner, 18 Dec 12:31 PM: keep camera clips on the SD card, gone after ~48 h, so a tap plays at once
        play = (FW / "camplay.c").read_text()
        self.assertIn('#define CAMDIR STORAGE_ROOT "/puffs/cams"', play)
        self.assertIn("#define CAMPLAY_KEEP_S (48 * 3600)", (FW / "camplay.h").read_text())
        fetch = play[play.index("void camplay_fetch(void)"):]
        clipf = fetch[fetch.index("} else if (!raw && jpg_buf())"):]
        self.assertLess(clipf.index("card_read("), clipf.index("watch_request("))   # card first, Mac second
        cache = play[play.index("void camplay_cache(const char *id)"):play.index("static void rm_dir")]
        self.assertIn("cam_alert_id_ok(id)", cache)   # no odd ids in a path
        self.assertIn("rename(tmp, p)", cache)        # a half-written frame is never read
        self.assertIn("if (talk_busy()) return;", cache)
        prune = play[play.index("void camplay_cache_prune(void)"):play.index("bool camplay_busy")]
        self.assertIn("now - at > CAMPLAY_KEEP_S", prune)
        self.assertIn("if (now < 1700000000", prune)  # no clock, nothing deleted
        self.assertIn("!playing", prune)
        self.assertNotIn("camplay_cache(cid[i]);", self.watch)   # no clips to keep since 18 Dec evening
        self.assertIn("camplay_cache_prune();", self.watch)       # old ones still age off

    # test_replay_button_big_touch_and_white_press: retired 18 Dec evening (no clips: Sharp still + Live on tap, camera-still-live.png)

    def test_clip_keeps_screen_on_and_no_ring(self):
        # owner, 18 Dec 1:20 PM: "get rid of the outside progress and only keep the horizontal
        # progress keep the screen awake whenever there's video playing"
        cam = (FW / "cam_alert.c").read_text()
        self.assertNotIn("lv_arc_create", cam)
        self.assertNotIn("camplay_bar", cam)   # no clips, no bar (camera-still-live.png)
        main = (FW / "main.c").read_text()
        keep = main[main.index("if (s_screen == SCREEN_AWAKE && camplay_busy())"):]
        self.assertLess(keep.index("s_last_activity = hold;"), keep.index("int64_t idle = now_ms() - s_last_activity;"))
        self.assertIn("s_cam_dot_activity = hold;", keep[:600])   # a camera wake from the dot still goes back to it

    # test_full_screen_laid_out_like_the_messages_card: retired 18 Dec evening (no clips: Sharp still + Live on tap, camera-still-live.png)

    def test_messages_clip_starts_fast(self):
        # owner, 18 Dec 1:25 PM: tap -> Messages -> picture -> playing "still a bit laggy"
        play = (FW / "camplay.c").read_text()
        start = play[play.index("void camplay_start("):play.index("bool camplay_playing(")]
        self.assertIn("if (s_wake) s_wake();", start)   # no half-second nap before frame 0
        fetch = play[play.index("void camplay_fetch(void)"):play.index("void camplay_tick(void)")]
        self.assertIn("card_write(id, i, s_jpg, n)", fetch)   # frames from the Mac land on the card as they play
        self.assertIn("card_done(id, i);", fetch)
        watch = (FW / "watch.c").read_text()
        self.assertIn("camplay_set_wake(wake_worker);", watch)
        self.assertIn("case J_WAKE:", watch)

    def test_opened_camera_alert_leaves_the_stack(self):
        # owner, 18 Dec 10:56 AM: "I interacted with the alert ... and the alert was still there"
        self.assertIn("if (cam) strlcpy(s_cam_seen, id, sizeof(s_cam_seen));", self.watch)
        tick = self.watch[self.watch.index("static void cam_seen_tick(void)"):]
        tick = tick[:tick.index("\n}\n")]
        self.assertIn("nav_chat_open()", tick)   # not while Tell Puffs is asking about it
        self.assertIn('post_job(J_ACT, s_cam_seen, "done");', tick)
        self.assertIn("cam_seen_tick();", self.watch)

    def test_pill_on_other_screens(self):
        self.assertIn("#define PILL_MS   3000", self.cam)
        self.assertIn("if (!busy && !nav_tray_open() && !s_root) pill_show(", self.cam)
        self.assertIn("watch_open_alert_id(id);   // the camera card in Messages", self.cam)
        pill = self.cam[self.cam.index("static void pill_show"):self.cam.index("void cam_alert_tick")]
        self.assertNotIn("haptic", pill)   # silent, like every notification



class CameraWakeLogged(unittest.TestCase):
    def test_battery_log_marks_camera_wakes(self):
        c = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
        self.assertIn('if (s_screen != SCREEN_AWAKE) batlog("wake: camera");', c)



class MessagesClipSize(unittest.TestCase):
    def test_square(self):
        # owner, 18 Dec 10:41 AM: the clip in Messages was "a little skinny" (camera-messages-size.png)
        nav = (FW / "nav.c").read_text()
        self.assertIn("#define CAMCARD_CLIP_H CAMCARD_PX", nav)
        # owner, 18 Dec 1:06 PM: "What about 350px. Do it and ship it." (scaled from the 288 px frames)
        # 18 Dec 5:21 PM: the Mac's still at its exact size, never stretched
        self.assertIn("#define CAMCARD_PX     CAM_STILL_PX", nav)


class TellPuffsTap(unittest.TestCase):
    """Owner, 18 Dec 9:53 AM: Tell Puffs took a tap or two. The full screen is on the top layer,
    so home's drag flag can be stale there; its buttons judge a tap by their own touch."""

    def test_own_tap_check_and_press_feel(self):
        a = (FW / "cam_alert.c").read_text()
        self.assertNotIn("nav_last_was_drag()", a)
        self.assertEqual(a.count("if (s_leaving || !was_tap()) return;"), 2)   # tap, Tell Puffs (replay checks its own)
        self.assertIn("ui_press_add(s_hint);", a)
        self.assertIn("lv_obj_add_event_cb(s_hint, down_cb, LV_EVENT_PRESSED, NULL);", a)
        self.assertIn("lv_obj_add_event_cb(s_root, down_cb, LV_EVENT_PRESSED, NULL);", a)


class QuietHours(unittest.TestCase):
    """Owner, 18 Dec 8:58 AM: no screen wake at night; 8:59 AM: 9:30 PM to 7 AM. An unset clock is quiet."""

    def test_edges_and_unset_clock(self):
        so = pathlib.Path(tempfile.mkdtemp()) / "q.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "cam_alert_logic.c")], check=True)
        lib = ctypes.CDLL(str(so))
        lib.cam_quiet_hours.restype = ctypes.c_bool
        lib.cam_quiet_hours.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_int]
        for hm, quiet in (((21, 29), False), ((21, 30), True), ((23, 0), True), ((0, 0), True), ((6, 59), True),
                          ((7, 0), False), ((12, 0), False)):
            self.assertEqual(lib.cam_quiet_hours(True, *hm), quiet, hm)
        for hour in (7, 12, 21):
            self.assertTrue(lib.cam_quiet_hours(False, hour, 0))   # no SNTP yet: night

    def test_wifi_while_resting(self):
        # owner, 18 Dec 8:59 AM: on battery the Z's keep Wi-Fi on, the green dot checks every
        # 5 minutes, 9:30 PM to 7 AM off; plugged in always on
        so = pathlib.Path(tempfile.mkdtemp()) / "w.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "cam_alert_logic.c")], check=True)
        w = ctypes.CDLL(str(so)).cam_rest_wifi
        w.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_bool, ctypes.c_bool]
        ON, OFF, CHECK = 0, 1, 2
        for stage in (0, 1, 2):
            for quiet in (False, True):
                self.assertEqual(w(False, stage, quiet, False), ON)   # plugged in
        self.assertEqual(w(True, 0, True, False), ON)      # awake: on, even at night
        self.assertEqual(w(True, 1, False, False), ON)     # the Z's
        self.assertEqual(w(True, 2, False, False), CHECK)  # the green dot
        self.assertEqual(w(True, 1, True, False), OFF)     # night
        self.assertEqual(w(True, 2, True, False), OFF)
        self.assertEqual(w(True, 1, False, True), CHECK)   # battery-test switch: the Z's like the dot
        m = (FW / "main.c").read_text()
        self.assertIn("cam_wifi_t rw = cam_rest_wifi(!p.usb, stage, quiet, REST_WIFI_OFF);", m)
        self.assertIn("if (base && rw == CAM_WIFI_CHECK) {", m)

    def test_back_to_the_dot_after_an_alert(self):
        m = (FW / "main.c").read_text()
        self.assertIn("s_cam_dot_activity = from_dot ? s_last_activity : -1;", m)
        self.assertIn("if (REST_ONLY == 2 || cam_dot) {", m)

    def test_one_helper_gates_the_alert_and_the_wifi_check(self):
        a = (FW / "cam_alert.c").read_text()
        self.assertIn("return cam_quiet_hours(t > 1700000000, lt.tm_hour, lt.tm_min);", a)
        self.assertIn("cam_pending_t what = quiet ? CAM_DROP", a)   # no wake, no full screen, no pill
        m = (FW / "main.c").read_text()
        self.assertIn("bool quiet = time(NULL) > 1700000000 && cam_quiet_now();", m)
        self.assertNotIn("lt.tm_hour >= 23", m)


class StillFirst(unittest.TestCase):
    """Owner, 18 Dec 5:21 PM picked "Sharp still + Live on tap", 5:57 PM approved camera-still-live.png:
    Google's words in ~2 s over a shimmering square, then one sharp still at the screen's exact size,
    Claude's line as the second line (one line, never wrapping into the round edge). No clips."""
    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()
        self.watch = (FW / "watch.c").read_text()
        self.play = (FW / "camplay.c").read_text()

    def test_still_size_matches_the_bridge(self):
        import re
        logic = (FW / "cam_alert_logic.h").read_text()
        px = int(re.search(r"#define CAM_STILL_PX\s+(\d+)", logic).group(1))
        bridge = (FW.parents[1] / "companion" / "puffs_cameras.py").read_text()
        self.assertEqual(px, int(re.search(r"^STILL_PX = (\d+)", bridge, re.M).group(1)))
        self.assertEqual(px % 16, 0)   # the JPEG decoder's blocks

    def test_words_first_then_the_still(self):
        job = self.watch[self.watch.index("static void camera_job("):]
        job = job[:job.index("\n}\n")]
        self.assertLess(job.index("cam_alert_offer(id, where, line, NULL);"), job.index("watch_camera_still(id)"))
        self.assertIn("cam_alert_update(id, where, line, px);", job)
        self.assertIn('"/camera/frame?id=%s&f=still"', self.watch)

    def test_shimmer_then_picture_drawn_one_to_one(self):
        self.assertIn("Getting the picture", self.cam)
        self.assertIn("LV_ANIM_REPEAT_INFINITE", self.cam)
        self.assertIn("#define CAM_FULL_PX CAM_STILL_PX", self.cam)
        self.assertNotIn("lv_image_set_scale(s_img, 256", self.cam)
        # the clip plays once over the still, then holds (owner, 18 Dec 9:02 PM: "The event's clip, smooth")
        self.assertIn("camplay_start(s_img, s_id, CAMPLAY_FULL, &s_dsc, 1);", self.cam)

    def test_second_line_is_one_line(self):
        self.assertIn("lv_label_set_long_mode(s_where, LV_LABEL_LONG_DOT);", self.cam)
        self.assertIn("lv_obj_set_width(s_where, CAM_LINE2_W);", self.cam)

    def test_update_only_for_the_alert_showing_or_waiting(self):
        tick = self.cam[self.cam.index("void cam_alert_tick(void)"):]
        self.assertIn("if (s_root && !s_leaving && !strcmp(s_id, id))", tick)
        self.assertIn("else if (s_wait.set && !strcmp(s_wait.id, id))", tick)

    def test_still_mode_one_buffer(self):
        self.assertIn("size == CAMPLAY_STILL ? NULL : heap_caps_aligned_alloc", self.play)
        self.assertIn('"/camera/frame?id=%s&f=still"', self.play)
        self.assertIn("if (still) s.on = false;", self.play)



class PreloadInMessages(unittest.TestCase):
    """Owner, 18 Dec 5:15 PM: a camera alert's card goes into Messages when it arrives; 6:19 PM
    "Preloading must happen". The still is saved to the SD card and decoded ahead of time, so
    opening the alert needs no Wi-Fi."""
    def setUp(self):
        self.watch = (FW / "watch.c").read_text()
        self.nav = (FW / "nav.c").read_text()
        self.play = (FW / "camplay.c").read_text()

    def test_card_added_on_arrival_with_its_still(self):
        job = self.watch[self.watch.index("static void camera_job("):]
        job = job[:job.index("\n}\n")]
        self.assertIn("s_cam_preload", job)
        self.assertIn("cam_px_stash(id, card, where);", job)
        tick = self.watch[self.watch.index("static void cam_preload_tick(void)"):]
        tick = tick[:tick.index("\n}\n")]
        self.assertIn("nav_chat_camera(id, title, sub, when, false)", tick)
        self.assertIn("nav_chat_camera_set(sid, px, sub);", tick)
        self.assertIn("cam_preload_tick();", self.watch)

    def test_opening_jumps_to_the_card(self):
        post = self.watch[self.watch.index("static void post_alerts(void)"):]
        post = post[:post.index("\n}\n")]
        self.assertIn("if (cam && nav_chat_camera_has(id)) nav_chat_camera_focus(id);", post)
        self.assertIn("post_job(J_CAMSTILL, id, \"\");", post)   # an older card: its still from the SD card

    def test_still_on_the_sd_card_first(self):
        still = self.watch[self.watch.index("uint16_t *watch_camera_still("):]
        still = still[:still.index("\n}\n")]
        self.assertLess(still.index("camplay_still_read(id, jpg, jcap)"), still.index("request(path"))
        self.assertIn("camplay_still_save(id, jpg, n)", still)
        self.assertIn("card_done(id, 0)", self.play)   # dated, so the 48 h prune keeps it

    def test_one_card_holds_pixels(self):
        st = self.nav[self.nav.index("void nav_chat_camera_set("):]
        st = st[:st.index("\n}\n")]
        self.assertIn("if (j != k) camcard_drop_px(j);", st)
        self.assertIn("heap_caps_free(s_camcards[k].px);", self.nav)   # freed with its card


if __name__ == "__main__":
    unittest.main()


class ClipOnOpen(unittest.TestCase):
    """Owner, 18 Dec 9:02 PM (card): opening a camera alert plays the event's clip, smooth, from the
    SD card, then holds. 2.5 s at 10 fps at the still's size, saved to the card when it arrives."""

    def setUp(self):
        self.play = (FW / "camplay.c").read_text()
        self.cam = (FW / "cam_alert.c").read_text()
        self.nav = (FW / "nav.c").read_text()
        self.watch = (FW / "watch.c").read_text()
        self.logic = (FW / "cam_alert_logic.h").read_text()

    def test_smooth_and_sharp(self):
        self.assertIn("#define GAP_MS 100", self.play)
        self.assertIn("#define CAM_ALERT_PX      352", self.logic)

    def test_saved_to_the_card_on_arrival(self):
        job = self.watch[self.watch.index("static void camera_job("):]
        job = job[:job.index("\n}\n")]
        self.assertLess(job.index("cam_alert_update(id, where, line, px);"), job.index("if (px) camplay_cache(id);"))
        # the still's own "done 0" mustn't count as a clip already on the card
        self.assertIn("if (card_frames(id, NULL) > 0) { remember(id); return; }", self.play)

    def test_messages_card_plays_when_opened(self):
        focus = self.nav[self.nav.index("bool nav_chat_camera_focus("):]
        focus = focus[:focus.index("\n}\n")]
        self.assertIn("camcard_play(k);", focus)
        setp = self.nav[self.nav.index("void nav_chat_camera_set("):]
        setp = setp[:setp.index("\n}\n")]
        self.assertIn("if (!strcmp(s_camcard_play, id)) camcard_play(k);", setp)   # opened before its picture landed

    def test_clip_never_outlives_its_picture(self):
        # the clip's restore picture is the still: freeing the still stops the clip first
        drop = self.nav[self.nav.index("static void camcard_drop_px("):]
        drop = drop[:drop.index("\n}\n")]
        self.assertLess(drop.index("camplay_stop(s_camcards[k].im);"), drop.index("heap_caps_free"))
        pic = self.cam[self.cam.index("static void set_picture("):]
        self.assertLess(pic.index("camplay_stop(s_img);"), pic.index("heap_caps_free(s_px)"))


class CamerasAppNames(unittest.TestCase):
    """Owner's photo, 18 Dec 9:35 PM ("Some overlapping text"): a tile's name wrapped onto the time."""

    def test_name_is_one_line(self):
        app = (FW / "cameras_app.c").read_text()
        self.assertNotIn("fill_cams", app)   # the grid went (owner's card, 18 Dec 9:40 PM)
        self.assertIn("enum { PG_TODAY, PG_SET, PG_N };", app)
        self.assertIn("ui_press_add_then(k, mute_cb", app)    # mute moved to Settings
        self.assertIn("ui_press_add_then(p, pause_cb, NULL);", app)
        self.assertIn('!strcasecmp(buf + L - 7, " camera")', app)
        self.assertIn("ui_card_set_top(c, short_name(e->where, wb, sizeof(wb))", app)   # Today too (9:37 PM)
        card = (FW / "ui_card.c").read_text()
        top = card[card.index("void ui_card_set_top("):]
        self.assertIn("lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);", top[:top.index("\n}\n")])


class TopLineFits(unittest.TestCase):
    """Owner's photo, 18 Dec 9:37 PM: a long camera name ran under the time on the Today page. The
    left words now get only what's left of the laid-out row after the time and a gap, and end in dots."""

    @classmethod
    def setUpClass(cls):
        import ctypes, re, subprocess, tempfile
        uc = (FW / "ui_card.c").read_text()
        fn = re.search(r"int ui_card_top_left_w\(.*?\n\}\n", uc, re.S).group(0)
        cls.tmp = tempfile.TemporaryDirectory()
        src = pathlib.Path(cls.tmp.name) / "top.c"
        src.write_text("#include <stdbool.h>\n#define UI_CARD_TOP_GAP 12\n" + fn)
        lib = pathlib.Path(cls.tmp.name) / "top.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(lib), str(src)], check=True)
        cls.lib = ctypes.CDLL(str(lib))
        cls.lib.ui_card_top_left_w.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_bool]
        cls.uc = uc

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_long_name_never_reaches_the_time(self):
        row, time_w = 300, 78   # a laid-out row, "6:03 PM" in Inter 21
        for left_x in (0, 34):   # with and without a top icon
            lw = self.lib.ui_card_top_left_w(row, left_x, time_w, True)
            self.assertLessEqual(left_x + lw + 12, row - time_w)   # ends a gap before the time
        self.assertEqual(self.lib.ui_card_top_left_w(row, 0, 0, False), row)   # no time: the whole row
        self.assertEqual(self.lib.ui_card_top_left_w(100, 0, 90, True), 40)    # never under 40 px

    def test_measures_laid_out_pixels_and_the_real_font(self):
        fn = self.uc[self.uc.index("void ui_card_set_top("):]
        fn = fn[:fn.index("\n}\n")]
        self.assertIn("lv_obj_update_layout(card);", fn)
        self.assertIn("lv_obj_get_content_width(top)", fn)
        self.assertIn("lv_obj_get_style_text_font(r, 0)", fn)
        self.assertIn("lv_obj_get_style_text_letter_space(r, 0)", fn)
        self.assertIn("LV_LABEL_LONG_DOT", fn)
        self.assertNotIn("lv_obj_get_style_width(", fn)
        self.assertNotIn("&inter_regular_21", fn)
