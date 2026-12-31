"""Home has its face from the moment an app leaves it (31 Dec: a pull on Gallery or Music showed the clock alone for
265-299 ms, 159-200 of them waiting on the app's cover hold, which stays on till the finger lets go). The block that
holds the face's last picture is lent last; nobody took it: that picture shows as the lend ends, its loop goes on from
the next frame. Taken: the first frame is read at once. bigbuf_logic.c and the kept picture's own code run here."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
SPR, NAV = (FW / "sprites.c").read_text(), (FW / "nav.c").read_text()


def fn(s, head):
    i = s.index(head + "\n{")
    return s[i:s.index("\n}\n", i) + 3]


GLUE = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "bigbuf_logic.h"
typedef struct { const uint8_t *data; } dsc_t;
static dsc_t s_dsc[2];
static bigfix_t fx;
static uint8_t *s_buf[2];
static int s_fr_tag[2], s_live_slot, s_w = 456, s_h = 380, s_resize_w;
static bool s_rel_gone, s_face_new;
static void *s_img = &fx, *s_mirror[2], *s_guest_img;
static char s_pal[24] = "a";
static const void *shown;
static void lv_image_set_src(void *o, const void *p) { (void)o; shown = p; }
static void lv_image_cache_drop(const void *p) { (void)p; }
static void use_log(const char *f, ...) { (void)f; }
static void show_slot(int s, bool all) { (void)all; shown = s_dsc[s].data; s_live_slot = s; }
static size_t strlcpy_(char *d, const char *s, size_t n) { snprintf(d, n, "%s", s); return 0; }
#define strlcpy strlcpy_
static void bigbuf_face_keep(const void *p) { bigfix_keep(&fx, p); }
static bool bigbuf_face_kept(const void *p) { return bigfix_kept(&fx, p); }
@CODE@
static uint8_t A[1], B[1];
void lend(int live, int tag)      // the player lets go with `live` on the glass
{
    memset(&fx, 0, sizeof(fx)); memset(&s_kept, 0, sizeof(s_kept));
    fx.p[0] = A; fx.p[1] = B;
    s_buf[0] = bigfix_take(&fx, 1000, 1); s_buf[1] = bigfix_take(&fx, 1000, 1);
    s_live_slot = live; s_fr_tag[live] = tag; s_fr_tag[live ^ 1] = 0; s_keep_ok = true; s_face_new = false;
    shown = s_buf[live]; fx.lent = 1;
    kept_note(); shown = NULL;
    for (int i = 0; i < 2; i++) { bigfix_give(&fx, s_buf[i]); s_buf[i] = NULL; }
    s_rel_gone = true;
}
void *borrow(void) { return bigfix_take(&fx, BB_MIN, 0); }
void ret(void *p) { bigfix_give(&fx, p); }
void over(void) { fx.lent = 0; kept_show(); }
void again(void) { kept_hide(); fx.lent = 1; }
void newface(void) { s_face_new = true; }
int on_glass(void) { return shown == A ? 0 : shown == B ? 1 : -1; }
int frame(void) { return s_kept.on ? s_kept.frame : -1; }
int take_back(void) { return bigfix_take_kept(&fx, s_kept.px) == s_kept.px && bigfix_take(&fx, 1000, 1) != NULL; }
'''


class Kept(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        i = SPR.index("static struct { uint8_t *px; int frame, w, h; bool on; char pal[24]; } s_kept;")
        code = SPR[i:SPR.index("static void frames_release(void)\n{", i)]
        c, so = pathlib.Path(cls.d.name, "k.c"), pathlib.Path(cls.d.name, "k.so")
        c.write_text(GLUE.replace("@CODE@", code))
        subprocess.run(["cc", "-shared", "-fPIC", "-w", "-I", str(FW), str(c), str(FW / "bigbuf_logic.c"), "-o", str(so)], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.borrow.restype = ctypes.c_void_p
        cls.L.ret.argtypes = [ctypes.c_void_p]

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def test_nobody_took_it_shows_at_once(self):
        for live in (0, 1):
            self.L.lend(live, 41)
            self.assertEqual(self.L.on_glass(), -1)
            self.L.over()
            self.assertEqual((self.L.on_glass(), self.L.frame()), (live, 40))
            self.assertTrue(self.L.take_back())       # the player gets that block, and the other

    def test_one_borrower_gets_the_other_block(self):
        for live in (0, 1):
            self.L.lend(live, 5)
            p = self.L.borrow()
            self.L.over()                             # even with the other one still out
            self.assertEqual(self.L.on_glass(), live)
            self.L.ret(p)

    def test_both_taken_or_not_its_own_frame_or_a_new_face(self):
        self.L.lend(0, 5)
        a, b = self.L.borrow(), self.L.borrow()
        self.L.ret(a), self.L.ret(b)
        self.L.over()
        self.assertEqual(self.L.on_glass(), -1)       # another picture is in it: read from the card
        self.L.lend(0, 0)
        self.L.over()
        self.assertEqual(self.L.on_glass(), -1)
        self.L.lend(0, 5)
        self.L.newface()
        self.L.over()
        self.assertEqual(self.L.on_glass(), -1)

    def test_let_go_springs_back_and_pulled_again(self):
        self.L.lend(1, 9)
        self.L.over()
        self.L.again()                                # landed again: lent, nothing may draw from it
        self.assertEqual(self.L.on_glass(), -1)
        self.L.over()
        self.assertEqual(self.L.on_glass(), 1)


class Wired(unittest.TestCase):
    def test_a_pull_is_in_sight(self):
        self.assertIn("((s_hold & HOLD_APP_OVER) && !s_in_sight)", SPR)
        self.assertIn("if (on && (bit & HOLD_APP_OVER)) s_in_sight = false;", fn(SPR, "void sprites_hold(uint16_t bit, bool on)"))
        self.assertIn("sprites_in_sight();", fn(NAV, "static void pal_uncover(void)"))
        self.assertIn("sprites_hold(HOLD_COVER, true);", fn(NAV, "static void panel_opened(lv_anim_t *a)"))
        for head, pic in (("static void pull_down_tick(lv_timer_t *t)", "panel_pic_begin(s_pd.panel);"),
                          ("static void music_pull_home(int phase, int dy, float v)", "panel_pic_begin(s_music);")):
            b = fn(NAV, head)
            self.assertLess(b.index("pal_uncover();"), b.index(pic))

    def test_order_in_the_lend_and_the_release(self):
        b = fn(SPR, "void sprites_release_frames_for(unsigned who, bool on)")
        self.assertLess(b.index("kept_hide();"), b.index("bigbuf_fixed_lend("))
        self.assertLess(b.index("bigbuf_fixed_lend("), b.index("kept_show();"))
        r = fn(SPR, "static void frames_release(void)")
        self.assertLess(r.index("kept_note();"), r.index("bigbuf_put(s_buf[i]);"))
        self.assertTrue(re.search(r"start_at = resume % h\.frames;", SPR))


if __name__ == "__main__":
    unittest.main()
