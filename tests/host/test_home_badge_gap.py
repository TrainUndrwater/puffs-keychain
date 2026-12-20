"""Home: the orange alert badge sits 5 px under the status strip, and the pal at least 5 px under the
badge (owner photo, 19 Dec 7:28 AM, the zombie: "5 pixels of padding above the alert and ... below")."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def defines(text):
    out = {}
    for name, expr in re.findall(r"#define (UI_\w+)\s+(.*?)\s*(?://.*)?$", text, re.M):
        out[name] = expr
    return out


class BadgeGap(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = defines((M / "ui_status.h").read_text())
        env = {}
        for k in ("UI_STATUS_BOTTOM", "UI_HOME_BADGE_D", "UI_HOME_ROW_MID", "UI_HOME_PAL_TOP_MIN"):
            env[k] = int(eval(d[k].replace("/", "//"), {}, env))
        cls.v = env
        so = pathlib.Path(tempfile.mkdtemp()) / "pl.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(M / "pals_logic.c"), "-I", str(M)], check=True)
        cls.lib = ctypes.CDLL(str(so))

    def test_badge_five_below_the_strip(self):
        v = self.v
        top = v["UI_HOME_ROW_MID"] - v["UI_HOME_BADGE_D"] // 2
        self.assertGreaterEqual(top - v["UI_STATUS_BOTTOM"], 5)
        st = (M / "ui_status.c").read_text()
        y = int(re.search(r"#define STRIP_Y\s+(\d+)", st).group(1)) + int(re.search(r"#define STRIP_H\s+(\d+)", st).group(1))
        self.assertEqual(y, v["UI_STATUS_BOTTOM"])

    def test_row_uses_it(self):
        self.assertIn("#define STATUS_MID_Y     UI_HOME_ROW_MID", (M / "avatar.c").read_text())
        self.assertIn("_Static_assert(BADGE_D == UI_HOME_BADGE_D", (M / "watch.c").read_text())

    def test_pal_five_below_the_badge(self):
        v = self.v
        badge_bottom = v["UI_HOME_ROW_MID"] + v["UI_HOME_BADGE_D"] // 2
        tmin = v["UI_HOME_PAL_TOP_MIN"]
        self.assertGreaterEqual(tmin - badge_bottom, 5)
        f = self.lib.pal_push_for
        for h, dy, head in ((380, 0, 0), (380, 0, 5), (380, 26, 0), (380, 0, 40), (300, 0, 0), (466, 0, 30)):
            push = f(h, dy, head, tmin)
            top = (466 - h + dy if h == 380 else (466 - h) // 2) + head + push
            self.assertGreaterEqual(top, tmin, (h, dy, head))
            self.assertGreaterEqual(push, 0)
        self.assertEqual(f(380, 0, 40, tmin), 0)   # a pal already clear of it stays where it was

    def test_measured_once_and_placed_without_scaling(self):
        s = (M / "sprites.c").read_text()
        self.assertIn("pal_push_for(s_h, pal_dy_base(), s_head_y, UI_HOME_PAL_TOP_MIN)", s)
        self.assertIn("static int pal_dy(void) { return pal_dy_base() + s_push; }", s)
        place = s[s.index("static void pal_place(void)"):]
        place = place[:place.index("\n}\n")]
        self.assertNotIn("scale", place)


if __name__ == "__main__":
    unittest.main()
