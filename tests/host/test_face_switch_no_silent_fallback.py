"""Owner, 23 Dec 3:09 PM: "I select 115 but it keeps falling back to 5". A 466 px face picked from the Faces picker
was sized while the picker still held its ~825 KB of pictures (PSRAM 355 KB free, largest block 168 KB in the
picker), so the new frames didn't fit and Puffs went back to the old face without a word. Now the picker frees its
pictures before a pick that changes size, the player retries for ~3 s, and a failure is said on screen and in the
battery log; every face switch is logged with its size and memory, and the per-minute card line names the face."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, sig):
    i = src.index(sig)
    j = src.index("\n}\n", i)
    return src[i:j]


class FaceSwitch(unittest.TestCase):
    def test_picker_frees_before_a_resize(self):
        nav = (FW / "nav.c").read_text()
        b = body(nav, "static void pal_pick_home(lv_timer_t *t)")
        self.assertLess(b.index("if (i < PALS_N && sprites_pal_resizes(PAL_DIR[i])) pals_closed();"),
                        b.index("sprites_set_pal(PAL_DIR[i])"))

    def test_player_retries_then_says_so(self):
        sp = (FW / "sprites.c").read_text()
        self.assertIn("#define PAL_RESIZE_TRIES 10", sp)
        self.assertIn("for (int r = 0; !sized && r < PAL_RESIZE_TRIES; r++) {", sp)
        self.assertEqual(sp.count("s_face_failed = true;"), 2)   # the refused pick and the failed resize
        self.assertIn('"face %s FAILED: no room for %dx%d frames', sp)

    def test_main_logs_and_shows_it(self):
        m = (FW / "main.c").read_text()
        self.assertIn("if (sprites_face_note_take(fl, sizeof(fl), &failed)) {", m)
        self.assertIn('if (failed) nav_toast("That face didn\'t fit in memory");', m)
        self.assertIn('"card: face %s %dpx %u reads', m)


class ScreenshotHoldsTheFace(unittest.TestCase):
    def test_one_frame_for_all_strips(self):
        # 23 Dec 3:24 PM: Santa came out sliced at the 60-row strip lines: the face moved on between strips
        sy = (FW / "sync.c").read_text()
        b = body(sy, "static void shot_task(void *arg)")
        on, off = b.index("sprites_hold(SPRITES_HOLD_SHOT, true);"), b.index("sprites_hold(SPRITES_HOLD_SHOT, false);")
        self.assertLess(on, b.index("shot_strip_lvgl(scr, buf, w, y, rows)"))
        self.assertGreater(off, b.index("shot_strip_lvgl(scr, buf, w, y, rows)"))


if __name__ == "__main__":
    unittest.main()
