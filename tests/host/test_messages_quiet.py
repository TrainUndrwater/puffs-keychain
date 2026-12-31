"""Messages quiet (27 Dec evening): Messages' real-use fps fell (close 33.9 -> 20.0, glide 25.6 -> 17.2, the call screen
34.5 -> 21.5) on the same moved area, every slow one beside other work (a call, the home face reloading from the card,
Music opening). While Messages moves or covers home: the face holds outright (SPRITES_HOLD_SHEET, bounded), the glass
keeps its last blur (ui_frost_motion), no TE hold (board.c), and one line per motion says so."""
import ctypes, pathlib, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
SPR = (FW / "sprites.c").read_text()
SPRH = (FW / "sprites.h").read_text()
NAV = (FW / "nav.c").read_text()
FROST = (FW / "ui_frost.c").read_text()
BOARD = (FW / "board.c").read_text()

DRIVER = r'''
#include "sheet_hold_logic.h"
#include "te_pace_logic.h"
int on(int bit, long long since, long long now) { return sheet_hold_on(bit, since, now); }
int holds(int held, int sheet, int rebuilt, int own_back, int face_new, int pending)
{ return sheet_player_holds(held, sheet, rebuilt, own_back, face_new, pending); }
int defers(int held, int sheet, int rebuilt, int own_back, int face_new, int pending)
{ return sheet_defers_one_off(held, sheet, rebuilt, own_back, face_new, pending); }
long long max_us(void) { return SHEET_HOLD_MAX_US; }
int kpx(long long px, int frames) { return sheet_kpx_fr(px, frames); }
int face_held(unsigned a, unsigned b) { return sheet_face_held(a, b); }
int te_skip(int up) { return te_pace_skip_messages(up); }
'''


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRIVER)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", f"-I{FW}", "-o", str(d / "t.so"),
                        str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))
        cls.L.on.argtypes = [ctypes.c_int, ctypes.c_longlong, ctypes.c_longlong]
        cls.L.max_us.restype = ctypes.c_longlong
        cls.L.kpx.argtypes = [ctypes.c_longlong, ctypes.c_int]
        cls.L.face_held.argtypes = [ctypes.c_uint, ctypes.c_uint]

    def test_bound(self):
        self.assertEqual(self.L.max_us(), 20000000)
        self.assertTrue(self.L.on(1, 1000, 1000))
        self.assertTrue(self.L.on(1, 1000, 1000 + 20000000))
        self.assertFalse(self.L.on(1, 1000, 1000 + 20000001))   # lapsed: a stuck bit never keeps a face off for good
        self.assertFalse(self.L.on(0, 1000, 1000))
        self.assertFalse(self.L.on(1, 0, 5))                    # never set

    def test_sheet_holds_the_one_off_frames(self):
        # an ordinary hold lets a new face's first frame, home's frame back after the guest, a pending face through
        for k in range(3):
            args = [0, 0, 0]
            args[k] = 1
            self.assertFalse(self.L.holds(1, 0, 0, *args))
            self.assertTrue(self.L.holds(1, 1, 0, *args))        # the sheet hold doesn't
        # a rebuild after a lend still shows its one frame (new buffers: never shown unfilled)
        self.assertFalse(self.L.holds(1, 1, 1, 0, 0, 0))
        self.assertFalse(self.L.holds(0, 1, 0, 0, 0, 0))         # no hold at all: plays
        self.assertTrue(self.L.holds(1, 0, 0, 0, 0, 0))

    def test_defers_only_the_one_offs(self):
        self.assertTrue(self.L.defers(1, 1, 0, 1, 0, 0))
        self.assertTrue(self.L.defers(1, 1, 0, 0, 1, 0))
        self.assertTrue(self.L.defers(1, 1, 0, 0, 0, 1))
        self.assertFalse(self.L.defers(1, 1, 0, 0, 0, 0))   # nothing one-off: the ordinary hold below holds
        self.assertFalse(self.L.defers(1, 1, 1, 0, 1, 0))   # a rebuild shows its frame
        self.assertFalse(self.L.defers(1, 0, 0, 0, 1, 0))   # no sheet: as before
        self.assertFalse(self.L.defers(0, 1, 0, 0, 1, 0))

    def test_line_numbers(self):
        self.assertEqual(self.L.kpx(217156 * 10, 10), 217)
        self.assertEqual(self.L.kpx(5, 0), 0)
        self.assertTrue(self.L.face_held(7, 7))
        self.assertFalse(self.L.face_held(7, 8))

    def test_te_skip(self):
        self.assertTrue(self.L.te_skip(1))
        self.assertFalse(self.L.te_skip(0))


