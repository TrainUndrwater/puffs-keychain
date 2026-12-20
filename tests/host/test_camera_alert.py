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
                  '"s=thumb"', "cam_alert_play("):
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
        self.assertIn("bool thumbs = thumb_take();", w)
        self.assertIn("fresh |= thumbs;", w)   # copied in on the UI side, under the display lock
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
        self.assertIn("} else if (!perf_alert(id) && !screen_pass_running()) post_job(J_SAY", post)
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
        self.assertIn("else if (i == 0 && st == 404) raw = true;", play)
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
        # the rim ring is back on a live alert (owner, 19 Dec 9:27 AM), still no bar
        self.assertNotIn("camplay_bar", cam)   # no clips, no bar (camera-still-live.png)
        main = (FW / "main.c").read_text()
        keep = main[main.index("if (s_screen == SCREEN_AWAKE && camplay_holds_awake())"):]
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
        self.assertEqual(a.count("if (s_leaving || s_opening || !was_tap()) return;"), 1)   # Tell Puffs (replay checks its own)
        self.assertIn("if (s_leaving || s_opening || s_drag || !was_tap()) return;", a)   # the tap (not after a grabber drag)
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
        self.assertIn("if ((REST_ONLY == 2 || cam_dot) && s_on_battery) {", m)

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
        # no "Getting the picture" words since 19 Dec 9:27 AM: the shimmer alone
        self.assertIn("LV_ANIM_REPEAT_INFINITE", self.cam)
        self.assertIn("#define CAM_FULL_PX CAM_STILL_PX", self.cam)
        self.assertNotIn("lv_image_set_scale(s_img, 256", self.cam)
        # the clip plays once over the still, then holds (owner, 18 Dec 9:02 PM: "The event's clip, smooth")
        self.assertIn("camplay_start(s_img, s_id, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", self.cam)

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
        still = self.watch[self.watch.index("static uint16_t *camera_still("):]
        still = still[:still.index("\n}\n")]
        self.assertLess(still.index("camplay_still_read(id, jpg, jcap)"), still.index("request_st(path"))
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
        self.assertIn("#define GAP_MS 50", self.play)
        self.assertIn("#define CAM_ALERT_PX      464", self.logic)   # full screen again (19 Dec 9:27 AM)

    def test_saved_to_the_card_on_arrival(self):
        job = self.watch[self.watch.index("static void camera_job("):]
        job = job[:job.index("\n}\n")]
        self.assertLess(job.index("cam_alert_update(id, where, line, px);"), job.index("if (px) camplay_cache(id);"))
        # the still's own "done 0" mustn't count as a clip already on the card
        self.assertIn("if (card_frames(id, NULL) > 0) { remember(id); return; }", self.play)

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


