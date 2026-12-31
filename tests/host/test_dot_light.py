"""21 Dec 12:37 PM (owner): camera alerts reach the green dot in seconds. By day on battery the dot keeps Wi-Fi joined and
the chip sleeps between its beacons; at night, on the charger, awake and with the Mac out of reach the old rules hold."""
import ctypes, pathlib, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
ON, OFF, CHECK, NIGHT = range(4)
AWAKE, ZZZ, DOT = range(3)


def src(f):
    return (FW / f).read_text()


class DotLight(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "l.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "dot_nap_logic.c"), str(FW / "cam_alert_logic.c"), "-lm"], check=True)
        lib = ctypes.CDLL(str(so))
        b = ctypes.c_bool
        lib.cam_rest_wifi.argtypes = [b, ctypes.c_int, b, b]
        lib.dot_light_ok.argtypes = [b, b, b, b, ctypes.c_int64]
        lib.dot_light_ok.restype = b
        cls.lib = lib

    def wifi(self, batt=True, stage=DOT, quiet=False, linked=False, off_rest=False, unheard=0):
        """As main.c: the resting rule, then the light dot over it."""
        rw = self.lib.cam_rest_wifi(batt, stage, quiet, off_rest)
        return "light" if self.lib.dot_light_ok(rw == CHECK, stage == DOT, linked, off_rest, unheard) else rw

    def test_modes(self):
        self.assertEqual(self.wifi(), "light")                      # the dot by day, on battery
        self.assertEqual(self.wifi(quiet=True), NIGHT)              # 9:30 PM to 7 AM: off, up once an hour
        self.assertEqual(self.wifi(batt=False), ON)                 # on the charger: as before
        self.assertEqual(self.wifi(batt=False, quiet=True), ON)
        self.assertEqual(self.wifi(stage=AWAKE), ON)
        self.assertEqual(self.wifi(stage=ZZZ), ON)
        self.assertEqual(self.wifi(linked=True), CHECK)             # Bluetooth nudges have their own rules
        self.assertEqual(self.wifi(off_rest=True), CHECK)           # the battery test's switch

    def test_no_mac_falls_back_to_the_check(self):
        self.assertEqual(self.wifi(unheard=29999), "light")
        self.assertEqual(self.wifi(unheard=30000), CHECK)
        m = src("main.c")
        self.assertIn("sync_connected() && !sync_away() && mac_online())) light_heard = now_ms();", m)
        self.assertIn("#define CAM_CHECK_MS (5 * 60 * 1000)", m)

    def test_everything_is_back_before_the_loop_acts(self):
        m = src("main.c")
        i = m.index("pwrsleep_light_wait(DOT_LIGHT_PASS_MS);")
        self.assertIn("if (pwrsleep_light_pin() || uxQueueMessagesWaiting(s_events) || cam_alert_waiting()) {\n                pwrsleep_light(false);", m[i:i + 400])
        self.assertIn("pwrsleep_light_poke();", m[m.index("void app_post("):][:250])
        c = src("cam_alert.c")
        self.assertIn("pwrsleep_light_poke();", c[c.index("s_offer.opened = opened;"):][:120])   # an alert needs LVGL running
        s = src("pwrsleep.c")
        off = s[s.index("bool pwrsleep_light(bool on)"):s.index("if (!s_light_sem) {")]
        for back in ("light_sleep_enable = false", "esp_wifi_set_ps(WIFI_PS_MIN_MODEM);", "esp_lv_adapter_resume();", "motion_kick();",
                     "buttons_poke();", "audio_poke();", "sprites_poke();"):
            self.assertIn(back, off)
        self.assertIn("pwrsleep_light(false);", s[s.index("void pwrsleep_now(void)"):][:80])   # deep sleep from the light dot

    def test_the_time_sleeps_between_its_minutes(self):   # 30 Dec: it was 0% asleep, up to ten minutes after each use
        m = src("main.c")
        i = m.index("bool timed = false;")
        t = m[i:m.index("if (light != pwrsleep_light_on()) pwrsleep_light(light);", i)]
        late = t[t.index("else if (now_ms() >= light_hold)"):]
        order = [late.index(x) for x in ("pwrsleep_light(false);", 'screen_lock("time")', "vcface_rest_turn();", "TIME_LIGHT_HOLD_MS")]
        self.assertEqual(order, sorted(order))                       # LVGL runs again before it is asked to draw
        self.assertIn("if (!vcface_rest_late()) timed = vcface_rest_drawn();", t)
        self.assertIn("s_screen == SCREEN_DOZING && on_battery && !s_ramp", t)
        self.assertIn("(s_dot_light || timed) && sync_connected()", t)
        self.assertIn("dot_nap_ok(s_screen == SCREEN_OFF || timed,", t)
        self.assertIn("!sonos_test_on() &&", t)                      # awake while the silent test watches the mutes
        f = src("voicechat_face.c")
        self.assertIn("s_shown_min != tm.tm_hour * 60 + tm.tm_min", f)
        self.assertIn("lv_timer_ready(s_clock_t);", f[f.index("void vcface_rest_turn(void)"):][:90])
        off = m[m.index("static void rest_level_tick(void)"):][:400]
        self.assertLess(off.index("pwrsleep_light(false);"), off.index("panel_pct("))

    def test_a_jolt_alone_does_not_bring_it_all_up(self):
        s = src("pwrsleep.c")
        pin = s[s.index("bool pwrsleep_light_pin(void)"):][:420]
        self.assertIn("motion_kick();", pin)
        self.assertIn("return s_light_pin;", pin)
        self.assertIn("(moved && !s_light_moved)", s)

    def test_naps_leave_wifis_wake_up_armed(self):
        s = src("pwrsleep.c")
        nap = s[s.index("nap_wake_t pwrsleep_nap("):s.index("uint32_t pwrsleep_nap_ms(void)")]
        self.assertNotIn("ESP_SLEEP_WAKEUP_ALL", nap)
        self.assertIn("ESP_SLEEP_WAKEUP_ALL", s[s.index("static void arm_and_sleep"):][:200])

    def test_nothing_keeps_the_chip_up(self):
        self.assertIn(".skip_unhandled_events = true", src("flushwatch.c"))
        self.assertIn('.name = "stall", .skip_unhandled_events = true', src("main.c"))
        for f in ("buttons.c", "audio.c", "music.c", "watch.c", "sprites.c"):
            self.assertIn("pwrsleep_light_on()", src(f), f)
        d = (ROOT / "firmware" / "sdkconfig.defaults").read_text()
        for k in ("CONFIG_PM_ENABLE=y", "CONFIG_FREERTOS_USE_TICKLESS_IDLE=y", "CONFIG_PM_LIGHT_SLEEP_CALLBACKS=y"):
            self.assertIn(k, d)
        self.assertIn("wc.sta.listen_interval = 3;", src("sync.c"))

    def test_an_app_left_open_in_the_dark_keeps_nothing_awake(self):   # 30 Dec: Music under the dark screen, 65% asleep where home had 85
        s = src("sprites.c")
        gone = s[s.index("        if (s_rel_gone) {\n            if (s_rel_req) {"):][:400]
        self.assertIn("ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(pwrsleep_light_on() ? 1000 : 30));", gone)
        self.assertNotIn("vTaskDelay", gone[:gone.index("continue;")])
        self.assertIn("if (!s_open || (!app_screen_awake() && now_ms() >= s_fast_until)) continue;", src("music.c"))

    def test_log_says_what_it_costs(self):
        self.assertIn("light dot: %u%% asleep, %u sleeps, Wi-Fi %s, Mac %s", src("main.c"))
        self.assertIn("waking the screen, %d ms after word of it", src("cam_alert.c"))


if __name__ == "__main__":
    unittest.main()
