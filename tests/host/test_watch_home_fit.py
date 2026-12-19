"""Watch home screen fixes (owner, 18 Dec 2026 9:01 PM, photo: "Make darker. 4 gradient of the
avatar. There's some overlapping text."): every clock glyph inside the round glass and clear of the
date; card text one line each, inside the 118 px card; nothing but plain shapes behind the front
card; opaque cards; the backdrop from the pal's own colours, about 45% bright."""
import math
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
HW = (FW / "home_watch.c").read_text()
SCR, R = 466, 233


def define(name):
    return int(re.search(rf"#define {name}\s+(-?\d+)", HW).group(1))


def font(path):
    t = path.read_text()
    syms = [chr(int(s, 16)) for s in re.findall(r'/\* U\+([0-9A-F]+) ', t)]
    rows = re.findall(r'\.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)', t)[1:]
    g = {c: (int(a) / 16, int(w), int(h), int(x), int(y)) for c, (a, w, h, x, y) in zip(syms, rows)}
    lh = int(re.search(r'\.line_height = (\d+)', t).group(1))
    bl = int(re.search(r'\.base_line = (\d+)', t).group(1))
    return g, lh, bl


class ClockInsideTheGlass(unittest.TestCase):
    def ink(self, text):
        g, lh, bl = font(FW / "oswald_110_clock.c")
        space = int(re.search(r"lv_obj_set_style_text_letter_space\(s_clock, (-?\d+)", HW).group(1))
        width = sum(g[c][0] for c in text) + space * (len(text) - 1)
        right, top = SCR - define("CLOCK_RX"), define("CLOCK_Y")
        pen = right - width
        boxes = []
        for c in text:
            adv, w, h, ox, oy = g[c]
            y0 = top + lh - bl - h - oy
            boxes.append((pen + ox, y0, pen + ox + w, y0 + h))
            pen += adv + space
        return boxes

    def times(self):
        return [f"{h}:{m:02d}" for h in range(1, 13) for m in range(60)]

    def test_every_glyph_clears_the_round_edge_by_8(self):
        worst = min(R - math.hypot(x - R, y - R)
                    for t in self.times() for (x0, y0, x1, y1) in self.ink(t)
                    for x, y in ((x0, y0), (x1, y0), (x0, y1), (x1, y1)))
        self.assertGreaterEqual(worst, 8, worst)

    def test_clear_of_the_date(self):
        g, _, _ = font(FW / "inter_medium_40_date.c")
        words = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT", "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                 "JUL", "AUG", "SEP", "OCT", "NOV", "DEC", "28", "30"]
        date_right = define("DATE_X") + max(sum(g[c][0] for c in w) for w in words)
        left = min(self.ink(t)[0][0] for t in self.times())
        self.assertGreaterEqual(left - date_right, 8, (left, date_right))


class CardText(unittest.TestCase):
    def test_one_line_each_inside_the_card(self):
        _, lh, _ = font(FW / "inter_semibold_27.c")
        self.assertEqual(define("CARD_LINE_H"), lh)
        self.assertIn("lv_obj_set_size(l, TEXT_W, CARD_LINE_H);", HW)          # fixed height: no wrap
        self.assertIn("LV_LABEL_LONG_MODE_DOTS", HW)
        self.assertGreaterEqual(define("CARD_T1_Y"), 8)
        self.assertLessEqual(define("CARD_T1_Y") + lh, define("CARD_T2_Y"))   # the lines don't overlap
        self.assertLessEqual(define("CARD_T2_Y") + lh, define("CARD_H") - 8)  # nor run past the card

    def test_cards_opaque(self):
        self.assertIn("mk(s_park, ST_W, CARD_H, CARD_R, 0x262C36, LV_OPA_COVER)", HW)
        slots = HW[HW.index("{ -90, 1.00f"):HW.index("};", HW.index("{ -90, 1.00f"))]
        self.assertEqual(re.findall(r"0x[0-9A-F]{6}, (\d\.\d+)f", slots), ["1.00"] * 5)

    def test_no_text_behind_the_front(self):
        # Apple's way (9:03 PM): the arriving card shows no words while it moves; the one stepping back
        # loses them at once; the slivers are plain shapes with nothing made inside them
        fwd = HW[HW.index("if (dir >= 0) {"):HW.index("} else {", HW.index("if (dir >= 0) {"))]
        self.assertIn("lv_obj_add_flag(s_pic[0], LV_OBJ_FLAG_HIDDEN);", fwd)
        self.assertNotIn("pic_put(s_pic[0]", fwd)
        self.assertIn("float out = s_idx > 0 ? 0 : 1;", HW)
        self.assertNotRegex(HW, r"lv_\w+_create\(s_rect")
        self.assertNotRegex(HW, r"mk\(s_rect")


class StackInsideTheGlass(unittest.TestCase):
    def test_every_card_corner_inside_the_circle(self):
        x0, y0, w, h = define("ST_X"), define("ST_Y"), define("ST_W"), define("CARD_H")
        slots = HW[HW.index("{ -90, 1.00f"):HW.index("};", HW.index("{ -90, 1.00f"))]
        rows = [(float(y), float(sc), float(op)) for y, sc, op in
                re.findall(r"\{ (-?\d+), (\d\.\d+)f, (\d\.\d+)f", slots)]
        for y, sc, op in rows[1:]:          # the front and the slivers (slot -1 is off and invisible)
            if op == 0:
                continue
            cw, ch = w * sc, h * sc
            left, top = x0 + (w - cw) / 2, y0 + y + h - ch
            for cx, cy in ((left, top), (left + cw, top), (left, top + ch), (left + cw, top + ch)):
                self.assertLessEqual(math.hypot(cx - R, cy - R), R, (y, sc, cx, cy))

    def test_centred(self):
        self.assertEqual(define("ST_X") * 2 + define("ST_W"), SCR)


class Backdrop(unittest.TestCase):
    def test_pal_colours_dark(self):
        self.assertNotIn("0x96, 0x82, 0x50", HW)                               # the fixed blue/gold is gone
        self.assertIn("avatar_pal_colours(&tl, &tr, &bo, 100)", HW)
        keep = define("BD_KEEP")
        self.assertTrue(0.40 <= keep / 256 <= 0.50, keep)
        self.assertIn("v[c] = m * BD_KEEP >> 8;", HW)


if __name__ == "__main__":
    unittest.main()