class Presence(unittest.TestCase):
    def test_hold_bit(self):
        self.assertIn("#define SPRITES_HOLD_SHEET 16384", SPRH)
        # a cover hold: the read-ahead's blocks go too (not in RA_COVER_HOLDS' exclusions)
        ex = SPR[SPR.index("#define RA_COVER_HOLDS"):].split("\n")[0]
        self.assertNotIn("16384", ex)

    def test_player_uses_it(self):
        i = SPR.index("sheet_defers_one_off(s_paused || held(), sheet_held(), s_rebuilt_show, g_own_back, s_face_new, face_pending)")
        self.assertIn("continue;", SPR[i:i + 600])
        # just before the ordinary hold, which is unchanged
        self.assertLess(i, SPR.index("if ((s_paused || held()) && !listen_anim && !g_own_back && !s_rebuilt_show && !s_face_new && !face_pending) {"))
        sh = body(SPR, "static bool sheet_held(void)")
        self.assertIn("sheet_hold_on(true, g_sheet_since, esp_timer_get_time())", sh)
        self.assertIn("s_hold &= ~SPRITES_HOLD_SHEET;", sh)    # lapsed: the bit goes
        # its own clock: a sheet set never restarts the slide holds'
        hold = body(SPR, "void sprites_hold(uint16_t bit, bool on)")
        self.assertIn("g_sheet_since = esp_timer_get_time();", hold)
        self.assertLess(hold.index("SPRITES_HOLD_SHEET"), hold.index("s_hold_since = esp_timer_get_time()"))

    def test_faces_guest_still_plays(self):
        # the guest (Faces' preview) plays in its own branch, before the home hold: the sheet hold never reaches it
        g = SPR.index("if (g_f) {\n            if (s_guest_still || shot_held())")
        self.assertLess(g, SPR.index("sheet_defers_one_off("))

    def test_home_frames_counted(self):
        i = SPR.index("show_slot(slot, first);")
        self.assertIn("s_home_frames++;", SPR[i:i + 160])

    def test_nav_sets_and_releases(self):
        self.assertIn("sprites_hold(SPRITES_HOLD_SHEET, s_v[SHEET_CHAT] > 0 || tray_moving);", NAV)
        self.assertIn("sheet_quiet_sync();", body(NAV, "static void apply_sheet(int which, float v)"))
        self.assertIn("HOLD_CHAT | SPRITES_HOLD_SHEET, false);", body(NAV, "void nav_close_sheets(void)"))
        self.assertIn("HOLD_CHAT | SPRITES_HOLD_SHEET, false);", body(NAV, "void nav_home(void)"))

    def test_glass_reused_while_moving(self):
        cb = body(FROST, "static void frost_cb(lv_event_t *e)")
        i = cb.index("if ((s_motion || s->once == ONCE_KEPT) && !g->fresh) holed = true;")   # no capture, no blur: as a holed frame
        self.assertLess(i, cb.index("bool hold = s_blur_frozen"))
        self.assertLess(i, cb.index("if (!holed && uf_capture("))
        mc = body(FROST, "static void motion_cb(lv_timer_t *t)")
        self.assertIn("lv_obj_invalidate(s_slot[i].obj)", mc)   # one re-blur after the motion
        self.assertIn("s_motion = false;", mc)
        self.assertIn("ui_frost_motion();", body(NAV, "static void chat_scroll_cb(lv_event_t *e)"))

    def test_te_skips_messages(self):
        k = body(BOARD, "static int te_kind_now(void)")
        self.assertIn("te_pace_skip_messages(nav_messages_up())", k)
        self.assertLess(k.index("te_pace_skip_messages"), k.index("return te_pace_kind("))
        self.assertIn("bool nav_messages_up(void) { return s_v[SHEET_CHAT] > 0; }", NAV)

    def test_motion_line(self):
        self.assertIn('"messages %s: face held %c, glass reused %c, area %d kpx/fr (raw %d, list %d; %d frames)"', NAV)
        self.assertIn('mm_end(true, s_v[SHEET_CHAT] >= 0.5f ? "open" : "close")', NAV)
        self.assertIn('mm_end(false, s_mm.finger ? "scroll" : "glide")', NAV)


if __name__ == "__main__":
    unittest.main()
