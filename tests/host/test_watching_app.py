"""iOS redesign 10 (owner approved 12 Dec, 10:12 PM): the Watching app only manages watches. The
"Waiting on you" section, the New watch row and the drafts leave; each watch is a card from the
shared library (house rule) with its chip, title, latest result and a 46 px pause / play button;
paused ones go grey and say "Paused"; a swipe left over red deletes it with the alert cards' own
drag code. The sources page (a Settings page, kept as it is) stays reachable."""
import unittest
from pathlib import Path

W = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "watch.c").read_text()


def body(start, n=3000):
    return W[W.index(start):][:n]


class WatchingApp(unittest.TestCase):
    def page0(self):
        return W[W.index("    } else if (s_list_page == 0) {"):W.index("    } else if (s_list_page == 2) {")]

    def test_watches_only(self):
        p = self.page0()
        self.assertNotIn("WAITING ON YOU", p)
        self.assertNotIn("New watch", p)
        self.assertNotIn("DRAFTS", p)
        self.assertIn("for (int i = 0; i < s_d.nw; i++) wcard(s_list, &s_d.watches[i], i);", p)
        self.assertIn('"Ask Puffs to watch something"', p)
        self.assertIn("list_page_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);", p)   # the sources page

    def test_card_library(self):
        c = body("static void wcard(lv_obj_t *parent")
        self.assertIn("ui_card_create(slot, WC_W);", c)
        self.assertIn("ui_card_set_main(c, w->title);", c)
        self.assertIn('ui_card_set_sub(c, w->paused ? "Paused"', c)
        self.assertIn("box(c, WC_BTN, WC_BTN, LV_RADIUS_CIRCLE, 0x2C2C2E);", c)
        self.assertIn("ui_press_add_then(b, wpause_cb, id2);", c)   # the shared press
        self.assertIn("#define WC_BTN 46", W)

    def test_swipe_left_deletes(self):
        c = body("static void wcard_cb(lv_event_t *e)")
        self.assertIn("ui_drag_begin(&s_cd.g, p.x);", c)
        self.assertIn("s_cd.dx = dx < 0 ? dx : 0;", c)               # left only
        self.assertIn("card_x(c, s_cd.dx);", c)                      # the alert cards' drag code
        self.assertIn("int go = ui_drag_release(&s_cd.g, p.x, WC_W, 12);", c)
        self.assertIn("wcard_delete(lv_obj_get_user_data(c));", c)
        self.assertIn('post_job(J_ACT, id, "stop");', body("static void wcard_delete(const char *id)", 600))

    def test_pause_shared_with_its_page(self):
        self.assertIn("pause_cb(NULL);", body("static void wpause_cb(lv_event_t *e)", 500))


if __name__ == "__main__":
    unittest.main()
