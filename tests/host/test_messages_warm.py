"""27 Dec (only the last 1-2 apps kept, everything else loads on open): no Messages warm any more. It read
the history, made every row and drew the newest screenful off screen 35 s after boot (19 Dec, "messages warm").
The first open reads the history now (apply_sheet), and anything that adds a row before it reads it first, so the
first read's clean never takes a row."""
import pathlib, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()


def body(start):
    i = NAV.index(start)
    return NAV[i:NAV.index("\n}\n", i)]


class MessagesNotWarmed(unittest.TestCase):
    def test_no_warm_at_boot(self):
        self.assertNotIn("static void chat_warm(", NAV)
        self.assertNotIn("CHAT_WARM_MS", NAV)
        self.assertNotIn("lv_timer_create(chat_warm", NAV)
        self.assertNotIn('"messages warm:', NAV)
        self.assertNotIn("lv_snapshot_take(s_chat_sheet, cf)", NAV)

    def test_history_read_at_the_open(self):
        a = body("static void apply_sheet(int which, float v)")
        self.assertIn("if (which == SHEET_CHAT && v > 0) chat_restore_once();", a)

    def test_rows_added_before_the_open_read_it_first(self):
        self.assertIn("    chat_restore_once();\n", body("static void make_room(void)\n{"))
        line = body("static lv_obj_t *nav_chat_live_line_locked(const char *text)\n{")
        self.assertLess(line.index("chat_restore_once();"), line.index("chat_row(KIND_LINE)"))
        r = body("static void chat_restore_once(void)\n{")
        self.assertLess(r.index("s_chat_restored = true;"), r.index("chat_ex_rows("))   # its own rows don't call it again


if __name__ == "__main__":
    unittest.main()
