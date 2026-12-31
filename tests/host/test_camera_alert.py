"""Camera alerts full screen (owner, 17 Dec 10:32 PM, mockup camera-alerts-v2.png): the bridge's
picture fills an awake home for 30 s, then slides into the alert stack. No sound, no buzz
(owner, 17 Dec night). cam_alert_logic.c is compiled and run here."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

import lvgl_host as H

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
        self.assertIn('"cameras_app.c" "icons_z.c"', (FW / "CMakeLists.txt").read_text())   # its icon deflated in icons_z.c (27 Dec)
        self.assertIn("IZ_CAMERAS", (FW / "icons_z.h").read_text())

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

    def test_silent_and_timed(self):
        src = (FW / "cam_alert.c").read_text()
        self.assertIsNone(re.search(r"\b(audio_|haptic_|chime)", src))   # no sound, no buzz
        self.assertIn("CAM_ALERT_MS", src)
        self.assertIn("30000", (FW / "cam_alert_logic.h").read_text())

    def test_tell_puffs_opens_messages_listening(self):
        # owner, 18 Dec 6:51 AM: one Tell Puffs button on the full screen; Messages opens with the
        # alert and listens about it (Ask's path), instead of the pal reading the alert out
        # (the button went 21 Dec 8:20 PM, and came back over the video as Add context, owner 22 Dec 9:11 AM)
        src = (FW / "cam_alert.c").read_text()
        self.assertNotIn('"Tell Puffs"', src)
        self.assertIn('text(s_hint, &inter_semibold_20, 0xFFFFFF, "Add context");', src)
        self.assertIn("watch_open_alert_listen(s_fold_id);", src)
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
        self.assertIn("return card_make(id, title, sub, when, focus, false);", self.nav)   # one card, shared with drawings (21 Dec)
        card = self.nav[self.nav.index("static bool card_make("):]
        card = card[:card.index("\n}\n")]
        self.assertNotIn('"Tell Puffs"', card)   # owner, 21 Dec 8:20 PM: no Tell Puffs under it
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
        # packed to 565 by camplay_pack565 (22 Dec: four pixels a step), the same formula
        self.assertIn("((c[0] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[2] >> 3)", (FW / "camplay_logic.c").read_text())
        self.assertIn("camplay_pack565(s_blk, px + at, n);", play)
        self.assertIn("else if (i == 0 && st == 404) raw = true;", play)
        self.assertIn("s.due = t0 + s.gap;", play)
        self.assertIn("cam_ask(bytes + 16)", play)   # 16-byte aligned (bigbuf, only when it fits)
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
        self.assertIn("s_cam_off_activity = hold;", keep[:600])   # a camera wake from the dot still goes back to it

    # test_full_screen_laid_out_like_the_messages_card: retired 18 Dec evening (no clips: Sharp still + Live on tap, camera-still-live.png)

    def test_messages_clip_starts_fast(self):
        # owner, 18 Dec 1:25 PM: tap -> Messages -> picture -> playing "still a bit laggy"
        play = (FW / "camplay.c").read_text()
        start = play[play.index("void camplay_start("):play.index("bool camplay_playing(")]
        self.assertIn("if (s_wake) s_wake();", start)   # no half-second nap before frame 0
        fetch = play[play.index("static void frame_done("):play.index("void camplay_tick(void)")]
        self.assertIn("card_write(id, i, s_jpg, n)", fetch)   # frames from the Mac land on the card as they play
        self.assertIn("card_done(id, i);", fetch)
        watch = (FW / "watch.c").read_text()
        self.assertIn("camplay_set_wake(wake_worker);", watch)
        self.assertIn("case J_WAKE:", watch)

    def test_battery_log_marks_camera_wakes(self):
        c = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "main.c").read_text()
        self.assertIn('if (s_screen != SCREEN_AWAKE) batlog("wake: camera");', c)



class MessagesClipSize(unittest.TestCase):
    def test_square(self):
        # owner, 18 Dec 10:41 AM: the clip in Messages was "a little skinny" (camera-messages-size.png)
        nav = (FW / "nav.c").read_text()
        # owner, 18 Dec 1:06 PM: "What about 350px. Do it and ship it." (scaled from the 288 px frames)
        # 18 Dec 5:21 PM: the Mac's still at its exact size; 22 Dec 7:02 AM: the media bubble made from that still;
        # 8:22 AM: a full message bubble, 366 x 274, a centre crop (never stretched)
        self.assertIn("#define CAMCARD_SRC_PX CAM_STILL_PX", nav)
        self.assertIn("#define CAMCARD_W      MEDIA_BUBBLE_W", nav)
        self.assertIn("#define CAMCARD_H      MEDIA_BUBBLE_H", nav)
        self.assertIn("#define MEDIA_BUBBLE_W 366", (FW / "cam_alert_logic.h").read_text())


class TellPuffsTap(unittest.TestCase):
    """Owner, 18 Dec 9:53 AM: Tell Puffs took a tap or two. The full screen is on the top layer,
    so home's drag flag can be stale there; its buttons judge a tap by their own touch."""

    def test_own_tap_check_and_press_feel(self):
        a = (FW / "cam_alert.c").read_text()
        self.assertNotIn("nav_last_was_drag()", a)
        self.assertEqual(a.count("if (s_leaving || s_opening || !was_tap()) return;"), 1)   # Add context (owner, 22 Dec 9:11 AM)
        self.assertIn("ui_press_add(s_hint);", a)
        self.assertIn("lv_obj_add_event_cb(s_hint, down_cb, LV_EVENT_PRESSED, NULL);", a)
        self.assertIn("lv_obj_add_event_cb(s_hint, tell_cb, LV_EVENT_CLICKED, NULL);", a)
        self.assertIn("if (s_leaving || s_opening || s_drag || !was_tap()) return;", a)   # the tap (not after a grabber drag)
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
        ON, OFF, CHECK, NIGHT = 0, 1, 2, 3
        for stage in (0, 1, 2):
            for quiet in (False, True):
                self.assertEqual(w(False, stage, quiet, False), ON)   # plugged in
        self.assertEqual(w(True, 0, True, False), ON)      # awake: on, even at night
        self.assertEqual(w(True, 1, False, False), ON)     # the Z's
        self.assertEqual(w(True, 2, False, False), CHECK)  # off
        self.assertEqual(w(True, 1, True, False), NIGHT)   # night: hourly (owner, 20 Dec 10:59 PM), off before that
        self.assertEqual(w(True, 2, True, False), NIGHT)
        self.assertEqual(w(True, 2, True, True), NIGHT)
        self.assertEqual(w(True, 1, False, True), CHECK)   # battery-test switch: the Z's like the dot
        m = (FW / "main.c").read_text()
        self.assertIn("cam_wifi_t rw = cam_rest_wifi(!p.usb, stage, quiet, REST_WIFI_OFF);", m)
        self.assertIn("if (base && (rw == CAM_WIFI_CHECK || night)) {", m)

    def test_back_to_off_after_an_alert(self):
        m = (FW / "main.c").read_text()
        self.assertIn("s_cam_off_activity = from != SCREEN_AWAKE ? s_last_activity : NO_CAM;", m)
        self.assertIn("if ((cam_off || ours) && s_on_battery) {", m)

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
        job = self.watch[self.watch.index("static bool camera_job("):]
        job = job[:job.index("\n}\n")]
        self.assertLess(job.index("cam_alert_offer(id, where, line, NULL);"), job.index("watch_camera_still_full(id, &side)"))
        self.assertIn("cam_alert_update(id, where, line, px, side);", job)
        self.assertIn('"/camera/frame?id=%s&f=still"', self.watch)

    def test_shimmer_then_picture_drawn_one_to_one(self):
        # no "Getting the picture" words since 19 Dec 9:27 AM: the shimmer alone
        self.assertIn("LV_ANIM_REPEAT_INFINITE", self.cam)
        self.assertIn("#define CAM_FULL_PX CAM_STILL_PX", self.cam)
        self.assertNotIn("lv_image_set_scale(s_img, 256", self.cam)
        # the clip plays once over the still, then holds (owner, 18 Dec 9:02 PM: "The event's clip, smooth")
        self.assertIn("camplay_start(s_img, clip, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", self.cam)

    def test_second_line_is_one_line(self):
        self.assertIn("lv_label_set_long_mode(s_where, LV_LABEL_LONG_DOT);", self.cam)
        self.assertIn("lv_obj_set_width(s_where, CAM_LINE2_W);", self.cam)

    def test_update_only_for_the_alert_showing_or_waiting(self):
        tick = self.cam[self.cam.index("void cam_alert_tick(void)"):]
        self.assertIn("if (s_root && !s_leaving && !strcmp(s_id, id))", tick)
        self.assertIn("else if (s_wait.set && !strcmp(s_wait.id, id))", tick)

    def test_still_mode_one_buffer(self):
        self.assertIn("size == CAMPLAY_STILL || one ? NULL : cam_ask", self.play)
        self.assertIn('"/camera/frame?id=%s&f=still"', self.play)
        self.assertIn("if (still) s.on = false;", self.play)



