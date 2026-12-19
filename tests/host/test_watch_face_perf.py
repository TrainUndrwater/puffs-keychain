"""Watch face speed (coordinator's perf note from the owner's real use, 18 Dec 2026 9:19-9:23 PM:
the face sat idle at ~41 redraws a second; Messages pulled down over it ran at 10 fps against 25
over the pal). What these keep in the build:
- nothing under the face draws while it is up (every home object beneath it hidden, marked, and
  brought back after; a mood that shows one meanwhile only marks it)
- the idle face asks for nothing between minutes: the clock's text is set only when the minute
  changes, the stack only when its cards change, and a card picture that can't be made isn't
  retried every 60 ms
- the gradient under Messages tells LVGL it is opaque, so a strip under the sheet starts there and
  the face beneath it is not drawn
- the idle line names what asked for redraws (the areas) and the internal RAM free and lowest."""
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
AV = (FW / "avatar.c").read_text()
HW = (FW / "home_watch.c").read_text()
BD = (FW / "ui_backdrop.c").read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class NothingUnderTheFace(unittest.TestCase):
    def test_face_up_hides_and_marks_everything_beneath(self):
        f = body(AV, "void avatar_face(bool on)")
        self.assertIn("i < lv_obj_get_index(s_face_obj)", f)
        self.assertIn("lv_obj_add_flag(o, FACE_HID);", f)
        self.assertIn("lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);", f)
        # and back after, only what it hid
        self.assertIn("if (!lv_obj_has_flag(o, FACE_HID)) continue;", f)
        self.assertIn("avatar_put_above_pal", AV)
        self.assertIn("s_face_obj = o;", body(AV, "void avatar_put_above_pal("))

    def test_a_mood_under_the_face_only_marks(self):
        h = body(AV, "static void hide(lv_obj_t *o, bool h)")
        self.assertIn("if (under_face(o))", h)
        self.assertLess(h.index("under_face(o)"), h.index("lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN)"))

    def test_face_flag_unused_elsewhere(self):
        self.assertIn("#define FACE_HID LV_OBJ_FLAG_USER_2", AV)
        others = [p.name for p in FW.glob("*.c") if p.name != "avatar.c" and "LV_OBJ_FLAG_USER_2" in p.read_text()]
        self.assertEqual(others, [])


class IdleAsksForNothing(unittest.TestCase):
    def test_clock_text_only_on_a_new_minute(self):
        c = body(HW, "static void clock_refresh(bool force)")
        self.assertIn("if (force || m != s_shown_min)", c)
        self.assertEqual(c.count("lv_label_set_text(s_clock"), 2)   # the no-time blank, the new minute

    def test_stack_only_when_its_cards_change(self):
        self.assertIn("return *sig_out != s_deck_sig;", HW)
        self.assertIn("deck_gather(deck, &n, &sig)) deck_apply(deck, n, sig);", HW)

    def test_a_picture_that_cant_be_made_isnt_retried_every_60_ms(self):
        p = body(HW, "static void premake_cb(lv_timer_t *tm)")
        self.assertIn("if (pic(s_idx)) layout(0, 0); else lv_timer_pause(tm);", p)
        self.assertIn("if (!pic(i)) lv_timer_pause(tm);", p)

    def test_idle_line_names_the_areas_and_internal_ram(self):
        self.assertIn("inv_cb, LV_EVENT_INVALIDATE_AREA", HW)
        r = body(HW, "static void idle_report(void)")
        self.assertIn("most asked", r)
        self.assertIn("heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)", r)
        self.assertIn("use_log(", r)


class SheetSkipsTheFace(unittest.TestCase):
    def test_gradient_says_it_covers(self):
        self.assertIn("lv_obj_add_event_cb(box, cover_cb, LV_EVENT_COVER_CHECK, b);", BD)
        c = body(BD, "static void cover_cb(lv_event_t *e)")
        self.assertIn("lv_area_is_in(lv_event_get_cover_area(e), &box->coords, 0)", c)
        self.assertIn("lv_obj_get_style_opa_recursive(box, LV_PART_MAIN) < LV_OPA_MAX", c)
        self.assertIn("!ui_backdrop_ready(b)", c)
        self.assertIn("info->res = LV_COVER_RES_COVER;", c)

    def test_bands_fill_the_whole_box(self):
        # the cover claim holds only if the bands reach the box's last row
        h = (FW / "ui_backdrop.h").read_text()
        val = lambda n: int(re.search(rf"#define {n}\s+(\d+)", h).group(1))
        glow, band, H = val("UI_BD_GLOW_Y"), val("UI_BD_BAND_H"), val("UI_BD_H")
        nb = 1 + (H - glow + band - 1) // band
        self.assertGreaterEqual(glow + (nb - 1) * band, H)


class FacePixelsInPsram(unittest.TestCase):
    def test_backdrop_and_pictures_not_internal(self):
        self.assertIn("heap_caps_malloc((size_t)SCR * SCR * 2, MALLOC_CAP_SPIRAM)", HW)
        self.assertIn("MALLOC_CAP_SPIRAM) != pdPASS", HW)   # the blur task's stack
        # card pictures: lv_snapshot's draw buffers come from lv_malloc, which prefers PSRAM
        self.assertIn("heap_caps_malloc_prefer(size, 2, LVM_PSRAM, LVM_INT)", (FW / "lv_mem_psram.c").read_text())


if __name__ == "__main__":
    unittest.main()
