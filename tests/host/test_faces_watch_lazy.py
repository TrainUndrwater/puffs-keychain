"""28 Dec (boot-lean 5): the Faces screen (row, slots, live square, tick, 24 dots) is made at its first open."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()


def func(text, head):
    i = re.search(re.escape(head) + r"[^\n;]*\n\{", text).start()
    return text[i:text.index("\n}\n", i)]


class FacesAtFirstOpen(unittest.TestCase):
    def test_not_at_boot(self):
        self.assertNotIn("pals_build(", func(NAV, "void nav_init(lv_obj_t *home)"))

    def test_open_builds_before_use(self):
        # the app table's way in: built, then filled, then slid (what it does: test_app_panels)
        self.assertIn('{ &s_pals, "Pals", pals_build, pals_up,', NAV)
        self.assertIn("case TILE_PALS: app_open(&s_pals); break;", NAV)
        self.assertIn("pals_show();", func(NAV, "static void pals_up(void)"))

    def test_outside_users_guarded(self):
        self.assertIn("if (!s_pals || !s_pal_row) return false;", NAV)
        self.assertIn("if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();", NAV)
        self.assertIn("if (!s_pal_live_on) return;", func(NAV, "static void pal_live_stop(void)"))
        self.assertIn("if (!s_pals_open) return;", func(NAV, "static void pals_closed(void)"))


if __name__ == "__main__":
    unittest.main()
