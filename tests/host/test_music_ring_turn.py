"""27 Dec: turning the volume on Music's ring at its left / right sides collapsed the screen (a press that moved
before the 300 ms hold became the pull home or a page). Now the direction relative to the ring decides: from the
band's outer part (RING_TURN_IN px out or more), RING_TURN_PX px within RING_TURN_DEG of the tangent is the volume at
once; toward / away from the centre or at a slant is the pull home or a page; a still hold is the volume anywhere in
the band. Volume panel: a drag begun on a slider never closes it, its slider angle is +-50 deg. A grid of touch
points x directions, fake strokes only: nothing here reaches a speaker."""
import ctypes
import math
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
H = (FW / "music_logic.h").read_text()
M = (FW / "music.c").read_text()
MG = {n: i for i, n in enumerate(re.search(r"enum \{ (MG_WAIT[^}]*)\}", H).group(1).replace(" ", "").split(","))}
DIRS = {"right": (1, 0), "left": (-1, 0), "down": (0, 1), "up": (0, -1),
        "down-right": (1, 1), "down-left": (-1, 1), "up-right": (1, -1), "up-left": (-1, -1)}


def at(clock_deg, r):
    """A point r px out at a screen angle (0 = 3 o'clock, 90 = 6 o'clock, y down)."""
    a = math.radians(clock_deg)
    return round(233 + r * math.cos(a)), round(233 + r * math.sin(a))