class LeavesNothingBehind(unittest.TestCase):
    """30 Dec: no list, no count, no bar, no card in Messages: only Add context makes one."""
    def setUp(self):
        self.watch = (FW / "watch.c").read_text()
        self.nav = (FW / "nav.c").read_text()
        self.play = (FW / "camplay.c").read_text()

    def test_no_card_on_arrival(self):
        job = H.func(self.watch, "static bool camera_job(")
        for gone in ("nav_chat", "cam_px_stash", "s_d.items"):
            self.assertNotIn(gone, job)
        for gone in ("cam_preload", "cam_seen", "s_thumb", "s=thumb", "CAM_PINK", "s_visit", "J_NOWSTILL"):
            self.assertNotIn(gone, self.watch)
        self.assertEqual(self.watch.count("nav_chat_camera(id,"), 1)   # Add context's
        self.assertIn("nav_chat_camera(id,", H.func(self.watch, "static void post_alerts(void)"))
        for f in ("ui_status.c", "ui_status.h", "ui_status_logic.c", "status_bubble.c", "now.c", "home_watch.c"):
            self.assertNotRegex((FW / f).read_text(), r"(?i)visitor|->cam\b|_CAMERA\b")

    def test_a_camera_is_never_an_item(self):
        p = H.func(self.watch, "static void parse_summary(const char *buf)\n{")
        self.assertRegex(p, r"if \(w->cam\) \{[^}]*cams_put\(w\);\s*local_cam_gone\(w->id\);[^}]*\} else if \(s_d\.n < MAX_ITEMS\) s_d\.items\[s_d\.n\+\+\] = \*w;")
        self.assertIn("if (l->cam) continue;", H.func(self.watch, "static void local_merge(bool from_mac)"))

    def test_words_kept_by_id_for_add_context(self):
        W = self.watch
        t = re.search(r"^typedef struct \{ char id\[24\].*witem_t;", W, re.M)[0]
        a = W.index("#define CAMS_N"); b = W.index("static void local_cam_gone(")
        with tempfile.TemporaryDirectory() as d:
            c, x = pathlib.Path(d) / "a.c", pathlib.Path(d) / "a"
            c.write_text("""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define EXT_RAM_BSS_ATTR
""" + t + "\n" + W[a:b] + r"""
int main(void) {
    witem_t w; char l[164], p[164];
    for (int i = 0; i < 9; i++) { memset(&w, 0, sizeof w); snprintf(w.id, 24, "c%d", i); snprintf(w.title, 48, "line %d", i); strcpy(w.source, "Place"); strcpy(w.question, i & 1 ? "Place - more" : ""); cams_put(&w); }
    strcpy(w.title, "better"); cams_put(&w);
    for (int i = 0; i < 9; i++) { snprintf(w.id, 24, "c%d", i); printf("%d", cams_words(w.id, l, 164, p, 164)); }
    printf(" %s|%s", l, p); cams_words("c7", l, 164, p, 164); printf(" %s|%s %d", l, p, cams_words("", l, 164, p, 164)); return 0; }
""")
            subprocess.run(["cc", "-w", "-o", x, c], check=True)
            out = subprocess.run([x], capture_output=True, text=True, check=True).stdout
        self.assertEqual(out, "000111111 better|Place line 7|Place - more 0")
        post = H.func(W, "static void post_alerts(void)")
        self.assertIn("cams_find(s_open_alert)", post)
        self.assertLess(post.index("cams_find(s_open_alert)"), post.index("if (!*id) {"))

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
        self.assertIn("camcard_take(k, &m);", st)
        take = self.nav[self.nav.index("static void camcard_take(int k, media_pic_t *m)"):]
        self.assertIn("if (j != k) camcard_drop_px(j);", take[:take.index("\n}\n")])
        self.assertIn("media_pic_free(&s_camcards[k].pic);", self.nav)   # freed with its card


class TellPuffsGoesOnceUsed(unittest.TestCase):
    """Owner, 20 Dec 7:16 PM: "if I come from a tell puffs button click, I should not see the tell puffs message in
    messages": every way in (the player's button, the talk press, the card's own) takes the card's button away."""
    def test_every_way_in(self):
        n, m = (FW / "nav.c").read_text(), (FW / "main.c").read_text()
        told = n[n.index("void nav_chat_camera_told(const char *id)"):]
        told = told[:told.index("\n}\n")]
        self.assertIn("if (act && kind_of(act) == KIND_ACT) { lv_obj_delete(act); regroup(); }", told)
        mid = n[n.index("static bool chat_card_mid(const char *id)   // display"):]
        self.assertIn("nav_chat_camera_told(id);", mid[:mid.index("\n}\n")])
        tap = m[m.index("case EV_CHAT_TAP:"):]
        self.assertLess(tap.index('if (!strcmp(word, "Tell Puffs")) nav_chat_camera_told(tid);'), tap.index("talk_ask_about(tid);"))