class OnePlayer(unittest.TestCase):
    """Owner, 19 Dec 8:37 AM (mockup "Camera alerts: one player, stills elsewhere", OK'd 8:41 AM):
    the clip plays in ONE place, the full-screen player. A camera alert tapped in the stack (or its
    pill) and a still tapped in Messages open it; it plays once and holds; a tap closes it, back
    where you were. Messages and the stack show stills only. No long press."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()
        self.nav = (FW / "nav.c").read_text()
        self.watch = (FW / "watch.c").read_text()

    def body(self, src, head):
        b = src[src.index(head):]
        return b[:b.index("\n}\n")]

    def test_stack_tap_opens_the_player(self):
        self.assertIn("static void open_alert(const char *id) { if (!open_camera_alert(id)) open_alert_messages(id); }", self.watch)
        self.assertIn("watch_open_camera(id, line, where);", self.body(self.watch, "static bool open_camera_alert("))
        opener = self.body(self.watch, "void watch_open_camera(")
        self.assertIn("post_job(J_PLAYER, id, \"\");", opener)
        self.assertIn("post_job(J_ACT, id, \"done\");", opener)   # opening it clears it from the stack
        self.assertIn("cam_alert_play(j.id, where, line, still);", self.watch)
        # Tell Puffs still goes to Messages, listening
        self.assertIn("void watch_open_alert_listen(const char *id) { open_alert_messages(id);", self.watch)

    def test_messages_card_is_a_still_that_opens_the_player(self):
        self.assertNotIn("camplay_start", self.nav)   # no clip ever plays in Messages
        self.assertNotIn("s_camcard_play", self.nav)
        self.assertIn("lv_obj_add_event_cb(clip, camcard_tap_cb, LV_EVENT_CLICKED, NULL);", self.nav)
        self.assertIn("watch_open_camera(s_camcards[k].id,", self.body(self.nav, "static void camcard_tap_cb("))
        self.assertIn("LV_SYMBOL_PLAY", self.nav)   # the play mark on the still

    def test_the_player_plays_once_and_a_tap_closes_it(self):
        self.assertIn("camplay_start(s_img, s_id, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", self.cam)
        tap = self.body(self.cam, "static void tap_cb(")
        self.assertIn("leave(false);", tap)
        self.assertNotIn("watch_open_alert_id", tap)   # never Messages from the player
        self.assertIn("offer(id, where, line, px, true, false, true); }", self.cam)
        # opened over the stack: no 30 s slide-away, and the stack under it doesn't count as busy
        self.assertIn("if (!s_opened && on >= CAM_ALERT_MS) leave(true);", self.cam)
        self.assertIn("else if (!app_screen_awake() || talking) leave(false);", self.cam)


class LiveTakesOver(unittest.TestCase):
    """Owner, 19 Dec 8:50 AM: "if puffs is next to me, I want puffs to show me what's happening."
    The 8:47 and 8:48 AM events reached the keychain while it wasn't on a plain home, so the old
    rule gave only a 3 s pill. A live event now takes over full screen from ANY screen (only an ask
    in progress holds it); missed events stay tap-to-play cards. The pill is gone."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()

    def test_any_screen_not_only_home(self):
        tick = self.cam[self.cam.index("void cam_alert_tick(void)"):]
        self.assertIn("if (s_wait.force || (!talking && !touching)) {", tick)   # a finger down defers it too
        self.assertNotIn("cam_alert_may_show(", tick)
        self.assertNotIn("nav_on_home()", tick)
        self.assertNotIn("watch_active()", tick)   # the stack or Messages open is no reason to hide it
        self.assertNotIn("nav_music_open()", tick)

    def test_no_pill(self):
        self.assertNotIn("pill_show", self.cam)

    def test_still_autoplays(self):
        self.assertIn("camplay_start(s_img, s_id, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", self.cam)

    def test_quiet_hours_kept(self):
        self.assertIn("bool quiet = !s_wait.force && cam_quiet_now();", self.cam)


class LiveWaitsForTheFinger(unittest.TestCase):
    """A live takeover never lands mid-gesture (drawer pull, slider drag): it waits for the finger
    to lift, and only past CAM_ALERT_WAIT_MS becomes the card. Quiet hours still drop it."""

    def test_deferred_while_touching(self):
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED", cam)
        self.assertIn("if (s_wait.force || (!talking && !touching)) {", cam)
        self.assertIn('bool quiet = !s_wait.force && cam_quiet_now();', cam)
        self.assertIn("cam_pending_t what = quiet ? CAM_DROP", cam)


class ClipRetriedWhenNotReady(unittest.TestCase):
    """19 Dec (speed): the Mac may send an alert's still before its clip frames exist. A cache pass
    that finds 0 frames must not remember the id, or the clip is never fetched on the next poke."""

    def test_zero_frames_not_remembered(self):
        play = (FW / "camplay.c").read_text()
        fn = play[play.index("void camplay_cache(const char *id)"):]
        fn = fn[:fn.index("\n}\n")]
        self.assertLess(fn.index("if (i == 0) { rmdir(dir); return; }"), fn.rindex("remember(id);"))


