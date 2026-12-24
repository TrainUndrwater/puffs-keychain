"""The grab bar never touches what's next to it, on any sheet at rest (owner photo, 20 Dec 7:07 PM: the drawer's
Silent pill slid up behind it). Worked out from the numbers the code lays out with: at least 8 px clear to the first
thing under a bar at the top, or above a bar at the bottom. A list passing under the bar while it scrolls is fine."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
CLEAR = 8


def read(n):
    return (FW / n).read_text()


def num(src, pat):
    m = re.search(pat, src)
    assert m, pat
    return int(m.group(1))


class GrabBarClear(unittest.TestCase):
    def setUp(self):
        d, self.st, self.nav = read("ui_drag.h"), read("ui_status.h"), read("nav.c")
        self.h = num(d, r"#define UI_SHEET_GRAB_H +(\d+)")
        self.top = num(d, r"#define UI_SHEET_GRAB_Y +(\d+)")
        self.sonos = num(d, r"#define UI_SHEET_GRAB_Y_TOP +(\d+)")
        self.assertIn("#define UI_SHEET_GRAB_BOTTOM (466 - UI_SHEET_GRAB_Y - UI_SHEET_GRAB_H)", d)
        self.bottom = 466 - self.top - self.h

    def under(self, what, y, bar=None):
        gap = y - ((self.top if bar is None else bar) + self.h)
        self.assertGreaterEqual(gap, CLEAR, f"{what}: {gap} px under the bar")

    def test_status_pill(self):
        self.assertGreaterEqual(self.top, num(self.st, r"#define UI_PILL_BOTTOM (\d+)"))   # never on it

    def test_lists(self):   # Settings, Haptics, Cameras, Watching: one shared top
        self.under("lists", num(self.st, r"#define UI_SHEET_TOP +(\d+)"))
        self.assertIn("lv_obj_set_style_pad_top(s_set_scroll, UI_SHEET_TOP, 0);", self.nav)
        self.assertIn("lv_obj_set_style_pad_top(s_scroll, UI_SHEET_TOP, 0);", read("haptic_lab.c"))
        self.assertIn("lv_obj_set_style_pad_top(pg, UI_SHEET_TOP, 0);", read("cameras_app.c"))
        self.assertIn("page == 3 ? UI_CONTENT_TOP : UI_SHEET_TOP, 0);", read("watch.c"))

    def test_messages_at_its_top(self):
        self.under("Messages", num(self.nav, r"#define CHAT_PAD_TOP_MIN (\d+)"))

    def test_titles(self):   # centred on y: half the font's line above it
        line = {f: num(read(f + ".c"), r"\.line_height = (\d+)") if (FW / (f + ".c")).exists() else n
                for f, n in (("inter_bold_28", 35), ("inter_semibold_26", 32))}
        self.under("Faces' title", num(read("pals_logic.h"), r"#define PAL_TITLE_Y (\d+)") - (line["inter_bold_28"] + 1) // 2)
        g = self.nav[self.nav.index("static void guide_open_panel(void)"):]
        self.under("Guide", num(g, r"at\(t, 233, (\d+)\);") - (line["inter_semibold_26"] + 1) // 2)

    def test_sonos(self):
        m = read("music.c")
        y = num(m, r"lv_obj_align\(s_chip, LV_ALIGN_TOP_MID, 0, (\d+)\);")
        self.under("Sonos' room chip", y, self.sonos)
        art = num(m, r"at\(s_art, 233, (\d+)\);") - num(m, r"#define ART_N +(\d+)") // 2
        self.assertGreaterEqual(art - (y + 36), CLEAR)   # and the chip clears the cover below it

    def test_bars_at_the_bottom(self):
        words = 466 + num(read("cam_alert_logic.h"), r"#define CAM_WORDS_Y \((-\d+)\)")
        self.assertGreaterEqual(self.bottom - words, CLEAR)          # the camera player's words
        pad = num(read("watch.c"), r"lv_obj_set_style_pad_bottom\(s_list, (\d+), 0\);")
        self.assertGreaterEqual(self.bottom - (466 - pad), CLEAR)    # Alerts, scrolled to its end


if __name__ == "__main__":
    unittest.main()
