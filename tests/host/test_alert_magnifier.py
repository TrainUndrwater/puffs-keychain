"""Watch-type alerts show a magnifier (owner, 13 Dec 2:10 PM: the binoculars "looked like a bra";
"I like the magnifier best"). The Watching app's own icons stay as they were."""
import unittest
from pathlib import Path

W = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "watch.c").read_text()


def branch(src, head):
    t = src[src.index(head) + len(head):]
    return t[:t.index("} else")]


class AlertMagnifier(unittest.TestCase):
    def test_watch_alert_draws_a_magnifier(self):
        b = branch(W, '} else if (!strcmp(type, "watch")) {   // watching: a magnifier')
        self.assertIn("ring(ic, 15, 15, LV_RADIUS_CIRCLE, col);", b)   # the lens
        self.assertIn("stroke(ic, P_HANDLE, 2, col);", b)              # the handle
        self.assertIn("static const lv_point_precise_t P_HANDLE[] = { {14, 14}, {20, 20} };", W)
        self.assertNotIn("lv_obj_set_pos(br, 9, 12);", W)   # the old binoculars bridge

    def test_watch_type_still_gets_its_own_icon_and_colour(self):
        self.assertIn('!strcmp(type, "watch")) return type;', W)
        self.assertIn('if (!strcmp(type, "watch"))  return 0xC08CFF;', W)

    def test_watching_app_icons_unchanged(self):
        self.assertIn("label(chip, &lv_font_montserrat_20, 0xFFFFFF, LV_SYMBOL_EYE_OPEN);", W)
