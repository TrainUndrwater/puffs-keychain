"""On home a pull down opens Now (29 Dec; Alerts from 19 Dec till then), not Messages. Every other screen still closes on a swipe down. Messages stays one tap away:
the Apps drawer's Chat tile."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
WATCH = (FW / "watch.c").read_text()


class HomePullOpensNow(unittest.TestCase):
    def drag(self):
        return NAV[NAV.index("static void drag_cb(lv_event_t *e)"):NAV.index("void nav_home_drag_attach(lv_obj_t *o)")]

    def test_pull_down_on_home(self):
        d = self.drag()
        i = d.index("else if (dy > 0) {")
        self.assertIn("s_drag = DRAG_NOW;", d[i:i + 400])
        self.assertNotIn("scroll_open_mid", d[i:i + 400])                      # not Messages
        self.assertIn("watch_pull_end(sheet_opens(dy, v), v);", d)
        q = d.index("a swipe down so quick")
        self.assertIn("watch_pull_begin();", d[q:q + 200])
        self.assertIn("watch_pull_end(true, 1.0f);", d[q:q + 200])
        self.assertNotIn("settle(SHEET_CHAT, true)", d)                        # drag_cb never opens Messages now

    def test_same_list_as_the_badge_and_pill(self):
        self.assertIn("static void open_alert_stack(void) { close_all(); open_from_below(P_ALERTS); }", WATCH)
        self.assertIn("case TILE_ALERTS: go(s_home, LV_SCR_LOAD_ANIM_NONE); watch_open_alerts(); break;", NAV)
        self.assertNotIn("badge_cb", WATCH)   # no badge tap any more: the pull down is the way in (owner 2:29 PM)
        self.assertIn("nav_home_drag_attach(s_badge);", WATCH)   # a pull starting on the badge still opens Now

    def test_open_sheets_still_close_and_the_drawer_opens(self):
        d = self.drag()
        self.assertIn("if (sheet_open(SHEET_CHAT))      { s_drag = DRAG_IGNORE; return; }", d)   # 20 Dec: Messages closes by the shared pull down
        self.assertIn("else                             { s_drag = DRAG_TRAY; s_base = 0; }", d)  # up: the Apps drawer

    def test_messages_still_reachable(self):
        t = NAV[NAV.index("static void tile_open(int which)"):]
        t = t[:t.index("case TILE_PALS")]
        self.assertIn("scroll_open_mid();", t)
        self.assertIn("settle(SHEET_CHAT, true);", t)
        self.assertIn('icon_tile(TILE_CHAT, APPS_COL(0), APPS_ROW(0) + APPS_GRID_Y, &icon_chat, "Chat");', NAV)


class PullFollowsTheFinger(unittest.TestCase):
    """Owner, 19 Dec 2:32 PM: the pull down to Alerts was "not a drag at all" (it opened on the let-go).
    Now the list comes down from above the screen under the finger and springs open or back."""
    def drag(self):
        return NAV[NAV.index("static void drag_cb(lv_event_t *e)"):NAV.index("void nav_home_drag_attach(lv_obj_t *o)")]

    def test_begins_on_the_first_move_and_follows(self):
        d = self.drag()
        i = d.index("s_drag = DRAG_NOW;")
        self.assertIn("watch_pull_begin();", d[i:i + 200])
        self.assertIn("if (s_drag == DRAG_NOW) { watch_pull_move(dy); return; }", d)

    def test_watch_side(self):
        b = WATCH[WATCH.index("void watch_pull_begin(void)"):WATCH.index("void watch_pull_end(bool open, float v)")]
        self.assertIn("list_open(P_NOW);", b)
        self.assertIn("sw_apply(NULL, -466);", b)              # starts above the screen
        self.assertIn("sw_apply(NULL, watch_pull_y(dy));", b)
        e = WATCH[WATCH.index("void watch_pull_end(bool open, float v)"):]
        self.assertIn("gp_spring(&s_sw_y, sw_apply, open ? pull_done_open : pull_done_close", e[:400])
        self.assertIn("DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);", e[:700])   # the drawer's settle (owner 2:28 PM)
        self.assertIn("if (v > DRAG_SHEET_VMAX) v = DRAG_SHEET_VMAX;", e[:700])
        self.assertIn('ui_meas_begin("now pull");', b)          # a real-use fps line per pull
        self.assertIn("if (!s_pulling) avatar_cover(true);", WATCH)  # home shows below while it comes down
        self.assertIn("s_view == W_LIST && s_list && !s_pulling &&", WATCH)   # the swipe-away keeps off

    def test_a_reopen_keeps_the_built_list(self):
        self.assertIn("if (page == P_NOW || list_refill_needed(s_list_stale && !same, s_filled_page, page, s_filled_grad, over_gradient(),", WATCH)   # same: kept (20 Dec)
        self.assertIn("if (fresh && s_view != W_LIST) s_list_stale = true;", WATCH)


class AlertPushMeasured(unittest.TestCase):
    """Owner, 19 Dec 2:25 PM: opening an alert "does not seem to animate anything. Take a look at frame rate."
    The slide into Messages logs its own fps line."""
    def test_push_measured(self):
        self.assertIn('ui_meas_begin("alert push");', WATCH)
        d = WATCH[WATCH.index("static void push_done(void)"):]
        self.assertIn('ui_meas_end("alert push");', d[:120])
        self.assertIn('"ui_meas.c"', (FW / "CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()


class AlertsPullHoldsThePal(unittest.TestCase):
    """Owner, 19 Dec 2:32 PM: "Alerts is super janky". The pal below the pull kept decoding its frames
    (45-55 ms a frame under a moving sheet, ~12 held); it now holds still from the pull's start until it settles."""
    def test_held_and_let_go(self):
        w = (FW / "watch.c").read_text()
        b = w[w.index("void watch_pull_begin(void)"):]
        b = b[:b.index("\n}\n")]
        self.assertIn("sprites_hold(SPRITES_HOLD_PULL, true);", b)
        for done in ("static void pull_done_open(void *o)", "static void pull_done_close(void *o)"):
            d = w[w.index(done):]
            self.assertIn("sprites_hold(SPRITES_HOLD_PULL, false);", d[:d.index("\n}\n")])

    def test_a_hold_that_does_not_expire(self):
        s = (FW / "sprites.h").read_text()
        v = int(re.search(r"#define SPRITES_HOLD_PULL (\d+)", s).group(1))
        self.assertFalse(v & 7)          # bits 1..4 expire after 1.5 s; a slow pull lasts longer
        self.assertLess(v, 1 << 16)      # sprites_hold takes a uint16_t
        self.assertNotIn(f"VC_HOLD      {v}", (FW / "voicechat.c").read_text())   # a bit of its own
