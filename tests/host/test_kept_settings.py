"""Fixes that a merge or an old build folder could quietly drop (person, 17 Dec 7:03 PM:
"add a test for it ... small point releases"): each has a test here or beside its feature."""
import subprocess, sys, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "tools"))
import check_build_config as cbc  # noqa: E402


class BuildConfigGuard(unittest.TestCase):
    GOOD = {"CONFIG_PUFFS_ROTATION": "0", "CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT": "1", "CONFIG_PUFFS_LCD_BUF_LINES": "48",
            "CONFIG_PUFFS_LCD_PCLK_MHZ": "80", "CONFIG_LV_DEF_REFR_PERIOD": "20", "CONFIG_LV_OS_FREERTOS": "y",
            "CONFIG_PUFFS_ROTATE_START": "0",
            "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE": "y", "CONFIG_PUFFS_LIVE_VOICE": "y", "CONFIG_MBEDTLS_SSL_DTLS_SRTP": "y"}

    def test_good_passes(self):
        self.assertEqual(cbc.problems(dict(self.GOOD)), [])

    def test_each_drift_fails(self):
        for k, v in [("CONFIG_PUFFS_ROTATION", "90"), ("CONFIG_LV_DRAW_SW_DRAW_UNIT_CNT", "2"),
                     ("CONFIG_PUFFS_LCD_BUF_LINES", "24"), ("CONFIG_PUFFS_WAKE_WORD", "y"),
                     ("CONFIG_PUFFS_LCD_PCLK_MHZ", "40"), ("CONFIG_PUFFS_ROW_PICTURES", "y"),
                     ("CONFIG_PUFFS_S3_SIMD", "y"), ("CONFIG_PUFFS_PERF_SERIAL", "y"), ("CONFIG_PUFFS_ROTATE_START", "3"), ("CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE", "n"),
                     ("CONFIG_HEAP_POISONING_LIGHT", "y"), ("CONFIG_PUFFS_LIVE_VOICE", "n"), ("CONFIG_MBEDTLS_SSL_DTLS_SRTP", "n")]:
            vals = dict(self.GOOD); vals[k] = v
            self.assertTrue(cbc.problems(vals), k)

    def test_cli_fails_on_a_stale_folder(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "sdkconfig").write_text("CONFIG_PUFFS_ROTATION=90\n")
            r = subprocess.run([sys.executable, str(ROOT / "tools" / "check_build_config.py"), d], capture_output=True, text=True)
            self.assertEqual(r.returncode, 1)
            self.assertIn("FAILED", r.stdout)

    def test_preflash_runs_it(self):
        self.assertIn('tools/check_build_config.py "${1:-firmware/build/mem}"', (ROOT / "tools" / "preflash.sh").read_text())


class LvglTask(unittest.TestCase):
    def test_core0_12k(self):
        m = (FW / "main.c").read_text()
        self.assertIn("#define LVGL_STACK (12 * 1024)", m)
        self.assertIn(".lv_adapter_cfg.task_core_id = 0,", m)