class FullScreenSmooth(unittest.TestCase):
    """Owner, 19 Dec 9:27 AM (photo of the inset 352 px player): the clip barely moved; go back to
    the full round screen and the line round the rim; show the still at once while the clip caches.
    Cause of the crawl: the takeover started the clip at once, so every frame was its own Wi-Fi
    request on the same worker that was also saving the clip to the card. Now the clip starts only
    once it's on the card (or after 8 s, from the Mac), frames are 464 px (no scaling), and an
    older clip's 352 px frames still play."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()
        self.play = (FW / "camplay.c").read_text()
        self.watch = (FW / "watch.c").read_text()

    def test_clip_waits_for_the_card(self):
        sp = self.cam[self.cam.index("static void set_picture("):self.cam.index("static void show(")]
        self.assertNotIn("camplay_start", sp)
        self.assertIn("s_clip_wait = true;", sp)
        self.assertIn("if (s_clip_wait && now_ms() >= s_clip_retry_at && (camplay_cached(s_id) || now_ms() - s_still_at > 8000)) {", self.cam)
        self.assertIn("camplay_cache(j.id);", self.watch)   # the player's clip is cached too

    def test_full_bleed_and_ring(self):
        self.assertIn("lv_obj_center(s_img);", self.cam)
        self.assertIn("466 * 256 / src->header.w", self.cam)
        self.assertIn("s_ring = lv_arc_create(s_root);", self.cam)
        self.assertNotIn("Getting the picture", self.cam)

    def test_old_352_clips_still_play(self):
        self.assertIn("if (hdr && got_side && info.width == CAM_STILL_PX && info.height == CAM_STILL_PX && side > CAM_STILL_PX) side = CAM_STILL_PX;", self.play)
        self.assertIn("s.dsc[k].header.w = s.dsc[k].header.h = fside;", self.play)

    def test_fps_logged(self):
        self.assertIn("fps; fetch+decode %d ms a frame", self.play)


class ClipPsramFloor(unittest.TestCase):
    """The 464 px clip's two buffers (860 KB) only with CAMPLAY_FLOOR left; else 352 px, else the still (19 Dec)."""

    def test_rule(self):
        import ctypes, subprocess, tempfile, os
        hdr = pathlib.Path(__file__).resolve().parents[2] / "firmware/main"
        src = '#include "cam_alert_logic.h"\nint fits(unsigned long f, unsigned long l, int s, int b) { return camplay_fits(f, l, s, b); }\n'
        with tempfile.TemporaryDirectory() as d:
            c = os.path.join(d, "f.c"); so = os.path.join(d, "f.so")
            open(c, "w").write(src)
            subprocess.run(["cc", "-shared", "-fPIC", "-I", str(hdr), c, "-o", so], check=True)
            f = ctypes.CDLL(so).fits
            f.argtypes = [ctypes.c_ulong, ctypes.c_ulong, ctypes.c_int, ctypes.c_int]
            K = 1024
            self.assertTrue(f(1900 * K, 1800 * K, 464, 2))
            self.assertFalse(f(811 * K, 800 * K, 464, 2))    # a busy boot's 811 KB: not the 464 pair
            self.assertTrue(f(811 * K, 800 * K, 352, 2))     # but the 352 pair
            self.assertFalse(f(1900 * K, 300 * K, 464, 2))   # no block big enough
            self.assertFalse(f(500 * K, 500 * K, 352, 2))

    def test_wired(self):
        c = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/camplay.c").read_text()
        self.assertIn("if (side == CAM_ALERT_PX && !camplay_fits(free_now, largest, side, bufs)) {", c)
        self.assertIn("side = CAM_STILL_PX;", c)
        self.assertIn('"%s: PSRAM free %u KB: no clip, the still stays"', c)