class AddContextFeedsHouseNotes(unittest.TestCase):
    """22 Dec: what's said after Add context goes to the household's camera notes, with the clip's camera and words."""

    def test_the_tap_hands_the_clip_to_house_notes_first(self):
        import pathlib
        a = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "cam_alert.c").read_text()
        f = a[a.index("static void tell_cb(lv_event_t *e)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("house_notes_clip(lv_label_get_text(s_where), lv_label_get_text(s_line));", f)
        self.assertLess(f.index("house_notes_clip("), f.index("cam_alert_tell();"))
        self.assertIn('#include "sdkconfig.h"\n#if CONFIG_PUFFS_LIVE_VOICE\n#include "house_notes.h"', a)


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
        job = self.watch[self.watch.index("static bool camera_job("):]
        job = job[:job.index("\n}\n")]
        self.assertLess(job.index("cam_alert_update(id, where, line, px, side);"), job.index("if (px) camplay_cache(id);"))
        # the still's own "done 0" mustn't count as a clip already on the card
        self.assertIn("if (card_frames(id, NULL) > 0) { remember(id); return; }", self.play)

    def test_clip_never_outlives_its_picture(self):
        # the clip's restore picture is the still: freeing the still stops the clip first
        drop = self.nav[self.nav.index("static void camcard_drop_px("):]
        drop = drop[:drop.index("\n}\n")]
        self.assertLess(drop.index("camplay_stop(s_camcards[k].im);"), drop.index("media_pic_free"))
        pic = self.cam[self.cam.index("static void set_picture("):]
        self.assertLess(pic.index("camplay_stop(s_img);"), pic.index("bigbuf_put(s_px)"))


class CamerasAppNames(unittest.TestCase):
    """Owner's photo, 18 Dec 9:35 PM ("Some overlapping text"): a tile's name wrapped onto the time."""

    def test_name_is_one_line(self):
        app = (FW / "cameras_app.c").read_text()
        self.assertNotIn("fill_cams", app)   # the grid went (owner's card, 18 Dec 9:40 PM)
        self.assertIn("enum { PG_TODAY, PG_SET, PG_NOTES, PG_N };", app)   # Notes: owner's card, 22 Dec 9:21 AM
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

    def test_the_player_opens(self):
        opener = self.body(self.watch, "void watch_open_camera(")
        self.assertIn("post_job(J_PLAYER, id, \"\");", opener)
        self.assertIn("post_job(J_ACT, id, \"done\");", opener)   # opening it clears it from the stack
        self.assertIn("cam_alert_play(j.id, where, line, still, side);", self.watch)
        # Tell Puffs still goes to Messages, listening
        self.assertIn("void watch_open_alert_listen(const char *id) { open_alert_messages(id);", self.watch)

    def test_messages_card_is_a_still_that_opens_the_player(self):
        self.assertNotIn("camplay_start", self.nav)   # no clip ever plays in Messages
        self.assertNotIn("s_camcard_play", self.nav)
        self.assertIn("lv_obj_add_event_cb(clip, camcard_tap_cb, LV_EVENT_CLICKED, NULL);", self.nav)
        self.assertIn("watch_open_camera(s_camcards[k].id,", self.body(self.nav, "static void camcard_tap_cb("))
        self.assertIn("LV_SYMBOL_PLAY", self.nav)   # the play mark on the still

    def test_the_player_plays_once_and_a_tap_closes_it(self):
        self.assertIn("camplay_start(s_img, clip, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", self.cam)
        tap = self.body(self.cam, "static void tap_cb(")
        self.assertIn("leave(false);", tap)
        self.assertNotIn("watch_open_alert_id", tap)   # never Messages from the player
        self.assertIn("offer(id, where, line, px, side, true, false, true); }", self.cam)
        # opened over the stack: no 30 s slide-away, and the stack under it doesn't count as busy
        self.assertIn("if (!s_opened && cam_alert_close_due(on, passed, since)) {", self.cam)   # 30 s, once played
        self.assertIn("else if (!app_screen_awake() || (talking && !s_still_only)) leave(false);", self.cam)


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
        self.assertIn("camplay_start(s_img, clip, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", self.cam)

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
        fn = play[play.index("static void cache_clip(const char *id)\n{"):]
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
        self.assertIn("if (s_clip_wait && now_ms() >= s_clip_retry_at && (camplay_cached(clip) || now_ms() - s_still_at > 8000)   // on the card", self.cam)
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
        self.assertIn("if (!pre && side == CAM_ALERT_PX && !camplay_fits(free_now, largest, side, bufs)) {", c)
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

    def test_mic_before_add_context(self):   # Tell Puffs, back as Add context (owner, 22 Dec 9:11 AM)
        cam = (FW / "cam_alert.c").read_text()
        self.assertEqual(cam.count("mic_glyph(s_hint);"), 1)
        self.assertLess(cam.index("mic_glyph(s_hint);"), cam.index('"Add context");'))
        self.assertNotIn('"Tell Puffs"', cam)
        self.assertIn('text(s_hint, &inter_semibold_20, 0xFFFFFF, "Tap to close");', cam)   # over the Cameras app, unchanged
        self.assertIn("if (s_hint) lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_HIDDEN);", cam)

    def test_add_context_only_on_the_video(self):
        # a drawing keeps its picture alone; the button is the video player's, not the Messages card's
        cam = (FW / "cam_alert.c").read_text()
        sh = cam[cam.index("static void show("):]
        sh = sh[:sh.index("\n}\n")]
        still = sh[sh.index("if (still) {   // a drawing"):sh.index("} else if (over_app && !opened) {")]
        self.assertIn("lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);", still)
        self.assertNotIn("Add context", still)
        self.assertLess(sh.index("if (still) {   // a drawing"), sh.index('"Add context");'))
        self.assertLess(sh.index('"Tap to close");'), sh.index('"Add context");'))
        clk = sh[sh.index("lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 40);"):]
        self.assertLess(clk.index("if (still) {"), clk.index("tell_cb"))
        self.assertLess(clk.index("} else if (over_app && !opened) {"), clk.index("tell_cb"))
        opn = cam[cam.index("static void open_done_cb(lv_anim_t *a)"):]
        opn = opn[:opn.index("\n}\n")]
        self.assertLess(opn.index("if (!s_still_only) {"), opn.index("if (s_hint) lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_HIDDEN);"))
        nav = (FW / "nav.c").read_text()
        self.assertNotIn('"Add context"', nav)
        self.assertNotIn('"Tell Puffs", 0x3A3A3C', nav)

    def test_add_context_tap_folds_into_messages(self):
        # the tap goes the talk press's way: cam_alert_tell, the frame into its card, Messages listening
        cam = (FW / "cam_alert.c").read_text()
        b = cam[cam.index("static void tell_cb("):]
        b = b[:b.index("\n}\n")]
        self.assertIn("cam_alert_tell();", b)
        t = cam[cam.index("bool cam_alert_tell(void)"):]
        t = t[:t.index("\n}\n")]
        self.assertIn("bool fold = fold_begin();", t)
        self.assertIn('use_log("camera player: Add context or a talk press, to Messages listening (%s)"', t)
        self.assertIn("watch_open_alert_listen(s_fold_id);", t)
        self.assertIn("cam_fold_at(v, s_fold_cx, s_fold_cy, &x, &y, &h);", cam)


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
        self.assertIn("else if (!app_screen_awake() || (talking && !s_still_only)) leave(false);", cam)   # sleep or an ask ends it


class PlayerPushedUp(unittest.TestCase):
    """Owner, 20 Dec 6:16 PM: Alerts and the video share one swipe-up library and the mirrored grab bar. From anywhere
    on the player, over an app too. (19 Dec 2:27 PM: a lost press left it halfway up; the library reads the pointer, so
    there is no event to lose.)"""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()

    def test_the_shared_library(self):
        self.assertIn("PLAYER_PULL = { UI_SHEET_UP, 3, push_can, push_begin, push_move, push_end };", self.cam)
        self.assertEqual(self.cam.count("ui_sheet_pull_add(&PLAYER_PULL);"), 1)
        self.assertIn("static bool push_can(lv_point_t p0) { (void)p0; return s_root && !s_leaving && !s_opening && !s_qr_page; }", self.cam)
        for old in ("drag_cb", "drag_end", "CAM_GRAB", "s_grab"):
            self.assertNotIn(old, self.cam)

    def test_gone_or_back(self):
        e = self.cam[self.cam.index("static void push_end("):]
        e = e[:e.index("\n}\n")]
        self.assertIn("if (!ours) return;", e)              # freed under the finger: left alone
        self.assertIn("if (gone) leave_begin();", e)
        self.assertIn("gone ? -466 : 0, v, UI_SHEET_RESPONSE, UI_SHEET_DAMPING", e)
        fa = self.cam[self.cam.index("static void free_all(void)"):]
        fa = fa[:fa.index("\n}\n")]
        self.assertIn("s_drag = false;", fa)
        self.assertIn("gp_spring_stop(&s_y);", fa)          # no spring moves the next player
        self.assertNotIn("watch_open_alert_messages(", self.cam)   # a swipe up is never Messages (19 Dec 2:26 PM crash)
        self.assertIn("if (s_leaving || s_opening || s_drag || !was_tap()) return;", self.cam)
        self.assertIn("if (s_root && !s_leaving && !s_drag) {", self.cam)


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


class CamerasTodayShowsEvents(unittest.TestCase):
    """Owner, 20 Dec 4:28 PM: "Nothing showing up on camera today view". The Mac was asleep (16:13-16:30), one ask
    failed, and Today stayed a bare title for good: no words, no retry, and the list from before thrown away."""

    def setUp(self):
        self.a = (FW / "cameras_app.c").read_text()

    def fn(self, head):
        f = self.a[self.a.index(head):]
        return f[:f.index("\n}\n")]

    def test_never_a_bare_title(self):
        f = self.fn("static void fill_today(")
        say = f.index('s_away ? "Your Mac is asleep or offline" : "Loading"')
        self.assertLess(say, f.index("if (!s_d) return;"))
        self.assertIn("if (!s_d->nev && !s_away) {", f)   # "Nothing yet today" only when the Mac said so

    def test_asks_again_while_open(self):
        w = self.fn("static void worker(")
        self.assertIn("s_open && s_away ? pdMS_TO_TICKS(wait) : portMAX_DELAY", w)   # closed: asleep, no polling
        self.assertIn("wait * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : wait * 2", w)
        self.assertIn("if (s_open && !s_away) { s_away = true; fill(PG_TODAY); }", w)
        self.assertIn("s_away = false;", w[w.index("s_d = d;"):])

    def test_last_list_kept_for_today_only(self):
        self.assertIn("data_drop_px(s_d);", self.fn("void camapp_hidden("))
        self.assertNotIn("s_d = NULL", self.fn("void camapp_hidden("))
        self.assertIn("!same_day(s_got_at, time(NULL))", self.fn("void camapp_shown("))
        self.assertIn("d->thumb[i] = NULL;", self.fn("static void data_drop_px("))   # never drawn once freed


class CamerasPagesSlide(unittest.TestCase):
    """Owner, 20 Dec 4:28 PM: "Need a slide animation and use the small / long icons at the bottom. Use whatever
    style we have for music and repurpose it here. Make this a reusable component"."""

    def setUp(self):
        self.p, self.a, self.m = ((FW / f).read_text() for f in ("ui_pager.c", "cameras_app.c", "music.c"))

    def test_one_component(self):
        self.assertIn('"ui_pager.c"', (FW / "CMakeLists.txt").read_text())
        self.assertIn("ui_pager_create(&s_pager, panel, PG_N, NULL);", self.a)
        self.assertNotIn("LV_OBJ_FLAG_HIDDEN", self.a)                       # pages slide, never pop
        self.assertIn("s_dots = ui_dots_create(panel, PAGES);", self.m)      # Sonos' dots are the same ones
        self.assertIn("ui_dots_set(s_dots, s_cur);", self.m)
        h = (FW / "ui_pager.h").read_text()
        self.assertIn("#define UI_DOT_W     7 ", h)
        self.assertIn("#define UI_DOT_LONG  18 ", h)

    def test_slides_like_sonos(self):
        self.assertIn("ui_carousel_settle(pg, strip_apply, NULL, pg->off, page, UI_PAGER_W, v);", self.p)   # the shared carousel (23 Dec)
        self.assertIn("ui_carousel_settle(&s_off, strip_apply, NULL, s_off, page, PAGE_W, v);", self.m)
        self.assertIn("if (dx <= dy || nav_pull_down_on() || s_held) { pg->mode = -1; return; }", self.p)    # up and down stays the page's or the pull's
        self.assertIn("ui_press_cancel();", self.p)                          # a swipe never also opens the row it began on

    def test_one_owner_of_the_finger(self):
        nav = (FW / "nav.c").read_text()
        pull = nav[nav.index("static void pull_down_tick("):]
        self.assertIn("|| ui_pager_dragging()) { s_pd.mode = -1; return; }", pull[:pull.index("s_pd.mode = 2;")])
        self.assertIn("bool nav_pull_down_on(void) { return s_pd.mode == 2; }", nav)

    def test_closing_mid_swipe_lets_go(self):   # left held, no app could be pulled down any more
        go = self.p[self.p.index("void ui_pager_go("):]
        self.assertIn("if (s_held == pg) s_held = NULL;", go[:go.index("\n}\n")])
        up = self.p[self.p.index("!= LV_INDEV_STATE_PRESSED"):self.p.index("if (pg->mode == -1) return;")]
        self.assertIn("if (s_held == pg) s_held = NULL;", up)   # and at every lift
        hid = self.a[self.a.index("void camapp_hidden("):]
        self.assertIn("ui_pager_go(&s_pager, PG_TODAY, false);", hid)

    def test_words_before_pictures(self):
        w = self.a[self.a.index("static void worker("):]
        self.assertLess(w.index("for (int k = 0; k < PG_N; k++) fill(k);"), w.index('"s=thumb"'))
        self.assertIn("if (s_open && s_d == d && have) {", w)


class TodayRowOpensThePlayer(unittest.TestCase):
    """Owner, 19 Dec 12:51 PM: tapping an event in the Cameras app's Today didn't play the video, and
    there was no Tell Puffs. Cause: the row used the old replay (no clip caching, "Tap to close", and
    with no still kept the clip never started). Now it opens the same player as everywhere."""

    def test_row_opens_the_player_and_caches_its_clip(self):
        app = (FW / "cameras_app.c").read_text()
        w = app[app.index("if (j.kind == 2) {"):]
        w = w[:w.index("continue;")]
        self.assertIn("cam_alert_play(j.id, j.where, j.line, px, side);", w)
        self.assertIn("watch_cache_clip(j.id);", w)
        self.assertIn("case J_CACHE:", self.watch if hasattr(self, "watch") else (FW / "watch.c").read_text())   # by the task that plays it
        self.assertNotIn("cam_alert_replay(", app)

    def test_clip_plays_even_without_a_still(self):
        cam = (FW / "cam_alert.c").read_text()
        self.assertIn("if (s_clip_wait && now_ms() >= s_clip_retry_at && (camplay_cached(clip) || now_ms() - s_still_at > 8000)   // on the card", cam)
        self.assertIn("s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", cam)
        self.assertNotIn('"No picture"', cam)


class ClipNeverCutShortByAHiccup(unittest.TestCase):
    """19 Dec 1:14 PM: a driveway alert's still showed but the clip never moved (the Mac had all 25
    frames). Two keychain causes: a failed frame request counted as the clip's end (and a short pass
    was saved as the whole clip), and the JPEG block buffer grew for 464 px frames in internal RAM,
    which had no 22 KB block left. Now only a 404 ends a clip, other failures retry, and the block
    lives in PSRAM, sized once for the biggest frame."""

    def setUp(self):
        self.play = (FW / "camplay.c").read_text()

    def test_only_404_ends_the_clip(self):
        cache = self.play[self.play.index("static void cache_clip(const char *id)\n{"):]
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
        self.assertIn("if (camplay_playing(s_img)) {\n                if (!s_still_only) camplay_set_ring(s_ring);", cam)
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
        lv = self.body(self.cam, "static void leave_begin(void)")
        self.assertLess(lv.index("player_mode(false);"), lv.index("avatar_cover(false);   // home (or the app) is under it"))

    def test_one_owner_flag(self):
        pm = self.body(self.cam, "static void player_mode(bool on)")
        self.assertIn("if (on == s_player_mode) return;", pm)
        for call in ("arena_lend(SPR_LEND_CAMERA, true);", "home_watch_release(true);", "nav_chat_camera_drop_px();",
                     "arena_lend(SPR_LEND_CAMERA, false);", "home_watch_release(false);"):
            self.assertIn(call, pm)
        self.assertNotIn("ui_backdrop_free", pm)   # the chat's bands stay (taken at boot on purpose)

    def test_the_pal_lets_go_and_comes_back(self):
        rel = self.body(self.spr, "static void frames_release(void)")
        for freed in ("bigbuf_put(s_buf[i]);", "heap_caps_free(s_span[i]);", "heap_caps_free(s_talk_still[i]);"):
            self.assertIn(freed, rel)
        self.assertNotIn("heap_caps_free(s_stage);", rel)   # The 32 KB stage stays (test_face_stage_stream)
        self.assertLess(rel.index("lv_image_set_src(s_img, NULL);"), rel.index("bigbuf_put(s_buf[i]);"))   # nothing draws from them
        self.assertIn("s_dsc[i].data = NULL;", rel)
        reb = self.body(self.spr, "static bool frames_rebuild(void)")
        self.assertIn("playermode_rebuild_fail", reb)
        task = self.spr[self.spr.index("static void player_task(void *arg)"):]
        # first thing in the loop (before a re-size or the switcher touch the buffers); no room: it waits
        self.assertLess(task.index("if ((s_rel_req || wd_release) && !s_rel_gone)"), task.index("if (s_resize_w)"))
        self.assertIn("if (!s_resize_w && !frames_rebuild()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FACE_RETRY_MS)); continue; }", task)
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
        # 20 Dec: slides down opaque as one still picture (CameraPlayerSlidesStill), no scale, no fade
        self.assertIn("slide(-466, 0, true, open_done_cb);", op)
        self.assertIn("lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);", op)
        self.assertIn("#define CAM_OPEN_MS 300", self.cam)
        for o in ("s_words", "s_ring", "s_hint"):
            self.assertIn("lv_obj_add_flag(%s, LV_OBJ_FLAG_HIDDEN);" % o, op)
        self.assertIn("open_anim();", self.cam)
        show = self.cam[self.cam.index("static void show(const char *id"):]
        show = show[:show.index("\n}\n")]
        self.assertNotIn("avatar_cover(true)", show)   # covered once it lands

    def test_nothing_fights_the_open(self):
        self.assertIn("if (s_root && !s_leaving && !s_opening && s_img) {", self.cam)
        self.assertIn("if (s_leaving || s_opening || s_drag || !was_tap()) return;", self.cam)
        self.assertIn("if (s_leaving || s_opening || !was_tap()) return;", self.cam)   # Add context
        lv = self.cam[self.cam.index("static void parts_hide(void)"):]
        self.assertIn("if (s_opening) s_opening = false;", lv[:lv.index("\n}\n")])   # a close mid-open turns round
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
        sp = self.cam[self.cam.index("static void set_picture(uint16_t *px, int side)"):]
        sp = sp[:sp.index("\n}\n")]
        branch = sp[sp.index("} else if (!have_still() && s_over_app) {"):sp.index("} else if (!have_still()) {")]
        self.assertIn('lv_label_set_text(s_wait_txt, "No picture this time");', branch)
        self.assertIn("lv_anim_delete(s_shade, shimmer_cb);", branch)   # no shimmer forever
        self.assertIn("lv_obj_remove_flag(s_wait_sub, LV_OBJ_FLAG_HIDDEN);", branch)
        self.assertIn("s_clip_wait = true;", branch)   # the clip still gets its try
        self.assertIn('s_wait_sub = text(s_shade, &inter_regular_17, 0x8A8A90, "The camera didn\'t answer");', self.cam)
        self.assertIn("s_wait_txt = text(s_shade, &inter_semibold_20, 0x8A8A90,", self.cam)

    def test_a_clip_after_all_hides_them(self):
        self.assertIn("camplay_set_ring(s_ring);   // (an animated drawing: no ring, as its still had none)\n                lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);", self.cam)

    def test_live_alert_rule_unchanged(self):
        self.assertIn("if (s_wait.set && !s_wait.force && !s_wait.px) {", self.cam)

    def test_why_goes_to_the_battery_log(self):
        self.assertIn('\\"k\\":\\"camplayer_nostill\\"', self.watch)
        pl = self.watch[self.watch.index("case J_PLAYER:"):]
        pl = pl[:pl.index("case J_CAMSTILL:")]
        self.assertIn("camera_still(j.id, &card, &st, &side);", pl)
        self.assertIn("esp_wifi_sta_get_ap_info(&ap) == ESP_OK", pl)
        self.assertIn("request_st(path, HTTP_METHOD_GET, NULL, 0, NULL, 0, (char *)jpg, jcap, 6000, st);", self.watch)


class OneDecoderOneAtATime(unittest.TestCase):
    """20 Dec: Cameras' task and watch's worker shared one JPEG decoder (and its block) with no lock: two stills at
    once could write through each other. Every use, the idle release too, is under s_dec_mu now."""

    def test_every_use_is_locked(self):
        c = (FW / "camplay.c").read_text()
        body = lambda h: (lambda b: b[:b.index("\n}\n")])(c[c.index(h):])
        d = body("static bool decode_sz(const uint8_t *in, int len, uint16_t *px, int side, int *got_side, int gen)\n{")
        self.assertLess(d.index("xSemaphoreTake(s_dec_mu, portMAX_DELAY);"), d.index("decode_locked("))
        self.assertLess(d.index("decode_locked("), d.index("xSemaphoreGive(s_dec_mu);"))
        self.assertEqual(c.count("decode_locked("), 3)          # declared, defined, called once: from decode_sz
        r = body("static void idle_release(void)")
        self.assertLess(r.index("xSemaphoreTake(s_dec_mu, 0)"), r.index("jpeg_dec_close(s_dec)"))
        self.assertLess(r.index("s_blk_len = 0;"), r.index("xSemaphoreGive(s_dec_mu);"))
        # a drawing's scaled decode (draw.c, 21 Dec) uses the same decoder under the same lock
        sc = body("static bool decode_crop(const uint8_t *in, int len, uint16_t *px, int side, int rows, draw_row_fn put, void *ctx)\n{")
        self.assertLess(sc.index("xSemaphoreTake(s_dec_mu, portMAX_DELAY);"), sc.index("jpeg_dec_parse_header("))
        self.assertLess(sc.rindex("jpeg_dec_close(s_dec)"), sc.rindex("xSemaphoreGive(s_dec_mu);"))
        cc = body("static void cam_closed_release(void)")   # the camera closed: the decoder goes under the same lock (28 Dec)
        self.assertLess(cc.index("xSemaphoreTake(s_dec_mu, 0)"), cc.index("jpeg_dec_close(s_dec)"))
        self.assertLess(cc.index("jpeg_dec_close(s_dec)"), cc.index("xSemaphoreGive(s_dec_mu);"))
        rest = c.replace(body("static bool decode_locked(const uint8_t *in, int len, uint16_t *px, int side, int *got_side)\n{"), "").replace(r, "").replace(sc, "").replace(cc, "")
        self.assertNotRegex(rest, r"jpeg_dec_(open|close|process|parse_header)\(")
        self.assertIn("xSemaphoreCreateMutexStatic", c)         # made before any task: never two of them


class CameraPlayerSlidesStill(unittest.TestCase):
    """Owner 20 Dec 12:33 PM: the player opened from Cameras > Today was very laggy: the still was re-scaled every
    frame while the black faded in over a pal still drawing. Now the still is made full size once, the opaque player
    slides on a held pal, the clip starts once it has landed, and leaving freezes the clip's frame and slides it up."""

    def setUp(self):
        self.cam = (FW / "cam_alert.c").read_text()

    def body(self, start):
        b = self.cam[self.cam.index(start):]
        return b[:b.index("\n}\n")]

    def test_still_slides(self):
        op = self.body("static void open_anim(void)")
        self.assertIn("uint16_t *buf = s_px ? camplay_reserve() : NULL;", op)   # the clip's own buffer (CameraPlayerNoExtraAlloc)
        self.assertIn("cam_still_into(buf, s_px);", op)
        sl = self.body("static void slide(int32_t from, int32_t to, bool open, lv_anim_ready_cb_t done)")
        self.assertIn("sprites_hold(SPRITES_HOLD_CAM, true);", sl)
        self.assertNotIn("img_scale_cb", self.cam)   # never re-scaled per frame
        self.assertNotIn("bg_opa_cb", self.cam)      # never faded over the pal
        self.assertIn("if (s_root && !s_leaving && !s_opening && s_img) {", self.cam)   # the clip waits for the landing
        od = self.body("static void open_done_cb(lv_anim_t *a)")
        self.assertIn("sprites_hold(SPRITES_HOLD_CAM, false);", od)
        self.assertIn("sprites_hold(SPRITES_HOLD_CAM, false);", self.body("static void free_all(void)"))
        lv = self.body("static void leave_begin(void)")
        self.assertIn("freeze_frame();", self.body("static void parts_hide(void)"))
        self.assertLess(lv.index("parts_hide();"), lv.index("player_mode(false);"))   # the clip's buffers go first
        self.assertIn("slide(lv_obj_get_y(s_root), -466, false, gone_cb);", self.body("static void leave(bool slide_away)"))
        fz = self.body("static void freeze_frame(void)")
        self.assertIn("camplay_take_frame(s_img, &side)", fz)
        self.assertIn('"camera player %s: %d.%d fps (%d frames in %d ms), still %d px (%s)"', self.cam)
        self.assertIn("#define SPRITES_HOLD_CAM  1024", (FW / "sprites.h").read_text())


class CameraPlayerDecodesStraightTo464(unittest.TestCase):
    """20 Dec 17:35 real use: a camera alert woke a docked keychain with ~735 KB of PSRAM free and slid at 10.6 fps:
    the 352 px still (242 KB) was made first, and the slide's 464 px buffer no longer fitted over the 300 KB floor. The
    player's still is now decoded into that buffer itself (GF, option b); no room: the 352 px still, as before."""

    def setUp(self):
        self.cam, self.play, self.watch = ((FW / f).read_text() for f in ("cam_alert.c", "camplay.c", "watch.c"))

    def fn(self, src, head):
        f = src[src.index(head):]
        return f[:f.index("\n}\n")]

    def test_enlarged_in_place_is_the_same_picture(self):
        import random
        with tempfile.TemporaryDirectory() as d:
            so = pathlib.Path(d) / "c.so"
            subprocess.run(["cc", "-O2", "-shared", "-fPIC", "-o", str(so), str(FW / "cam_alert_logic.c")], check=True)
            lib = ctypes.CDLL(str(so))
            S, D = 352, 464
            rnd = random.Random(1)
            src = (ctypes.c_uint16 * (S * S))(*[rnd.getrandbits(16) for _ in range(S * S)])
            apart, inplace = (ctypes.c_uint16 * (D * D))(), (ctypes.c_uint16 * (D * D))()
            lib.cam_still_into(apart, src)
            at = D * D - S * S
            ctypes.memmove(ctypes.byref(inplace, at * 2), src, S * S * 2)
            lib.cam_still_into(inplace, ctypes.byref(inplace, at * 2))
            self.assertEqual(bytes(apart), bytes(inplace))
            self.assertEqual(at * 2 % 16, 0)

    def test_no_small_still_when_the_big_one_fits(self):
        s = self.fn(self.watch, "static uint16_t *camera_still(")
        p = self.fn(self.watch, "static uint16_t *still_px(")   # its buffer (alert-pic, 27 Dec)
        self.assertIn("CAM_ALERT_PX, 1))", p)            # camplay_reserve's own rule, the floor unchanged
        self.assertIn("if (p) { *full = true; return p; }", p)
        self.assertIn("return heap_caps_aligned_alloc(16, CAM_STILL_PX", p)
        self.assertLess(s.index("px = still_px("), s.index("jpg = psram_malloc_if_room("))
        self.assertIn("#define CAMPLAY_FLOOR (300 * 1024)", (FW / "cam_alert_logic.h").read_text())

    def test_one_owner(self):
        sp = self.fn(self.cam, "static void set_picture(")
        full = sp[sp.index("if (s_px_full) {"):sp.index("} else {")]
        self.assertIn("camplay_adopt(px);", full)
        self.assertNotIn("s_px = px", full)              # never freed twice: camplay's from here
        self.assertLess(sp.index("lv_image_set_src(s_img, NULL);"), sp.index("camplay_adopt(px);"))
        self.assertIn("camplay_unreserve(); s_pre[0] = px;", self.play)
        fa = self.fn(self.cam, "static void free_all(void)")
        self.assertLess(fa.index("lv_obj_delete(s_root)"), fa.index("camplay_unreserve();"))
        self.assertIn("s_px_full = false;", fa)

    def test_a_second_poke_keeps_the_picture(self):      # Claude's line, with or without pixels: no shimmer over it
        self.assertIn("if (have_still() && px) bigbuf_put(px);", self.cam)
        self.assertIn("} else if (!have_still()) {", self.cam)

    def test_messages_card_gets_its_own_size(self):
        job = self.fn(self.watch, "static bool camera_job(")
        self.assertNotIn("watch_camera_still(id)", job)   # an arriving alert makes no card (30 Dec)
        self.assertIn("uint16_t *px = watch_camera_still(j.id);", self.watch)   # Add context's: its own size, from the SD card

    def test_which_path_is_logged(self):
        for how in ('"decoded at full size"', '"352 enlarged"', '"352 fallback"'):
            self.assertIn("s_still_how = " + how, self.cam)


class CameraClipsReallyPlay(unittest.TestCase):
    """Owner, 20 Dec 6:42 PM: "it doesn't look like the videos are actually playing". Every clip since 19 Dec took
    ~14.6 s for 25 frames: after each frame the task that decodes them napped 500 ms, whatever the screen did."""

    def setUp(self):
        self.play = (FW / "camplay.c").read_text()

    def fn(self, head):
        f = self.play[self.play.index(head):]
        return f[:f.index("\n}\n") + 3]

    def test_awake_again_once_a_frame_is_taken(self):
        # the real camplay_wait_ms, run on the host
        c = ("#include <stdbool.h>\n#include <stdint.h>\n#include <stddef.h>\n"
             "static struct { bool on, raw, still, worker; uint16_t *held; int ready; int64_t due; } s;\nstatic int64_t t;\n"
             "static void *s_player;\n"
             "static int64_t now_ms(void) { return t; }\nstatic void lock(void) {}\nstatic void unlock(void) {}\n"
             + self.fn("int camplay_wait_ms(void)") +
             "int ask(int on, int ready, int due) { t = 1000; s.on = on; s.ready = ready; s.due = 1000 + due; return camplay_wait_ms(); }\n"
             "int player(int on) { s_player = &t; int ms = ask(on, -1, -90); s_player = 0; return ms; }\n")
        with tempfile.TemporaryDirectory() as d:
            src, so = pathlib.Path(d) / "w.c", pathlib.Path(d) / "w.so"
            src.write_text(c)
            subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(src)], check=True)
            ask = ctypes.CDLL(str(so)).ask
            self.assertLessEqual(ask(1, 0, 40), 20)      # a frame waiting for the screen: looked at again at once (was 500)
            self.assertLessEqual(ask(1, 1, -90), 20)
            self.assertLessEqual(ask(1, -1, -90), 20)    # late already
            self.assertGreaterEqual(ask(1, -1, -90), 10)  # never a spin: the rest of that core gets its turn
            self.assertEqual(ask(1, -1, 40), 40)
            self.assertEqual(ask(0, -1, -90), 500)       # no clip: as lazy as before
            # 22 Dec: card frames are the clip player's (core 1); the worker isn't woken every 10 ms for them
            self.assertEqual(ctypes.CDLL(str(so)).player(1), 500)

    def test_a_decoded_frame_goes_straight_to_the_screen(self):
        # both fetchers (the worker's and the clip player's) end a frame in frame_done
        self.assertIn("frame_done(k, px, gen, i, got, want, fside, raw, from_card, behind, still, t0, dec, id);\n}",
                      self.fn("void camplay_fetch(void)"))
        self.assertIn("frame_done(k, px, gen, i, got, want, fside, false, true, behind, false, t0, dec, id);",
                      self.fn("static int player_step(void)"))
        f = self.fn("static void frame_done(")
        self.assertTrue(f.rstrip().endswith("if (got == want && fside == CAM_ALERT_PX) camplay_tick();\n}"), f[-200:])

    def test_plays_while_it_downloads(self):
        c = self.fn("static void cache_clip(const char *id)\n{")
        self.assertLess(c.index("coming(id, i + 1);"), c.index("camplay_fetch();"))
        self.assertIn("s_jpg_used = now_ms();", c)
        self.assertLess(c.index("card_frames(id, NULL) > 0"), c.index("sync_connected()"))   # on the card: no Mac needed
        self.assertIn('coming("", 0);', self.fn("void camplay_cache(const char *id)"))
        self.assertIn("s.next >= s_have", self.fn("void camplay_fetch(void)"))   # waits for the download, never asks twice
        self.assertIn("s_have > 0 && !strcmp(s_coming, id)", self.fn("bool camplay_cached("))
        # one JPEG buffer: only the watch worker saves clips
        self.assertNotIn("camplay_cache(", (FW / "cameras_app.c").read_text())

    def test_says_how_fast_it_played(self):
        self.assertIn('use_log("camera clip: %d frames shown, %.1f fps', self.play)
        self.assertIn('use_log("camera clip: stood still %d ms: %s", s.stood, s.stood_why);', self.play)   # 29 Dec: 10.7 s, and no word why
        self.assertIn("clip_log();", self.fn("static void release(bool put_back)"))


