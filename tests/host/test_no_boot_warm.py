"""27 Dec (only the last 1-2 apps kept, in reduced form; everything else loads on open). After boot PSRAM
free went 1081 -> ~280 KB in 100 s with nothing opened: Alerts' list ahead and warm picture, Settings' warm
picture, Messages' warm history and drawing. None of them is scheduled at boot or in the background now, and every
open logs one line: "open <alerts|messages|settings>: first frame N ms, complete N ms, PSRAM -K KB, cold|warm"."""
import pathlib, re, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
NAVH = (FW / "nav.h").read_text()
WATCH = (FW / "watch.c").read_text()


def body(src, start):
    i = src.index(start)
    return src[i:src.index("\n}\n", i)]


def live(src):   # what is compiled: the ALERTS_AHEAD_IDLE blocks left out
    return re.sub(r"#if ALERTS_AHEAD_IDLE\n.*?#endif\n", "", src, flags=re.S)


class NothingWarmedAtBoot(unittest.TestCase):
    def test_nav_init_schedules_no_warm(self):
        init = body(NAV, "void nav_init(lv_obj_t *home)")
        for gone in ("settings_warm", "chat_warm", "SETTINGS_WARM_MS", "CHAT_WARM_MS", "lv_snapshot_take"):
            self.assertNotIn(gone, init)
        self.assertNotIn("build_settings();", init)   # 28 Dec: Settings is made at its first open (test_settings_lazy)

    def test_no_warm_entry_points_in_nav(self):
        for gone in ("static void settings_warm(", "static void chat_warm(", "s_settings_warm", "s_chat_warm",
                     '"settings warm:', '"messages warm:'):
            self.assertNotIn(gone, NAV)

    def test_alerts_not_made_ahead(self):
        self.assertIn("#define ALERTS_AHEAD_IDLE 0\n", WATCH)
        w = live(WATCH)
        for gone in ("static void warm_fill(", "static void warm_picture(", "static void list_ahead(",
                     "static void list_ahead_tick(", '"alerts list ahead:', '"alerts warm: list'):
            self.assertNotIn(gone, w)
        t = body(w, "static void warm_tick(bool home_free)")
        self.assertNotIn("list_open", t)
        self.assertNotIn("pull_pic_take", t)
        self.assertIn("warm_drop();", t)   # a close's kept picture still goes
        self.assertIn("warm_tick(home_free);", body(w, "void watch_tick(void)"))


class OpenLines(unittest.TestCase):
    def test_declared_and_logged(self):
        for d in ("enum { NAV_OPEN_ALERTS, NAV_OPEN_MESSAGES, NAV_OPEN_SETTINGS, NAV_OPEN_N };",
                  "void nav_open_log_begin(int which);", "void nav_open_log_warm(int which, bool warm);",
                  "void nav_open_log_end(int which, bool opened);"):
            self.assertIn(d, NAVH)
        e = body(NAV, "void nav_open_log_end(int which, bool opened)")
        self.assertIn('use_log("open %s: first frame %d ms, %scomplete %d ms, PSRAM %+ld KB, %s"', e)   # %s: Messages' "rows visible N ms, "
        self.assertIn('"warm" : "cold"', e)
        self.assertLess(e.index("if (!opened) return;"), e.index("use_log("))
        self.assertIn('{ "alerts", "messages", "settings" }', NAV)
        b = body(NAV, "void nav_open_log_begin(int which)")
        self.assertIn("LV_EVENT_RENDER_READY", b)
        self.assertLess(NAV.index("void nav_open_log_end(int which, bool opened)"), NAV.index("static void panel_meas_end(lv_obj_t *o)"))

    def test_settings(self):
        self.assertIn("if (target == s_settings) nav_open_log_begin(NAV_OPEN_SETTINGS);", body(NAV, "static void go(lv_obj_t *target"))
        self.assertIn("if (o && o == s_settings) nav_open_log_end(NAV_OPEN_SETTINGS, true);", body(NAV, "static void panel_meas_end(lv_obj_t *o)"))

    def test_messages(self):
        self.assertIn("if (which == SHEET_CHAT && s_v[SHEET_CHAT] <= 0) nav_open_log_begin(NAV_OPEN_MESSAGES);",
                      body(NAV, "static void sheet_meas_begin(int which)"))
        e = body(NAV, "static void sheet_meas_end(int which)")
        self.assertLess(e.index("nav_open_log_end(NAV_OPEN_MESSAGES, s_v[SHEET_CHAT] >= 0.5f);"), e.index("if (s_sm_which != which) return;"))

    def test_alerts(self):
        p = body(WATCH, "void watch_pull_begin(void)")
        self.assertLess(p.index("nav_open_log_begin(NAV_OPEN_ALERTS);"), p.index("warm_take()"))
        self.assertIn("nav_open_log_warm(NAV_OPEN_ALERTS, warm || s_fill_n == n0);", p)
        self.assertIn("nav_open_log_end(NAV_OPEN_ALERTS, true);", body(WATCH, "static void pull_done_open(void *o)"))
        c = body(WATCH, "static void pull_done_close(void *o)")
        self.assertLess(c.index("nav_open_log_end(NAV_OPEN_ALERTS, false);"), c.index("if (warm_keep()) return;"))
        self.assertIn('#include "nav.h"', WATCH)


if __name__ == "__main__":
    unittest.main()
