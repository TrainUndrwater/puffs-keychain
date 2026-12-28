"""27 Dec 8:24: the Faces picker opened with 833 KB of PSRAM free and its pictures ran out after the first face
("no room for a 270 px preview, largest block 9 KB") with the owner waiting. Each face was made at four sizes
(~370 KB) for three faces; now only the dim small end and the full middle size are made (~190 KB a face), and
a drag's in-between steps show the nearest end scaled."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
N = (FW / "nav.c").read_text()
H = (FW / "pals_logic.h").read_text()


def body(src, head):
    a = src.index(head)
    return src[a:src.index("\n}\n", a)]


def num(name):
    return int(re.search(r"#define %s (\d+)" % name, N + H).group(1))


class PickerPictures(unittest.TestCase):

    def test_only_the_ends_are_made(self):
        self.assertIn("#define PAL_KEEP_STEP(k) (s_pal_sizes == PAL_STEPS || (k) == 0 || (k) == PAL_STEPS - 1)", N)
        t = body(N, "static void pal_prep_task(void *arg)")
        loop = t.index("for (int k = 0; full && k < PAL_STEPS - 1; k++) {")
        self.assertIn("if (!PAL_KEEP_STEP(k)) continue;", t[loop:loop + 120])

    def test_three_faces_fit_beside_the_face_blocks(self):
        steps, small, big = num("PAL_STEPS"), num("PAL_SMALL"), num("PAL_BIG")
        sizes = [small + (big - small) * k // (steps - 1) for k in range(steps)]
        kept = [n for k, n in enumerate(sizes) if k == 0 or k == steps - 1]
        per_face = sum(n * n * 2 for n in kept) // 1024
        self.assertLessEqual(per_face, 200)
        # three faces kept plus the 270 px picture read while one is made, inside the 833 KB free at 8:24
        self.assertLess(3 * per_face + big * big * 2 // 1024, 833 - 100)

    def test_in_between_steps_use_the_nearest_end(self):
        s = body(N, "static void slot_set(int k, int i, int step)")
        self.assertIn("for (int dist = 1; !d && dist < PAL_STEPS; dist++)", s)
        self.assertIn("int j = step + sgn * dist;", s)
        self.assertNotIn("for (int j = PAL_STEPS - 1; j >= 0 && !d; j--)", s)   # not always the biggest


class FourSizeTestSwitch(unittest.TestCase):
    """27 Dec: the old four sizes return only for the screen pass's comparison, asked for in RAM, never saved,
    and only with 700 KB of PSRAM free when the picker opens."""

    def test_default_is_two(self):
        self.assertIn("static volatile int s_pal_sizes_ask = 2, s_pal_sizes = 2;", N)

    def test_guard_on_open(self):
        o = body(N, "static void open_pals(void)\n{")
        self.assertIn("#define PAL_SIZES_MIN_FREE_KB 700", N)
        g = o[o.index("s_pal_sizes = 2;"):o.index("pals_show();")]
        self.assertIn("if (s_pal_sizes_ask == PAL_STEPS) {", g)
        self.assertIn("heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024", g)
        self.assertIn("if (free_kb >= PAL_SIZES_MIN_FREE_KB) s_pal_sizes = PAL_STEPS;", g)
        self.assertIn("use_log(", g)

    def test_not_saved(self):
        a = N.index('if (!strcmp(what, "palsizes 4") || !strcmp(what, "palsizes 2")) {')
        x = N[a:N.index("return true;", a)]
        self.assertIn("s_pal_sizes_ask = what[9] - '0';", x)
        self.assertIn("if (s_pal_sizes_ask == 2) s_pal_sizes = 2;", x)   # back to two at once
        for w in ("nvs", "settings_", "save"):
            self.assertNotIn(w, x)
        for line in N.splitlines():
            if "s_pal_sizes" in line:
                self.assertNotIn("nvs", line)


class TalkClosesThePicker(unittest.TestCase):
    """27 Dec: the Talk button works with the picker up; a call closes the picker first, so its pictures are
    back in PSRAM before the call's memory check (live_gate: 300 KB free, a 128 KB piece)."""

    def test_call_closes_panels_before_it_starts(self):
        m = (FW / "main.c").read_text()
        a = m.index("case EV_PTT_START:")
        seg = m[a:a + 4000]
        self.assertLess(seg.index("nav_close_extras();"), seg.index("live_chat_press("))

    def test_closing_frees_the_pictures(self):
        self.assertIn("panel_close_now();", body(N, "void nav_close_extras(void)"))
        self.assertIn("if (a->var == s_pals) pals_closed();", body(N, "static void panel_closed(lv_anim_t *a)\n{"))
        c = body(N, "static void pals_closed(void)\n{")
        self.assertIn("for (int i = 0; i < PALS_MAX; i++) pal_free(i);", c)
        self.assertIn("return s_pals_open && d <= 1;", body(N, "static bool pal_wanted(int i)"))   # a picture being made is dropped


if __name__ == "__main__":
    unittest.main()