class CameraClipsSavedAhead(unittest.TestCase):
    """20 Dec 7:15 PM: a Today video open for 3.2 s never moved, its clip not on the SD card. Saved when the alert
    arrives; a download cut short or an alert that came while away was never tried again."""

    def setUp(self):
        self.play = (FW / "camplay.c").read_text()
        self.watch = (FW / "watch.c").read_text()

    def fn(self, src, head):
        f = src[src.index(head):]
        return f[:f.index("\n}\n") + 3]

    def test_saved_on_arrival(self):
        job = self.fn(self.watch, "static bool camera_job(")
        self.assertIn("if (px) camplay_cache(id);", job)
        self.assertIn("camera_job(j.id, buf, WBUF);", self.watch[self.watch.index("case J_CAMERA:"):][:220])
        self.assertIn("camnew_job(j.id, buf, WBUF);", self.watch[self.watch.index("case J_CAMNEW:"):][:220])
        self.assertIn("in = camera_job(id, buf, cap);", self.fn(self.watch, "static void camnew_job("))
        self.assertIn("camera_job(id, buf, cap);", self.fn(self.watch, "static void pending_ask("))

    def test_an_opened_video_goes_first(self):
        # the real post_job, run on the host with a small queue
        c = ("""#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
""" + self.watch[self.watch.index("typedef enum { J_SAY,"):self.watch.index("static QueueHandle_t s_q;")] + """
static int s_q = 1, s_mu; static job_t Q[6]; static int n; static bool s_front; static char s_player_id[24];
#define pdTRUE 1
#define portMAX_DELAY 0
#define xSemaphoreTake(a, b) (void)s_mu
#define xSemaphoreGive(a) (void)s_mu
#define use_log(...) (void)0
#define strlcpy(d, s, c) snprintf(d, c, "%s", s)
static int xQueueSend(int q, job_t *j, int w) { if (n == 6) return 0; Q[n++] = *j; return 1; }
static int xQueueSendToFront(int q, job_t *j, int w) { if (n == 6) return 0; memmove(Q + 1, Q, n++ * sizeof(*j)); Q[0] = *j; return 1; }
""" + self.fn(self.watch, "static void post_job(") + """
int run(void) {
    post_job(J_ACT, "x", ""); post_job(J_WAKE, "", "");
    if (s_front) return 1;
    post_job(J_PLAYER, "old", "");
    if (!s_front || Q[0].k != J_PLAYER) return 2;
    post_job(J_PLAYER, "new", ""); post_job(J_CACHE, "new", "");
    if (Q[0].k != J_CACHE || strcmp(Q[1].id, "new") || strcmp(s_player_id, "new")) return 3;
    s_front = false; n = 6; post_job(J_CACHE, "y", "");
    return s_front ? 4 : 0;   // no room: nothing is left waiting for a job that never came
}
""")
        with tempfile.TemporaryDirectory() as d:
            src, so = pathlib.Path(d) / "q.c", pathlib.Path(d) / "q.so"
            src.write_text(c)
            subprocess.run(["cc", "-w", "-shared", "-fPIC", "-o", str(so), str(src)], check=True)
            self.assertEqual(ctypes.CDLL(str(so)).run(), 0)
        self.assertIn("if (!newest) break;", self.watch)   # the older of two quick taps never plays over the newer
        self.assertIn("if (j.k == J_PLAYER || j.k == J_CACHE) s_front = false;", self.watch)

    def test_a_download_stops_for_it_and_carries_on_later(self):
        c = self.fn(self.play, "static void cache_clip(const char *id)\n{")
        loop = c[c.index("for (; i < 100; i++) {"):]
        self.assertLess(loop.index("s_yield()"), loop.index("frame_saved(p)"))
        self.assertLess(loop.index("frame_saved(p)"), loop.index("watch_request_st("))   # never the same frame twice
        self.assertIn("camplay_set_yield(clip_yield);", self.watch)

    def test_today_rows_only_while_docked_and_resting(self):
        ok = self.fn(self.watch, "static bool ahead_ok(void)")
        for need in ("sync_connected()", "!talk_busy()", "!app_on_battery()", "!app_screen_awake()", "!cam_alert_showing()"):
            self.assertIn(need, ok)
        self.assertIn("if (now_ms() > s_ahead_at && ahead_ok())", self.fn(self.watch, "static void worker(void *arg)"))
        self.assertIn('"/camera/app"', self.fn(self.watch, "static void clips_ahead("))


