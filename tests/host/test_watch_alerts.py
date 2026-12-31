"""Alerts restyled like Apple Watch notifications (owner, 18 Dec 7:37 PM "Ship it", mockup
firmware/mockups/watch-alerts.png): presence of the look and the room the tile needs."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WATCH = (ROOT / "firmware/main/watch.c").read_text()


def body(src, start, end="\n}\n"):
    s = src[src.index(start):]
    return s[:s.index(end)]


class WatchAlerts(unittest.TestCase):
    def test_tile_over_the_corner(self):
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        self.assertIn("lv_obj_t *tile = box(c, AW_TILE, AW_TILE, AW_TILE_R, alert_colour(w->type));", card)
        self.assertIn("LV_OBJ_FLAG_FLOATING", card[card.index("*tile ="):])
        self.assertIn("lv_obj_set_pos(tile, AW_TILE_X - AW_PAD_X, -AW_TILE_UP - AW_PAD_TOP);", card)
        self.assertIn("LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE", card)   # the tile sticks out
        # the tile is made last so it draws over the card's edge
        self.assertGreater(card.index("*tile ="), card.index("aw_text(c, &inter_semibold_24"))

    def test_room_for_the_tile(self):
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        self.assertIn("lv_obj_set_style_margin_top(slot, AW_TILE_UP, 0);", card)
        # a swiped-away card's room closes with it, the tile's margin too (no 20 px jump at the end)
        self.assertIn("lv_obj_add_flag(slot, LV_OBJ_FLAG_HIDDEN);", body(WATCH, "static void card_gone("))
        self.assertLessEqual(int(re.search(r"#define AW_TILE_UP (\d+)", WATCH).group(1)), 24)

    def test_now(self):
        age = body(WATCH, "static const char *alert_age(int age_min, int64_t at, char *buf, size_t n)\n{")
        self.assertIn('if (now - t < 60) return strlcpy(buf, "now", n), buf;', age)

    def test_text_is_capped(self):
        fn = body(WATCH, "static lv_obj_t *aw_text(")
        self.assertIn("LV_LABEL_LONG_MODE_DOTS", fn)
        self.assertIn("lv_obj_set_height(l, LV_MIN(lines, max) * lh);", fn)

    def test_tile_not_cut_off(self):
        # owner photo, 18 Dec 8:59 PM: the tiles were cut at the card's top and left edges. LVGL
        # redraws, and ui_cache pictures, a box's children only within its area plus its draw
        # margin, so the card's draw margin must reach as far as the tile sticks out.
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        self.assertIn("lv_obj_add_event_cb(c, aw_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);", card)
        self.assertIn("lv_obj_refresh_ext_draw_size(c);", card)
        self.assertIn("lv_event_set_ext_draw_size(e, lv_obj_has_flag(lv_event_get_current_target(e), SLOT_WIDE) ? 466 : AW_OVERHANG);", WATCH)
        self.assertIn("#define AW_OVERHANG LV_MAX(AW_TILE_UP, -(AW_TILE_X))", WATCH)
        up = int(re.search(r"#define AW_TILE_UP (\d+)", WATCH).group(1))
        left = -int(re.search(r"#define AW_TILE_X\s+\((-?\d+)\)", WATCH).group(1))
        self.assertGreaterEqual(max(up, left), up)
        self.assertGreaterEqual(max(up, left), left)
        # the tile's position is exactly that overhang (pos is from the card's padded content)
        self.assertIn("lv_obj_set_pos(tile, AW_TILE_X - AW_PAD_X, -AW_TILE_UP - AW_PAD_TOP);", card)
        # ui_cache limits its picture to the host's area grown by its draw margin
        uc = (ROOT / "firmware/main/ui_cache.c").read_text()
        self.assertIn("lv_obj_has_flag(host, LV_OBJ_FLAG_OVERFLOW_VISIBLE) ? lv_obj_get_ext_draw_size(host) : 0", uc)

    def test_every_box_above_the_tile_has_the_margin(self):
        # photo, 19 Dec 7:24 AM: still cut at the top after the card got its margin. LVGL clips
        # children to the parent's area + ext draw size even with OVERFLOW_VISIBLE, so walk the
        # tile's parents in alert_card (tile -> c -> slot) and require the margin on each box.
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        parent = dict(re.findall(r"lv_obj_t \*(\w+) = box\((\w+),", card))
        self.assertEqual(parent.get("tile"), "c")
        chain, o = [], parent["tile"]
        while o in parent:
            chain.append(o)
            o = parent[o]
        self.assertEqual(chain, ["c", "slot"])   # then the list, which the slot's top margin keeps it inside
        for box in chain:
            self.assertIn(f"lv_obj_add_event_cb({box}, aw_ext_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);", card)
            self.assertIn(f"lv_obj_refresh_ext_draw_size({box});", card)
        self.assertIn("lv_obj_set_style_margin_top(slot, AW_TILE_UP, 0);", card)

    def test_no_corner_clip_on_the_still(self):   # the Mac bakes its corners in the card fill
        card = (body(WATCH, "static lv_obj_t *alert_slot(") + body(WATCH, "static void alert_card_in("))
        self.assertNotIn("clip_corner", card)


if __name__ == "__main__":
    unittest.main()
