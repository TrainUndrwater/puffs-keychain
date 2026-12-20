"""text_opa is inherited in LVGL: a label made inside an object that sets text_opa below COVER draws
at that opacity unless it sets its own (19 Dec 7:53 AM: Music's white titles read grey because the
front label sat inside its 35 % shadow). Sweep: every object given a partial text_opa either has no
child made in it, or the child sets LV_OPA_COVER."""
import pathlib, re, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
PARTIAL = re.compile(r"lv_obj_set_style_text_opa\((\w+(?:\[\w+\])?), (?!LV_OPA_COVER|255\b)([^,]+), 0\)")
# a child created inside obj: label(obj, ...), box(obj, ...), lv_label_create(obj), lv_obj_create(obj)
def children_of(src, obj):
    o = re.escape(obj)
    return re.findall(rf"(\w+)\s*=\s*(?:label|box|lv_label_create|lv_obj_create)\({o}\b", src)


class TextOpaInherit(unittest.TestCase):
    def test_no_child_takes_a_parents_partial_text_opa(self):
        bad = []
        for f in sorted(M.glob("*.c")):
            src = f.read_text()
            for obj, val in PARTIAL.findall(src):
                if "*" in val or "ma_press" in val:   # an animated fade on the label itself
                    continue
                for child in children_of(src, obj):
                    if not re.search(rf"lv_obj_set_style_text_opa\({re.escape(child)}, LV_OPA_COVER, 0\)", src):
                        bad.append(f"{f.name}: {child} inside {obj} (text_opa {val})")
        self.assertEqual(bad, [])

    def test_music_glow_front_is_full(self):
        mu = (M / "music.c").read_text()
        g = mu[mu.index("static lv_obj_t *glow_label("):]
        g = g[:g.index("\n}\n")]
        self.assertIn("lv_obj_set_style_text_opa(front, LV_OPA_COVER, 0);", g)


if __name__ == "__main__":
    unittest.main()
