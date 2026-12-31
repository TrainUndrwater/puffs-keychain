"""No tearing in the Pals sheet (27 Dec: against tearing in the Faces switcher). The TE hold
(board.c) paces the sheet's playing preview (stored change box, scaled onto the glass, its own kind and counts) and
its moves (slide up/down, the glide between faces, the pick's way home); a finger on the glass is never held. And the
middle face's 270 px preview block is taken first as the sheet opens and kept while it is open (device 27 Dec: the
call's buffers freed, largest 488 KB, then "no room for a 270 px preview (largest 64 KB)")."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

from test_face_tear import STRIP, per_strip, whole_in_one_pass

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
B = (FW / "board.c").read_text()
SP = (FW / "sprites.c").read_text()
NAV = (FW / "nav.c").read_text()

DRIVER = r'''
#include "te_pace_logic.h"
#include "face_pace_logic.h"
#include "pals_logic.h"
int kind(int f, int p, int m) { return te_pace_kind(f, p, m); }
int finger(int p, int d) { return te_pace_finger_skip(p, d); }
int wait_p(int ph, int d, int y0, int y1) { return te_pace_wait_us_p(ph, d, y0, y1, 466, TE_PACE_MARGIN, 16667); }
int safe_p(int ph, int d, int y0, int y1) { return te_pace_safe_p(ph, d, y0, y1, 466, TE_PACE_MARGIN, 16667); }
void scaled(int x0, int y0, int x1, int y1, int ox, int oy, int k, int pad, int *o)
{
    face_box_t b = { x0, y0, x1, y1 };
    face_box_scaled(&b, ox, oy, k, pad, &o[0], &o[1], &o[2], &o[3]);
}
int claim(int have, int owner, int busy, int dist, int light) { return pals_res_claim(have, owner, busy, dist, light); }
'''


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRIVER)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", f"-I{FW}", "-o", str(d / "t.so"), str(d / "t.c"),
                        str(FW / "pals_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))

    def test_kinds(self):
        L = self.L
        self.assertEqual(L.kind(1, 0, 0), 0)    # home face
        self.assertEqual(L.kind(1, 1, 1), 0)
        self.assertEqual(L.kind(0, 1, 0), 1)    # the sheet's preview
        self.assertEqual(L.kind(0, 0, 1), 2)    # the sheet moving
        self.assertEqual(L.kind(0, 1, 1), 2)    # a move wins: it redraws more than the preview's box
        self.assertEqual(L.kind(0, 0, 0), -1)   # anything else: never held

    def test_a_finger_is_never_held(self):
        self.assertTrue(self.L.finger(1, 0))
        self.assertTrue(self.L.finger(0, 1))
        self.assertFalse(self.L.finger(0, 0))

    def test_box_scaled_onto_the_glass(self):
        o = (ctypes.c_int * 4)()
        self.L.scaled(0, 0, 466, 466, 0, 0, 256, 0, o)
        self.assertEqual(list(o), [0, 0, 465, 465])          # 1:1, ends inclusive
        self.L.scaled(100, 200, 150, 260, -40, 30, 192, 2, o)  # 75%, the square's crop offset
        self.assertEqual(list(o), [-40 + 75 - 2, 30 + 150 - 2, -40 + 113 + 2 - 1, 30 + 195 + 2 - 1])
        self.L.scaled(1, 1, 2, 2, 0, 0, 384, 0, o)             # 150%: a pixel's whole footprint
        self.assertLessEqual(o[0], 1); self.assertGreaterEqual(o[2], 2)

    def test_moves_up_to_two_scans_land_whole(self):
        # a slide redraws the whole glass, a glide the pictures' band: started behind a scan, each scan shows one
        # picture whole (the old, then the new), drawn top to bottom
        for y0, y1, us48 in ((0, 465, 1500), (0, 465, 2500), (0, 465, 3000), (113, 383, 2800), (113, 383, 3400)):
            strip_us = per_strip(us48)   # measured for 48-row strips, scaled to the shipped height
            d = -(-(y1 - y0 + 1) // STRIP) * strip_us
            for ph in range(0, 16667, 250):
                hold = self.L.wait_p(ph, d, y0, y1)
                self.assertTrue(hold or self.L.safe_p(ph, d, y0, y1), (y0, y1, strip_us, ph))
                self.assertLess(hold, 16667)
                self.assertTrue(whole_in_one_pass(ph + hold, y0, y1, strip_us, 16667), (y0, y1, strip_us, ph, hold))

    def test_a_whole_glass_over_two_scans_goes_at_once(self):
        d = 10 * 3400   # 34 ms: never placeable, not held (counted "too slow")
        for ph in range(0, 16667, 500):
            self.assertEqual(self.L.wait_p(ph, d, 0, 465), 0)
            self.assertFalse(self.L.safe_p(ph, d, 0, 465))

    def test_kept_block_claim(self):
        c = self.L.claim
        self.assertTrue(c(1, -1, 0, 0, 0))    # the middle face, dark, block free
        self.assertFalse(c(0, -1, 0, 0, 0))   # no block taken
        self.assertFalse(c(1, 2, 0, 0, 0))    # another face has it
        self.assertFalse(c(1, -1, 1, 0, 0))   # being filled
        self.assertFalse(c(1, -1, 0, 1, 0))   # a neighbour
        self.assertFalse(c(1, -1, 0, 0, 1))   # light theme: made from a copy


class PreviewFramesTakeTheWait(unittest.TestCase):
    def test_guest_frames_flagged_and_boxed(self):
        g = body(SP, "static void guest_show(int slot, bool first)")
        self.assertIn("refr_cb_once();", g)
        self.assertLess(g.index("int got = stored_box(slot, &box);"), g.index("got = changed_box(slot, &box);"))
        self.assertIn("face_box_scaled(&b, c.x1, c.y1, lv_image_get_scale(s_guest_img), 2,", g)
        self.assertEqual(g.count("s_guest_inv = true;"), 3)   # whole first frame, or the box (the picker's card: its own)
        self.assertIn("if (!got) return;   // nothing moved", g)
        self.assertIn("guest_show(slot, first);", SP)
        self.assertNotIn("lv_image_set_src(s_guest_img, &s_dsc[slot]);", SP)   # no whole-square redraw a frame
        self.assertIn("bool sprites_guest_refresh(void) { return s_guest_refr; }", SP)
        self.assertIn("s_guest_refr = s_guest_inv;", SP)
        self.assertIn("boxes_load(fileno(g_f), &g_h);", SP)
        self.assertIn("s_fr_tag[slot] = g_frame + 1;", SP)
        self.assertIn("s_fr_tag[0] = s_fr_tag[1] = 0;   // the guest's frame numbers aren't home's", SP)

    def test_exact_pacing(self):
        self.assertIn("TickType_t due = g_pace_t0 + pdMS_TO_TICKS(face_due_ms(g_frame, g_h.loop_ms, g_h.frames))", SP)
        self.assertNotIn("xTaskDelayUntil(&gt0", SP)

    def test_board_holds_the_sheet(self):
        cb = body(B, "static void te_frame_cb(lv_event_t *e)")
        self.assertIn("return te_pace_kind(sprites_face_refresh(), sprites_guest_refresh(), nav_pals_moving());", B)
        self.assertIn("if (s_te_kind == TE_K_PALS || s_te_kind == TE_K_PALS_MOVE) {", cb)   # drawn top to bottom
        self.assertIn("s_te_us_row[kind] * (uint32_t)rows", cb)                           # its own pace
        self.assertIn("lv_display_add_event_cb(d, te_frame_cb, LV_EVENT_RENDER_START, NULL);", B)

    def test_a_finger_never_stalls(self):
        cb = body(B, "static void te_frame_cb(lv_event_t *e)")
        f = cb.index("if (te_pace_finger_skip(in && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED, ui_pager_dragging())) { n->finger++; return; }")
        self.assertLess(cb.index("if (kind < 0) return;"), f)
        self.assertLess(f, cb.index("te_hold(hold);"))
        # the drag itself is no move: only the glide after it, the sheet's spring and the pick
        m = body(NAV, "bool nav_pals_moving(void)")
        self.assertIn("s_pal_picking || gp_spring_running(s_pals) || lv_anim_get(s_pal_row, pal_slide_exec)", m)
        p = NAV[NAV.index("case LV_EVENT_PRESSED:", NAV.index("static void pals_swipe_cb(lv_event_t *e)")):]
        p = p[:p.index("break;")]
        self.assertIn("pal_live_stop();", p)                          # the preview stops at the touch
        self.assertIn("lv_anim_delete(s_pal_row, pal_slide_exec);", p)  # and any glide

    def test_lines_and_command(self):
        self.assertIn('use_log("pals: TE %u held (avg %u us), %u at once, %u too slow (%d%%), %u small, %u finger; %u us/row",', SP)
        self.assertIn("board_te_take_kind(TE_K_PALS, &tc)", SP)
        self.assertIn("board_te_take_kind(TE_K_PALS_MOVE, &tc)", NAV)
        self.assertIn('"pals %s: %.1f fps (%d in %d ms), TE %u held, %u at once, %u too slow (%d%%), %u finger; %u us/row"', NAV)
        for w in ('pals_move_end("glide")', 'pals_move_end("slide up")', 'pals_move_end("slide down")'):
            self.assertIn(w, NAV)
        self.assertIn('!strcmp(what, "palswipe 1") || !strcmp(what, "palswipe -1")', NAV)
        self.assertIn("s_pal_cmd = true;   // silent", NAV)

    def test_internal_ram_flat(self):
        self.assertIn("static EXT_RAM_BSS_ATTR board_te_counts_t s_te_n[TE_KINDS];", B)
        self.assertIn("static EXT_RAM_BSS_ATTR lv_image_dsc_t s_gdsc;", SP)


class PreviewBlockFirst(unittest.TestCase):
    def test_taken_first_on_open(self):
        o = body(NAV, "static void open_pals(void)\n{")
        self.assertLess(o.index("if (live_keep_free())"), o.index("pal_res_take();"))
        self.assertLess(o.index("pal_res_take();"), o.index("pals_show();"))
        self.assertLess(o.index("pal_res_take();"), o.index("pal_thumbs_request();"))

    def test_kept_until_close(self):
        c = body(NAV, "static void pals_closed(void)\n{")
        self.assertLess(c.index("pal_free(i);"), c.index("pal_res_give();"))
        self.assertIn("if (px && px == s_pal_res) { s_pal_res_owner = -1; return; }", body(NAV, "static void pal_px_free(uint16_t *px)"))
        self.assertIn("pal_px_free(s_pal_px[i][k])", body(NAV, "static void pal_free(int i)"))
        self.assertIn("if (s_pal_res_busy) { s_pal_res_drop = true; return; }", body(NAV, "static void pal_res_give(void)"))

    def test_middle_face_read_into_it_before_anything_else(self):
        t = body(NAV, "static void pal_prep_task(void *arg)")
        self.assertLess(t.index("if (!job.thumb && !pal_wanted(job.i)) {"), t.index("pals_res_claim("))   # stale jobs read nothing
        self.assertLess(t.index("pals_res_claim("), t.index("if (!res) full = pal_preview(job.dir, &side);"))
        self.assertIn("sprites_load_preview_into(job.dir, s_pal_res, (size_t)PAL_BIG * PAL_BIG * 2, &side)", t)
        self.assertIn("if (full && !res) heap_caps_free(full);", t)
        self.assertIn("for (int k = 0; k < PAL_STEPS; k++) if (px[k]) pal_px_free(px[k]);", t)
        self.assertNotRegex(t, r"heap_caps_free\(px\[k\]\)")
        # busy until the smaller pictures were made from it: a close meanwhile defers the free
        self.assertLess(t.index("if (res && !s_pal_res_drop)"), t.rindex("s_pal_res_busy = false;"))

    def test_read_into_a_given_buffer(self):
        f = body(SP, "static uint8_t *load_still_into(const char *path, int *w, int *h, bool player, uint8_t *into, size_t cap)\n{")
        self.assertIn("if (into && bytes > cap) { close(fd); return NULL; }", f)
        self.assertIn("if (!ok) { if (buf != into) heap_caps_free(buf); return NULL; }", f)


if __name__ == "__main__":
    unittest.main()


class KeptBlockFreedOnce(unittest.TestCase):
    """27 Dec 15:59 panic (tlsf_free assert in pal_res_give as Faces closed): the picture task freed the kept
    270 px block as 'full' once the slot had taken it, then the sheet freed it again."""
    def test_full_freed_only_when_not_the_kept_block(self):
        body = NAV[NAV.index("static void pal_prep_task"):NAV.index("static void pal_q_make")]
        self.assertIn("if (full && !res) heap_caps_free(full);", body)
        self.assertNotIn("full != px[PAL_STEPS - 1]) heap_caps_free(full)", body)
        self.assertEqual(body.count("heap_caps_free(full)"), 1)