class Decide(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        L = cls.L = ctypes.CDLL(str(so))
        L.music_ring_hit.restype = ctypes.c_bool
        L.music_vol_gesture.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_int]
        L.music_vp_pull_closes.argtypes = [ctypes.c_int] * 4 + [ctypes.c_bool]
        L.music_vp_pull_closes.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def stroke(self, x0, y0, d, px=40, ms=150):
        """drag_tick's decision over a straight stroke: 'ring' (hold), 'turn', 'gesture' (home / page), 'wait'."""
        ux, uy = DIRS[d] if isinstance(d, str) else d
        n = math.hypot(ux, uy)
        for k in range(1, px + 1):
            g = self.L.music_ring_gesture(x0, y0, round(ux / n * k), round(uy / n * k), ms * k // px)
            if g != MG["MG_WAIT"]:
                return {MG["MG_RING"]: "ring", MG["MG_TURN"]: "turn", MG["MG_IGNORE"]: "gesture"}[g]
        return "wait"

    def test_constants(self):
        for d in ("#define RING_TURN_IN  188", "#define RING_TURN_PX  14", "#define RING_TURN_DEG 30",
                  "#define RING_HOLD_MS   300", "#define RING_HOLD_SLOP 10", "#define MG_ROW_DEG 50"):
            self.assertIn(d, H)

    def test_turning_at_3_and_9_is_volume(self):
        for r in (190, 205, 218, 230):
            for clock in (0, 180):          # 3 and 9 o'clock: up or down runs along the ring
                x, y = at(clock, r)
                self.assertTrue(self.L.music_ring_hit(x, y))
                for d in ("up", "down"):
                    self.assertEqual(self.stroke(x, y, d), "turn", (clock, r, d))
            for clock in (270,):            # 12 o'clock: the top edge is the pull down's, or a page's (29 Dec)
                x, y = at(clock, r)
                for d in ("left", "right"):
                    self.assertEqual(self.stroke(x, y, d), "gesture", (clock, r, d))

    def test_pull_down_from_the_top_still_goes_home(self):
        for r in (170, 190, 218, 230):
            for clock in (255, 270, 285):
                x, y = at(clock, r)
                for d in ("down", (1, 4), (-1, 4)):
                    self.assertEqual(self.stroke(x, y, d), "gesture", (clock, r, d))

    def test_swipe_in_from_the_sides_still_turns_the_page(self):
        for r in (170, 190, 218, 230):
            for y_off in (-40, 0, 40):
                x, y = 233 - r, 233 + y_off   # the left edge, swiping right (in)
                self.assertEqual(self.stroke(x, y, "right"), "gesture", (x, y))
                x = 233 + r                    # the right edge, swiping left
                self.assertEqual(self.stroke(x, y, "left"), "gesture", (x, y))

    def test_diagonals_are_gestures_at_the_sides_and_top(self):
        for clock in (0, 180, 270):
            x, y = at(clock, 215)
            for d in ("down-right", "down-left", "up-right", "up-left"):   # 45 deg off the tangent: a slant
                self.assertEqual(self.stroke(x, y, d), "gesture", (clock, d))

    def test_along_the_ring_at_a_diagonal_place(self):
        for clock, along in ((315, ("up-left", "down-right")), (225, ("up-right", "down-left")),
                             (135, ("up-left", "down-right")), (45, ("up-right", "down-left"))):
            x, y = at(clock, 215)
            if not self.L.music_ring_hit(x, y):
                continue
            for d in along:
                self.assertEqual(self.stroke(x, y, d), "turn", (clock, d))
            for d in ("up", "down", "left", "right"):   # 45 deg off it
                self.assertEqual(self.stroke(x, y, d), "gesture", (clock, d))

    def test_the_inner_band_needs_the_hold(self):
        for clock in (0, 180, 270):
            x, y = at(clock, 175)
            self.assertTrue(self.L.music_ring_hit(x, y))
            for d in DIRS:
                self.assertEqual(self.stroke(x, y, d), "gesture", (clock, d))

    def test_a_still_hold_anywhere_in_the_band(self):
        for clock in (0, 90 + 60, 180, 270, 330):
            for r in (170, 200, 228):
                x, y = at(clock, r)
                if y < 70:
                    self.assertEqual(self.L.music_ring_gesture(x, y, 3, -2, 900), MG["MG_WAIT"])   # the top edge: never
                    continue
                self.assertEqual(self.L.music_ring_gesture(x, y, 3, -2, 299), MG["MG_WAIT"])
                self.assertEqual(self.L.music_ring_gesture(x, y, 3, -2, 300), MG["MG_RING"])

    def test_no_turn_before_14_px_or_past_30_deg(self):
        x, y = at(0, 215)
        self.assertEqual(self.L.music_ring_gesture(x, y, 0, -13, 50), MG["MG_WAIT"])    # 13 px: not yet a direction
        self.assertEqual(self.L.music_ring_gesture(x, y, 0, -14, 50), MG["MG_TURN"])
        self.assertEqual(self.L.music_ring_off_tangent(x, y, 0, -20), 0)
        self.assertEqual(self.L.music_ring_off_tangent(x, y, -20, 0), 90)
        t29, t31 = math.tan(math.radians(29)), math.tan(math.radians(31))
        self.assertEqual(self.L.music_ring_gesture(x, y, -round(100 * t29), -100, 50), MG["MG_TURN"])
        self.assertEqual(self.L.music_ring_gesture(x, y, -round(100 * t31), -100, 50), MG["MG_IGNORE"])

    def test_slider_drags_never_close_the_panel(self):
        L = self.L
        for ang in range(-180, 181, 5):   # every direction from a slider's row
            dx, dy = round(40 * math.cos(math.radians(ang))), round(40 * math.sin(math.radians(ang)))
            for x0 in (10, 30, 200):       # the left edge too
                g = L.music_vol_gesture(dx, dy, True, True, x0)
                self.assertNotEqual(g, MG["MG_CLOSE"], (ang, x0))
                for y0, scroll in ((30, 0), (200, 0), (200, 90)):
                    self.assertFalse(L.music_vp_pull_closes(g, dy, y0, scroll, True), (ang, x0, y0))
                off = abs(math.degrees(math.atan2(abs(dy), abs(dx))))
                if off < 49:
                    self.assertEqual(g, MG["MG_VOLUME"], ang)
                elif off > 51:
                    self.assertEqual(g, MG["MG_VERTICAL"], ang)

    def test_the_panel_still_closes_off_the_sliders(self):
        L = self.L
        self.assertEqual(L.music_vol_gesture(40, 5, True, False, 200), MG["MG_CLOSE"])   # a gap, swiping right
        self.assertEqual(L.music_vol_gesture(40, 5, True, False, 20), MG["MG_CLOSE"])    # the edge
        g = L.music_vol_gesture(0, 40, True, False, 200)
        self.assertTrue(L.music_vp_pull_closes(g, 40, 30, 120, False))    # down from the title
        self.assertTrue(L.music_vp_pull_closes(g, 40, 200, 0, False))     # a gap, list at its top

    def test_music_uses_it(self):
        d = M[M.index("static void drag_tick(lv_timer_t *t)"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("int g = music_ring_gesture(p0.x, p0.y, dx, dy, ms);", d)
        take = d[d.index("if (g == MG_RING || g == MG_TURN) {"):]
        take = take[:take.index("return;")]
        self.assertIn("v_now = v_begin = v_sent = s_d->now.volume;", take)   # the current volume: no jump
        self.assertIn("r_prev = music_ring_sweep(p.x, p.y);", take)           # counted from where it decided
        self.assertIn("bool felt = ui_micro_hold_buzz();", take)              # the same firm buzz
        self.assertIn('use_log("ring turn: from %d, %d deg off the ring, r %d, %d ms"', take)
        self.assertIn("lv_indev_wait_release(in);", take)                     # locked till the finger lifts
        self.assertIn("music_vp_pull_closes(g, dy, p0.y, (int)lv_obj_get_scroll_y(s_vp_list), sl >= 0)", d)
        self.assertIn("#include <math.h>", M)


if __name__ == "__main__":
    unittest.main()
