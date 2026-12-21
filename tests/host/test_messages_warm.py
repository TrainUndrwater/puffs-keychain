"""Owner, 19 Dec 2:28 PM: "Built ahead of time is interesting ... Can we use that approach to messages as well?"
Messages' first open after boot read its history, made its rows and drew them for the first time mid-slide
(first frame 1022 ms). Now that happens once at idle after boot, like Settings."""
import pathlib, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()


def body(start):
    i = NAV.index(start)
    return NAV[i:NAV.index("\n}\n", i)]


class MessagesBuiltAhead(unittest.TestCase):
    def test_scheduled_after_settings(self):
        self.assertIn("#define CHAT_WARM_MS (SETTINGS_WARM_MS + 5000)", NAV)
        self.assertIn("lv_timer_set_repeat_count(lv_timer_create(chat_warm, CHAT_WARM_MS, NULL), 1);", NAV)

    def test_history_rows_and_one_draw(self):
        w = body("static void chat_warm(lv_timer_t *t)")
        self.assertLess(w.index("chat_restore_once();"), w.index("lv_snapshot_take(s_chat_sheet, cf)"))
        self.assertIn("scroll_newest();", w)
        self.assertIn("settings_warm_format(blk)", w)          # RGB565, L8 or skipped by room, never fails
        self.assertIn("lv_draw_buf_destroy(b);", w)             # the picture is thrown away
        self.assertIn('use_log("messages warm:', w)

    def test_never_while_out_or_talking(self):
        w = body("static void chat_warm(lv_timer_t *t)")
        self.assertIn("if (!lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN) || talk_busy() || cam_alert_showing()) {", w)
        self.assertIn("lv_timer_create(chat_warm, 60000, NULL)", w)


if __name__ == "__main__":
    unittest.main()
