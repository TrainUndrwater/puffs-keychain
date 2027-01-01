"""A bubble's bottom corner is square only where its tail runs out of it (31 Dec): a drawing's, a camera clip's and a
failure's tail was cut at the bubble's side, its corner squared for it all the same. nav.c's own bubbles in real LVGL,
every kind, as drawn: the text bubbles' tail, whole, or a round corner and nothing beside it."""
import struct
import tempfile
import unittest
from pathlib import Path

import drawings_host as D
import lvgl_host as H
import test_bubble_tail_seam as S

SCRIPT = r'''
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x5A4A88), 0); lv_obj_set_style_bg_opa(lv_screen_active(), LV_OPA_COVER, 0);
    lv_obj_set_flex_align(s_chat_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);   // (build_chat's)
    lv_obj_set_style_pad_ver(s_chat_list, 90, 0); make_tail(&s_tail_dsc[0], CHAT_C_YOU, false); make_tail(&s_tail_dsc[1], CHAT_C_PAL, true);
    FILE *o = fopen("@@OUT@@", "wb"); lv_area_t a;
    #define SHOT(name, b) do { lv_obj_t *b_ = (b); lv_obj_update_layout(s_chat_list); lv_obj_scroll_to_view_recursive(b_, LV_ANIM_OFF); frame(); \
        lv_obj_get_coords(b_, &a); fwrite(glass, 1, sizeof glass, o); printf("%s %d %d %d %d %d\n", name, (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2, s_bubble_r); } while (0)
    #define CLIP(id) s_camcards[camcard_find(id)].clip
    SHOT("text", lv_obj_get_parent(bubble("Some made-up words", false)));
    SHOT("yours", lv_obj_get_parent(bubble("Some made-up words", true)));
    draw(4660); SHOT("wait", CLIP("draw1")); lands(false); swipe(); tick(12); SHOT("still", CLIP("draw1"));
    draw(61000); lands(false); swipe(); tick(12); SHOT("changed", CLIP("draw2"));
    draw(2016); lands(true); swipe(); tick(12); SHOT("moving", CLIP("draw3"));
    s_slow = true; nav_chat_media_drop_all(); SHOT("small", CLIP("draw3")); s_slow = false; tick(12); SHOT("back", CLIP("draw3"));
    draw(500); nav_chat_drawing_state("draw4", DC_FAILED, "Couldn't draw that"); SHOT("failed", CLIP("draw4"));
    nav_chat_camera("c1", "A clip", "", "", true); SHOT("clip dark", CLIP("c1"));
    uint16_t *px = test_alloc(CAMCARD_SRC_PX * CAMCARD_SRC_PX * 2); for (int i = 0; i < CAMCARD_SRC_PX * CAMCARD_SRC_PX; i++) px[i] = 33000;
    media_pic_t m; if (camcard_bubble(px, &m)) camcard_take(camcard_find("c1"), &m); SHOT("clip", CLIP("c1"));
    sent(64000); gallery_talk_mine_room(); SHOT("sent dark", s_mine[0].b); tick(12); SHOT("sent", s_mine[0].b); printf("whole %d\n", mine_shows(0) == 64000 && s_mine[0].sharp);
    fclose(o);
'''
TAILED = {"text", "yours", "still", "changed", "moving", "back", "failed", "clip dark", "clip", "sent dark", "sent"}


def shots():
    """[(kind, x1, y1, x2, y2, r, glass)]"""
    with tempfile.TemporaryDirectory() as t:
        said = D.run(SCRIPT.replace("@@OUT@@", f"{t}/o"))
        assert "whole 1\n" in said   # (the picture you sent: itself, not its dark bubble)
        out = [x.rsplit(" ", 5) for x in said.splitlines() if x.count(" ") >= 5 and x.split()[-1].isdigit()]
        px, n = Path(t, "o").read_bytes(), 466 * 466 * 2
    return [(k, *map(int, v), struct.unpack("<%dH" % (466 * 466), px[i * n:(i + 1) * n])) for i, (k, *v) in enumerate(out)]


def bottom(x1, y2, x2, r, g, left):
    """(how many of its corner's r x r pixels aren't the bubble, the pixels beside it that aren't the ground)"""
    ground = g[(y2 + 3) * 466 + 1]
    at = lambda i, j: g[(y2 - j) * 466 + (x1 + i if left else x2 - i)]  # noqa: E731
    return sum(at(i, j) == ground for i in range(r) for j in range(r)), {(-i, j) for i in range(-13, 0) for j in range(r) if S.far(at(i, j), ground) > 1}


@unittest.skipUnless(H.available() and S.CJSON.exists(), "needs the firmware's LVGL copy and cJSON")
class SquareCornerHasTail(unittest.TestCase):
    def test_every_kind(self):
        rows = shots() + [("card", x1, y1, x2, y2, r, on) for kind, bg, at, x1, y1, x2, y2, r, on, off in S.render() if kind < 2 and bg == 2]
        self.assertEqual({k for k, *_ in rows}, TAILED | {"wait", "small", "card"})
        text = bottom(*(lambda k, x1, y1, x2, y2, r, g: (x1, y2, x2, r, g, True))(*rows[0]))[1]
        self.assertIn((12, 0), text)   # out to its tip
        for k, x1, y1, x2, y2, r, g in rows:
            mine = k in ("yours", "sent dark", "sent")
            for left in (True, False):
                with self.subTest(kind=k, left=left):
                    cut, tail = bottom(x1, y2, x2, r, g, left)
                    if k in TAILED and left != mine:
                        self.assertEqual(cut, 0)                       # square
                        self.assertLessEqual(len(tail ^ text), 6)      # and the text bubble's own tail (its faintest pixels by colour)
                    else:
                        self.assertGreater(cut, 60)                    # round
                        self.assertEqual(tail, set())


if __name__ == "__main__":
    unittest.main()