class PlayStopsTheVoice(unittest.TestCase):
    """Owner, 20 Dec 7:34 PM: "if you are talking and then I click play, I should stop hearing you"."""

    def fn(self, src, head):
        f = src[src.index(head):]
        return f[:f.index("\n}\n") + 3]

    def test_quiet_run(self):   # the real functions, on the host
        t = (FW / "talk.c").read_text()
        c = """#include <stdbool.h>
static bool s_hush, s_busy, spk = true;
#define SPEAKER_ON 1
#define ESP_LOGI(...) (void)0
static void audio_speaker_on(bool on) { spk = on; }
""" + t[t.index("static volatile bool s_quieted;"):t.index("// BOOT while it answers: the voice stops now")] + """
int run(void) {
    talk_quiet();
    if (s_hush || !spk || talk_take_quieted()) return 1;   // nothing said: nothing touched (a tap's tick plays on)
    s_busy = true; talk_quiet();
    if (!talk_hushed() || spk || !s_busy) return 2;        // silent at once, and the answer's words still come
    return talk_take_quieted() && !talk_take_quieted() ? 0 : 3;
}
"""
        with tempfile.TemporaryDirectory() as d:
            src, so = pathlib.Path(d) / "q.c", pathlib.Path(d) / "q.so"
            src.write_text(c)
            subprocess.run(["cc", "-w", "-shared", "-fPIC", "-o", str(so), str(src)], check=True)
            self.assertEqual(ctypes.CDLL(str(so)).run(), 0)

    def test_every_play_quiets(self):
        w, a = (FW / "watch.c").read_text(), (FW / "cameras_app.c").read_text()
        self.assertIn("watch_hush();", self.fn(w, "void watch_open_camera("))     # Messages, Alerts
        self.assertIn("watch_hush();", self.fn(a, "static void event_cb("))        # Cameras' Today
        self.assertIn("talk_quiet();", self.fn(w, "void watch_hush(void)"))
        self.assertIn("!s_say_stop; o += step)", self.fn(w, "static void say("))   # an alert read aloud
        t = (FW / "talk.c").read_text()
        self.assertIn("if (SPEAKER_ON && !spk && !s_hush) {", t)                   # not switched on again by more audio
        m = (FW / "main.c").read_text()
        self.assertIn("if (ask_dismissed || cam_alert_showing()) talk_hush();", m)
        q = m[m.index("if (talk_take_quieted()) {"):][:200]
        self.assertIn("s_boot_ended = true;", q)                                   # no mic opens under the video

    def test_the_video_plays_while_the_words_come_in(self):
        f = self.fn((FW / "camplay.c").read_text(), "void camplay_fetch(void)")
        self.assertLess(f.index("if (!talk_hushed()) return;"), f.index("if (!camplay_cached(on)) return;"))