class NoRimWithoutPicture(unittest.TestCase):
    """Owner, 19 Dec 10:08 AM (photo): no picture for ~10 s while the rim was already counting down.
    Cause: Google's words opened the takeover before any still existed, and the rim counts from the
    moment it opened. Now a live alert waits (screen not woken) until its still is here; the rim and
    the 30 s start with the picture; no still in CAM_STILL_WAIT_MS = only the card."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()
        self.tick = self.cam[self.cam.index("bool talking = talk_busy();"):]

    def test_live_alert_waits_for_its_picture(self):
        gate = "if (s_wait.set && !s_wait.force && !s_wait.px) {"
        self.assertIn(gate, self.tick)
        # the gate comes before the wake/show decision, so no wake and no show without a still
        self.assertLess(self.tick.index(gate), self.tick.index("app_post(EV_CAMERA_WAKE, 0);"))
        self.assertLess(self.tick.index(gate), self.tick.index("show(s_wait.id,"))
        self.assertIn("CAM_STILL_WAIT_MS", (FW / "cam_alert_logic.h").read_text())

    def test_clock_starts_with_the_picture(self):
        self.assertIn("if (!s_wait.px) s_wait.at = now_ms();", self.tick)
        show = self.cam[self.cam.index("static void show("):]
        self.assertIn("s_shown_at = now_ms();", show)   # the rim counts from show, which now has the still


class WordsClearTheEdgeAndMic(unittest.TestCase):
    """Owner, 19 Dec 11:19 AM (photo): the words pill's corners touched the round edge; wants room
    between them. Tell Puffs gets a mic before it."""

    def test_words_corners_inside_the_circle(self):
        import math, re
        h = (FW / "cam_alert_logic.h").read_text()
        y = int(re.search(r"#define CAM_WORDS_Y \((-?\d+)\)", h).group(1))
        below = 233 + y                     # pill bottom below the centre
        cx, cy = 150 - 22 + 22 * math.cos(math.pi / 4), below - 22 + 22 * math.sin(math.pi / 4)
        self.assertLessEqual(math.hypot(cx, cy), 233 - 12)   # at least 12 px of screen round the corner
        self.assertIn("lv_obj_align(s_words, LV_ALIGN_BOTTOM_MID, 0, CAM_WORDS_Y);", (FW / "cam_alert.c").read_text())

    def test_mic_before_tell_puffs(self):
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("if (!(over_app && !opened)) mic_glyph(s_hint);", cam)
        self.assertLess(cam.index("mic_glyph(s_hint);"), cam.index('"Tell Puffs");'))


class RimFollowsTheClip(unittest.TestCase):
    """Owner, 19 Dec 11:20 AM: the progress line on the rim shows the clip playing, and the player you
    opened loops until you close it."""

    def test_rim_is_playback(self):
        cam = (FW / "cam_alert.c").read_text()
        play = (FW / "camplay.c").read_text()
        self.assertIn("camplay_set_ring(s_ring);", cam)
        self.assertNotIn("cam_alert_ring_deg(", cam)   # no 30 s countdown on the rim any more
        self.assertIn("lv_arc_set_angles(s_ring, 0, 0);", cam)   # empty until the clip plays
        self.assertIn("lv_arc_set_angles(s.ring, 0, 360 * (at > n ? n : at) / n);", play)
        self.assertIn("s.img = s.track = s.fill = s.ring = NULL;", play)   # never points at a deleted arc

    def test_opened_player_loops(self):
        self.assertIn("CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", (FW / "cam_alert.c").read_text())


class LoopingPlayerStillSleeps(unittest.TestCase):
    """An opened player loops until closed (owner, 19 Dec 11:20 AM), but it may only keep the screen
    awake for its first few passes: then the normal timeout runs, sleep ends the loop, and it never
    plays on forever under the Z's."""

    def test_loop_hold_is_capped(self):
        play = (FW / "camplay.c").read_text()
        main = (FW / "main.c").read_text()
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("s.on && (s.loops || s.passes < CAMPLAY_AWAKE_PASSES)", play)
        self.assertIn("s_screen == SCREEN_AWAKE && camplay_holds_awake()", main)
        self.assertNotIn("camplay_busy()) {", main)
        self.assertGreaterEqual(play.count("s.passes++"), 2)   # both ways round count
        self.assertIn("s.passes = 0;", play)
        self.assertIn("else if (!app_screen_awake() || talking) leave(false);", cam)   # sleep or an ask ends it