class SwipeIntoChat(unittest.TestCase):
    """16 Dec 3:54 PM (9aa70bf): 40 px toward open opens the chat; a flick too quick to track opens it too."""
    def test_short_pull(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("#define SHEET_OPEN_PX 40", n)
        self.assertIn("return pulled_px >= SHEET_OPEN_PX && toward_open > -0.05f;", n)

    def test_quick_flick(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("} else if (s_drag == DRAG_NONE && dy >= SHEET_OPEN_PX && dy > LV_ABS(dx) &&", n)


class ChatOpensMidScreen(unittest.TestCase):
    """17 Dec 7:02 PM: the newest message ended at the middle. SUPERSEDED 19 Dec 8:33 AM (owner,
    "All of Messages", chat-bottom.png): opening goes to the bottom like everything else."""
    def test_open_paths(self):
        n = (FW / "nav.c").read_text()
        self.assertNotIn("CHAT_MID_Y", n)
        self.assertIn("static void scroll_open_mid(void) { scroll_newest(); }", n)
        self.assertEqual(n.count("scroll_open_mid();"), 2)   # the Chat tile, Music's edge swipe (19 Dec 2:18 PM: a pull down on home is Alerts)


class PalStillUnderSheets(unittest.TestCase):
    """The pal stops animating while a sheet is out or moving (no pal frames to redraw under it);
    checked 17 Dec 7:20 PM when the swipe into chat felt janky."""
    def test_holds(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("sprites_hold(HOLD_DRAG, true);", n)      # Apps rising
        self.assertIn("sprites_hold(HOLD_CHAT, shown > 0);", n)  # chat out or sliding
        self.assertIn("sprites_hold(HOLD_SHEET, false);", n)     # released when a sheet settles
        s = (FW / "sprites.c").read_text()
        self.assertIn("if ((s_paused || held()) && !listen_anim && !g_own_back && !s_rebuilt_show && !s_face_new && !face_pending) {", s)


class HeapPoisoningOff(unittest.TestCase):
    """17 Dec 7:20 PM it went on to hunt the PSRAM overrun; that was the AEC buffer (601ddc4). 19 Dec (memory
    research, owner 3:11 PM): off again, ~18 KB of internal RAM back."""
    def test_defaults(self):
        d = (ROOT / "firmware" / "sdkconfig.defaults").read_text()
        self.assertNotIn("\nCONFIG_HEAP_POISONING_LIGHT=y", d)
        self.assertNotIn("\nCONFIG_HEAP_POISONING_COMPREHENSIVE=y", d)


class CoredumpSummaryAtBoot(unittest.TestCase):
    """17 Dec: the last panic's task, PC and backtrace are logged at boot from the coredump partition."""
    def test_logged(self):
        m = (FW / "main.c").read_text()
        self.assertIn("esp_core_dump_get_summary(cd) == ESP_OK", m)
        self.assertIn('ESP_LOGW(TAG, "coredump: task', m)
        self.assertIn("espcoredump", (FW / "CMakeLists.txt").read_text())


class PanelDragSurvivesClose(unittest.TestCase):
    """17 Dec 7:34 PM crash: a held panel drag moved a panel that had closed (translate_y on NULL)."""
    def test_guard(self):
        n = (FW / "nav.c").read_text()
        i = n.index("static void notes_drag_cb(lv_event_t *e)")
        body = n[i:i + 3000]
        self.assertEqual(body.count("if (active && !s_panel) active = false;"), 2)


class ClickOnEveryTap(unittest.TestCase):
    """Owner, 16 Dec 8:07/8:09 PM: every control tap Clicks (buzz + thump); not on scrolls or drags."""
    def test_hook(self):
        p = (FW / "ui_press.c").read_text()
        self.assertIn("lv_obj_add_event_cb(o, press_cb, LV_EVENT_CLICKED | LV_EVENT_PREPROCESS, NULL);", p)
        self.assertIn("if (lv_event_get_code(e) == LV_EVENT_CLICKED) {   // a real tap, not a scroll or drag", p)

    def test_on_again_through_the_gate(self):
        """16 Dec 10:21 PM: on again; every tap goes through haptic_tap_ok (TapClickNeverCutsARow)."""
        p = (FW / "ui_press.c").read_text()
        self.assertNotIn("CONFIG_PUFFS_TAP_CLICK", p)
        self.assertIn("if (!lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) ui_haptic_tap();", p)
        self.assertIn("if (!haptic_tap_ok(haptic_busy(), now, s_tap_at)) return false;",
                      (FW / "ui_micro.c").read_text())


class OwnHapticSkipsTapClick(unittest.TestCase):
    """16 Dec 8:28 PM: the drawer's Silent pill plays Silent on/off itself, so no tap Click on top."""
    def test_opt_out(self):
        p = (FW / "ui_press.c").read_text()
        self.assertIn("if (!lv_obj_has_flag(o, UI_PRESS_OWN_HAPTIC)) ui_haptic_tap();", p)
        self.assertIn("ui_press_own_haptic(s_incog_pill);", (FW / "nav.c").read_text())


class PullDownOverAlertsBadge(unittest.TestCase):
    """Owner, 16 Dec 8:25 PM: a pull down starting on the alerts badge opened alerts, not the chat."""
    def test_badge_feeds_home_drag(self):
        w = (FW / "watch.c").read_text()
        self.assertIn("nav_home_drag_attach(s_badge);", w)   # a pull from the badge is home's pull: Alerts
        self.assertNotIn("badge_cb", w)                        # and a tap does nothing (owner, 19 Dec 2:29 PM)

    def test_drag_marks_and_tap_doesnt(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("bool nav_last_was_drag(void) { return s_last_was_drag; }", n)
        body = n[n.index("static void drag_cb(lv_event_t *e)"):n.index("void nav_home_drag_attach")]
        self.assertIn("s_last_was_drag = false;", body)   # every press starts as a tap
        self.assertIn("if (LV_ABS(dx) < 8 && LV_ABS(dy) < 8) return;", body)   # small moves stay a tap
        self.assertIn("watch_pull_end(sheet_opens(dy, v), v);", body)   # a pull down opens Alerts (owner, 19 Dec 2:18 PM; was the chat)