class LiveAlertReplaysSmooth(unittest.TestCase):
    """Owner's card, 20 Dec 7:39 PM, "Play slow, then replay smooth": a live alert's video plays at once behind its
    download, then once more at full speed when it's saved, then holds."""

    def test_the_real_pass_counting(self):
        play = (FW / "camplay.c").read_text()
        f = play[play.index("static bool replay_due(void)"):]
        f = f[:f.index("\n}\n") + 3]
        fetch = play[play.index("static void frame_done("):]
        fetch = fetch[:fetch.index("\n}\n")]
        fetch += play[play.index("void camplay_fetch(void)"):play.index("void camplay_tick(void)")]
        # both ends of a pass: past the last frame (the first time round), and at the known last frame (after it)
        first = "if (!replay_due() && s.loops && --s.loops == 0) s.on = false;"
        known = "if (s.next == 0 && !replay_due() && s.loops && --s.loops == 0) s.on = false;"
        self.assertEqual(fetch.count(first), 1)
        self.assertEqual(fetch.count(known), 1)
        self.assertIn("if (behind || !from_card) s.late = true;", fetch)
        self.assertIn("bool behind = s_have > 0 && !strcmp(s.id, s_coming);", fetch)
        self.assertIn("s.late = s.again = false;", play[play.index("void camplay_start("):play.index("int camplay_wait_ms(void)")])
        c = ("#include <stdbool.h>\nstatic struct { int loops, next; bool late, again, raw, on; } s;\n" + f +
             "int passes(int loops, int slow, int always, int raw) {\n"
             " s.loops = loops; s.late = s.again = false; s.raw = raw; s.on = true; s.next = 0; int n = 0;\n"
             " while (s.on && n < 9) { n++; if (always || (slow && n == 1)) s.late = true;\n"
             "  if (n == 1) { " + first + " } else { " + known + " } }\n return n; }\n")
        with tempfile.TemporaryDirectory() as d:
            src, so = pathlib.Path(d) / "r.c", pathlib.Path(d) / "r.so"
            src.write_text(c)
            subprocess.run(["cc", "-w", "-shared", "-fPIC", "-o", str(so), str(src)], check=True)
            passes = ctypes.CDLL(str(so)).passes
            self.assertEqual(passes(1, 1, 0, 0), 2)   # behind its download: once more, then it holds
            self.assertEqual(passes(1, 0, 0, 0), 1)   # saved already, at full speed: no replay
            self.assertEqual(passes(1, 1, 1, 0), 2)   # nothing could be saved, the replay's slow too: still only one
            self.assertEqual(passes(1, 1, 0, 1), 1)   # raw frames are never saved: a replay would be as slow
            self.assertEqual(passes(0, 1, 0, 0), 9)   # one you opened loops as before