class GrabberSwipesUpToMessages(unittest.TestCase):
    """Owner, 19 Dec 11:25 AM (picked C on camera-player-close.png): a grabber at the bottom; press it
    and swipe up, the player follows the finger and lands in Messages."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()

    def test_grabber_drag_follows_and_opens_messages(self):
        self.assertIn("lv_obj_add_event_cb(s_root, drag_cb, LV_EVENT_PRESSING, NULL);", self.cam)
        drag = self.cam[self.cam.index("static void drag_cb("):self.cam.index("static void tap_cb(")]
        self.assertIn("lv_obj_set_y(s_root, s_drag_dy);", drag)   # 1:1 with the finger
        self.assertIn("snprintf(s_grab_id, sizeof(s_grab_id), \"%s\", s_id);", drag)
        self.assertIn("lv_anim_set_values(&a, s_drag_dy, 0);", drag)   # short of it: springs back
        self.assertIn("void watch_open_alert_messages(const char *id) { open_alert_messages(id); }", (FW / "watch.c").read_text())

    def test_bottom_drag_never_also_leaves(self):
        g = self.cam[self.cam.index("static void gesture_cb("):]
        self.assertIn("if (s_drag || (s_grab && s_down.y >= 466 - CAM_GRAB_ZONE)) return;", g)
        self.assertIn("if (s_leaving || s_opening || s_drag || !was_tap()) return;", self.cam)
        self.assertIn("if (s_root && !s_leaving && !s_drag) {", self.cam)
        self.assertIn("lv_obj_add_event_cb(s_root, drag_cb, LV_EVENT_PRESS_LOST, NULL);", self.cam)   # never stuck mid-drag


class TitleAloneAndFaster(unittest.TestCase):
    """Owner, 19 Dec 12:48 PM (photo): "Person at the front yard / Front Yard - UPS driver dropped
    off a package" says it twice; the title alone should say what happened. And play the frames
    more quickly so it looks animated."""

    def test_player_shows_only_the_title(self):
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("lv_obj_add_flag(s_where, LV_OBJ_FLAG_HIDDEN);", cam)
        self.assertIn("lv_label_set_long_mode(s_line, LV_LABEL_LONG_WRAP);", cam)

    def test_frames_play_at_twice_real_time_and_fps_is_measured(self):
        play = (FW / "camplay.c").read_text()
        self.assertIn("#define GAP_MS 50", play)
        self.assertIn('\\"k\\":\\"camclip\\"', play)   # each pass's fps reaches GET /api/perf


class TodayRowOpensThePlayer(unittest.TestCase):
    """Owner, 19 Dec 12:51 PM: tapping an event in the Cameras app's Today didn't play the video, and
    there was no Tell Puffs. Cause: the row used the old replay (no clip caching, "Tap to close", and
    with no still kept the clip never started). Now it opens the same player as everywhere."""

    def test_row_opens_the_player_and_caches_its_clip(self):
        app = (FW / "cameras_app.c").read_text()
        w = app[app.index("if (j.kind == 2) {"):]
        w = w[:w.index("continue;")]
        self.assertIn("cam_alert_play(j.id, j.where, j.line, px);", w)
        self.assertIn("camplay_cache(j.id);", w)
        self.assertNotIn("cam_alert_replay(", app)

    def test_clip_plays_even_without_a_still(self):
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("if (s_clip_wait && now_ms() >= s_clip_retry_at && (camplay_cached(s_id) || now_ms() - s_still_at > 8000)) {", cam)
        self.assertIn("s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", cam)
        self.assertNotIn('"No picture"', cam)


class ClipNeverCutShortByAHiccup(unittest.TestCase):
    """19 Dec 1:14 PM: a carport alert's still showed but the clip never moved (the Mac had all 25
    frames). Two keychain causes: a failed frame request counted as the clip's end (and a short pass
    was saved as the whole clip), and the JPEG block buffer grew for 464 px frames in internal RAM,
    which had no 22 KB block left. Now only a 404 ends a clip, other failures retry, and the block
    lives in PSRAM, sized once for the biggest frame."""

    def setUp(self):
        self.play = (FW / "camplay.c").read_text()

    def test_only_404_ends_the_clip(self):
        cache = self.play[self.play.index("void camplay_cache(const char *id)"):]
        cache = cache[:cache.index("\n}\n")]
        self.assertIn("if (st == 404) break;", cache)
        self.assertIn("return;", cache[cache.index("if (st == 404) break;"):])   # anything else: not remembered
        self.assertIn("} else if (st != 404 && s_retry < 5) {", self.play)
        self.assertIn("} else if (i == 0 && st == 404) raw = true;", self.play)
        self.assertIn("int watch_request_st(", (FW / "watch.c").read_text())

    def test_jpeg_block_in_psram_sized_once(self):
        self.assertIn("s_blk = heap_caps_aligned_calloc(16, 1, big, MALLOC_CAP_SPIRAM);", self.play)
        self.assertIn("int big = CAM_ALERT_PX * 16 * 3;", self.play)
        self.assertNotIn("jpeg_calloc_align(", self.play)


class GrabberNeverOpensMessagesUnderALivePlayer(unittest.TestCase):
    """19 Dec 2:26 PM: the keychain crashed on a swipe up from the camera player. The swipe opened
    Messages while the sliding player still existed. Now the player is gone first (free_all), then
    Messages opens, the order Tell Puffs has always used."""

    def test_messages_open_after_the_player_is_freed(self):
        cam = (FW / "cam_alert.c").read_text()
        gone = cam[cam.index("static void grab_gone_cb("):]
        gone = gone[:gone.index("\n}\n")]
        self.assertLess(gone.index("free_all();"), gone.index("watch_open_alert_messages(s_grab_id);"))
        drag = cam[cam.index("static void drag_cb("):cam.index("static void tap_cb(")]
        self.assertNotIn("watch_open_alert_messages(", drag)
        self.assertIn("lv_anim_delete(s_root, root_y_cb);", drag)


class GrabberNeverStuckHalfway(unittest.TestCase):
    """19 Dec 2:27 PM (photo): after a swipe up the player stayed halfway up over Now Playing and
    ignored taps. The release came as a lost press (or not at all), which the drag never handled.
    Now RELEASED and PRESS_LOST both end the drag, the player keeps the press while it moves, and a
    drag with no finger news for CAM_GRAB_STALE_MS ends on its own."""

    def test_every_way_a_press_ends_finishes_the_drag(self):
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("lv_obj_add_event_cb(s_root, drag_cb, LV_EVENT_PRESS_LOST, NULL);", cam)
        self.assertIn("lv_obj_add_flag(s_root, LV_OBJ_FLAG_PRESS_LOCK);", cam)
        self.assertIn("if (s_drag && s_root && now_ms() - s_drag_at > CAM_GRAB_STALE_MS) drag_end();", cam)
        self.assertIn("if (s_drag) drag_end();", cam)
        fa = cam[cam.index("static void free_all(void)"):]
        self.assertIn("s_drag = false;", fa[:fa.index("\n}\n")])


class ClipStartsEvenWhenPsramIsTight(unittest.TestCase):
    """19 Dec 2:24 PM: the still showed and the clip never started (no rim), with the Mac's frames all
    served. Unconfirmed (no keychain log reachable): two 464 px buffers (~860 KB PSRAM) not there.
    Now one buffer is enough to play, a refused start retries a second later (5 times), and both
    cases leave a perf note with the largest PSRAM block."""

    def test_one_buffer_fallback_and_retry(self):
        play = (FW / "camplay.c").read_text()
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("if (a && !b && size == CAMPLAY_FULL) {", play)
        self.assertIn("int k = s.front < 0 || !s.px[1] ? 0 : 1 - s.front;", play)
        self.assertIn('camplay_noroom', play)
        self.assertIn("if (camplay_playing(s_img)) {\n                camplay_set_ring(s_ring);", cam)
        self.assertIn("s_clip_retry_at = now_ms() + 1000;", cam)


class PlayerModeFreesBehindTheClip(unittest.TestCase):
    """Owner, 19 Dec 2:37 PM: "if we're playing a video, can't we dump everything else from memory, and
    then as soon as the video is swiped away, we reload memory?" (memory audit 19 Dec, #5). Once the
    full-screen player has landed, the pal's frames, stage and quick-ask stills, the Watch face's
    backdrop and card pictures and the Messages card's still copy go back to PSRAM; closing builds
    them again. One owner flag; one perf note per player; a failed rebuild never crashes."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()
        self.spr = (FW / "sprites.c").read_text()
        self.hw = (FW / "home_watch.c").read_text()

    def body(self, src, head):
        b = src[src.index(head):]
        return b[:b.index("\n}\n")]

    def test_on_once_the_player_has_landed_off_when_it_goes(self):
        done = self.body(self.cam, "static void open_done_cb(lv_anim_t *a)")
        self.assertIn("player_mode(true);", done)
        fa = self.body(self.cam, "static void free_all(void)")
        self.assertLess(fa.index("player_mode(false);"), fa.index("avatar_cover(false);"))   # rebuilt, then uncovered
        lv = self.body(self.cam, "static void leave(bool slide)")
        self.assertLess(lv.index("player_mode(false);"), lv.index("avatar_cover(false);   // home shows through"))
        gg = self.body(self.cam, "static void grab_gone_cb(lv_anim_t *a)")
        self.assertLess(gg.index("free_all();"), gg.index("watch_open_alert_messages"))   # before Messages opens

    def test_one_owner_flag(self):
        pm = self.body(self.cam, "static void player_mode(bool on)")
        self.assertIn("if (on == s_player_mode) return;", pm)
        for call in ("sprites_release_frames(true);", "home_watch_release(true);", "nav_chat_camera_drop_px();",
                     "sprites_release_frames(false);", "home_watch_release(false);"):
            self.assertIn(call, pm)
        self.assertNotIn("ui_backdrop_free", pm)   # the chat's bands stay (taken at boot on purpose)

    def test_the_pal_lets_go_and_comes_back(self):
        rel = self.body(self.spr, "static void frames_release(void)")
        for freed in ("heap_caps_free(s_buf[i]);", "heap_caps_free(s_span[i]);", "heap_caps_free(s_talk_still[i]);", "heap_caps_free(s_stage);"):
            self.assertIn(freed, rel)
        self.assertLess(rel.index("lv_image_set_src(s_img, NULL);"), rel.index("heap_caps_free(s_buf[i]);"))   # nothing draws from them
        self.assertIn("s_dsc[i].data = NULL;", rel)
        reb = self.body(self.spr, "static bool frames_rebuild(void)")
        self.assertIn("playermode_rebuild_fail", reb)
        task = self.spr[self.spr.index("static void player_task(void *arg)"):]
        # first thing in the loop (before a re-size or the switcher touch the buffers); no room: it waits
        self.assertLess(task.index("if (s_rel_req && !s_rel_gone)"), task.index("if (s_resize_w)"))
        self.assertIn("if (!frames_rebuild()) { vTaskDelay(pdMS_TO_TICKS(250)); continue; }", task)
        api = self.body(self.spr, "void sprites_release_frames(bool on)")
        self.assertNotIn("vTaskDelay", api)   # the caller holds the display lock
        self.assertIn("if (s_lend || s_rel_req ||", self.spr)   # no stills loaded while it plays

    def test_watch_face_lets_go_and_is_made_again(self):
        rel = self.body(self.hw, "void home_watch_release(bool on)")
        self.assertIn("pics_free_all();", rel)
        self.assertIn("backdrop_free();", rel)
        self.assertIn("premake_soon();", rel)
        self.assertIn("if (s_bd_busy || s_released) return;", self.hw)
        self.assertIn("if (s_pressed || s_dir || s_released) return;", self.hw)
        self.assertIn("!strcmp(pal ? pal : \"\", s_bd_rel_pal)", self.hw)   # same colours, at once

    def test_one_perf_note(self):
        self.assertEqual(self.cam.count('\\"k\\":\\"playermode\\"'), 1)
        self.assertIn("player_mode_note();", self.cam)


class PlayerOpensLikeItCloses(unittest.TestCase):
    """The player grows in from the stack's place at the top as the black fades in, the exact reverse of
    leave(); its controls come once it has landed, and nothing is tappable or draggable until then."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()

    def test_reverse_of_leave(self):
        op = self.cam[self.cam.index("static void open_anim(void)"):]
        op = op[:op.index("\n}\n")]
        self.assertIn("lv_image_set_scale(s_img, 40);", op)
        self.assertIn("lv_obj_set_y(s_img, -190);", op)
        self.assertIn("lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);", op)
        self.assertIn("lv_anim_path_ease_out", op)
        self.assertIn("#define CAM_OPEN_MS 300", self.cam)
        self.assertIn("if (s_px) {", op)   # no still: only the black fades in
        for o in ("s_words", "s_ring", "s_hint", "s_grab"):
            self.assertIn("lv_obj_add_flag(%s, LV_OBJ_FLAG_HIDDEN);" % o, op)
        self.assertIn("open_anim();", self.cam)
        show = self.cam[self.cam.index("static void show(const char *id"):]
        show = show[:show.index("\n}\n")]
        self.assertNotIn("avatar_cover(true)", show)   # covered once it lands

    def test_nothing_fights_the_open(self):
        self.assertIn("if (s_root && !s_leaving && !s_opening && s_img) {", self.cam)
        self.assertIn("if (s_leaving || s_opening || s_drag || !was_tap()) return;", self.cam)
        self.assertIn("if (s_leaving || s_opening || !was_tap()) return;", self.cam)
        self.assertIn("if (s_leaving || s_opening || !s_grab", self.cam)
        lv = self.cam[self.cam.index("static void leave(bool slide)"):]
        self.assertIn("if (s_opening) {", lv[:lv.index("\n}\n")])   # a close mid-open turns round
        done = self.cam[self.cam.index("static void open_done_cb(lv_anim_t *a)"):]
        self.assertIn("if (!s_root || s_leaving) return;", done[:done.index("\n}\n")])
        fa = self.cam[self.cam.index("static void free_all(void)"):]
        self.assertIn("s_opening = false;", fa[:fa.index("\n}\n")])


class NoPictureSaysSo(unittest.TestCase):
    """Owner, 19 Dec 3:54 PM: the 3:42 Front Yard alert, tapped in the stack, opened on a dark empty
    square (both live view tries had failed on the Mac, and the keychain's still fetch never reached
    it). An opened player with no still says so at once, never waiting on a fetch; the clip still gets
    its try and hides the words if it plays. A live alert still never takes over without a picture."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()
        self.watch = (FW / "watch.c").read_text()

    def test_words_at_once_in_the_square(self):
        sp = self.cam[self.cam.index("static void set_picture(uint16_t *px)"):]
        sp = sp[:sp.index("\n}\n")]
        branch = sp[sp.index("} else if (!s_px && s_over_app) {"):sp.index("} else if (!s_px) {")]
        self.assertIn('lv_label_set_text(s_wait_txt, "No picture this time");', branch)
        self.assertIn("lv_anim_delete(s_shade, shimmer_cb);", branch)   # no shimmer forever
        self.assertIn("lv_obj_remove_flag(s_wait_sub, LV_OBJ_FLAG_HIDDEN);", branch)
        self.assertIn("s_clip_wait = true;", branch)   # the clip still gets its try
        self.assertIn('s_wait_sub = text(s_shade, &inter_regular_17, 0x8A8A90, "The camera didn\'t answer");', self.cam)
        self.assertIn("s_wait_txt = text(s_shade, &inter_semibold_20, 0x8A8A90,", self.cam)

    def test_a_clip_after_all_hides_them(self):
        self.assertIn("camplay_set_ring(s_ring);\n                lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);", self.cam)

    def test_live_alert_rule_unchanged(self):
        self.assertIn("if (s_wait.set && !s_wait.force && !s_wait.px) {", self.cam)

    def test_why_goes_to_the_battery_log(self):
        self.assertIn('\\"k\\":\\"camplayer_nostill\\"', self.watch)
        pl = self.watch[self.watch.index("case J_PLAYER:"):]
        pl = pl[:pl.index("break;")]
        self.assertIn("camera_still(j.id, &card, &st);", pl)
        self.assertIn("esp_wifi_sta_get_ap_info(&ap) == ESP_OK", pl)
        self.assertIn("request_st(path, HTTP_METHOD_GET, NULL, 0, NULL, 0, (char *)jpg, jcap, 6000, st);", self.watch)