class CameraPlayerNoExtraAlloc(unittest.TestCase):
    """GF, 20 Dec: a separate 464 px still per open fragmented PSRAM (largest block 656 -> 240 KB over 18 opens).
    The slide's picture is drawn into the clip's own frame buffers, taken a moment early (camplay_reserve) and
    used by the clip; closing slides the frame on screen, handed over by camplay_take_frame, then frees it."""

    def test_no_picture_of_its_own(self):
        cam = (FW / "cam_alert.c").read_text()
        cp = (FW / "camplay.c").read_text()
        self.assertNotIn("still_full", cam)
        lg = (FW / "cam_alert_logic.c").read_text()
        si = lg[lg.index("void cam_still_into(uint16_t *out, const uint16_t *px)"):]
        self.assertNotIn("alloc", si[:si.index("\n}\n")])
        sp = cam[cam.index("static void set_picture(uint16_t *px, int side)"):]
        self.assertNotIn("alloc(", sp[:sp.index("\n}\n")])
        st = cp[cp.index("void camplay_start("):]
        st = st[:st.index("\n}\n")]
        self.assertIn("if (size == CAMPLAY_FULL && side == CAM_ALERT_PX && s_pre[0]) {", st)   # the clip takes them
        self.assertIn("a = s_pre[0]; b = s_pre[1];", st)
        tf = cp[cp.index("uint16_t *camplay_take_frame(lv_obj_t *img, int *side)"):]
        self.assertIn("s.px[f] = NULL;", tf[:tf.index("\n}\n")])   # not freed by the stop: the slide's now
        fa = cam[cam.index("static void free_all(void)"):]
        fa = fa[:fa.index("\n}\n")]
        self.assertLess(fa.index("slide_pic_drop();"), fa.index("lv_obj_delete(s_root)"))
        self.assertIn("camplay_unreserve();", fa)
        dr = cam[cam.index("static void slide_pic_drop(void)   // display lock held"):]
        self.assertIn("bigbuf_put(s_slide_own);", dr[:dr.index("\n}\n")])
