"""Music's touches, as recorded paths: what may become a volume change.

A touch alone never changes volume; a pull that starts in the top band, near straight down, is the pull home; a page
swipe at the sides is a page; only a clear move along the ring (or sideways on the Controls volume row) is volume, and
it moves from the level it had (music_ring_move, music_vol_drag), never to the finger.
"""
import ctypes
import math
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
H = (FW / "music_logic.h").read_text()
MG = {n: i for i, n in enumerate(re.search(r"enum \{ (MG_WAIT[^}]*)\}", H).group(1).replace(" ", "").split(","))}
PILL = (60, 296, 406, 352)   # the Controls volume row (music.c: 346 x 56 at 233,324)


class Paths(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.music_ring_hit.restype = ctypes.c_bool
        cls.L.music_vol_gesture.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_bool, ctypes.c_bool, ctypes.c_int]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def ring(self, x0, y0, deg, length=60):
        """What a straight stroke from x0,y0 heading deg (0 right, 90 down) becomes on Now playing's ring:
        None (not on the ring), or the first decision (MG_RING / MG_IGNORE)."""
        if not self.L.music_ring_hit(x0, y0):
            return None
        for d in range(1, length + 1):
            dx, dy = round(d * math.cos(math.radians(deg))), round(d * math.sin(math.radians(deg)))
            g = self.L.music_ring_gesture(x0, y0, dx, dy)
            if g != MG["MG_WAIT"]:
                return g
        return MG["MG_WAIT"]

    def controls(self, x0, y0, deg, length=60):
        on_row = PILL[0] <= x0 <= PILL[2] and PILL[1] <= y0 <= PILL[3]
        for d in range(1, length + 1):
            dx, dy = round(d * math.cos(math.radians(deg))), round(d * math.sin(math.radians(deg)))
            g = self.L.music_vol_gesture(dx, dy, False, on_row, x0)
            if g != MG["MG_WAIT"]:
                return g
        return MG["MG_WAIT"]

    def arc(self, a_from, a_to, r=213, step=5):
        for a in range(a_from, a_to + 1, step):
            yield a, round(233 + r * math.cos(math.radians(a))), round(233 + r * math.sin(math.radians(a)))

    def test_a_touch_alone_is_never_volume(self):
        for _, x, y in self.arc(135, 405):
            for dx, dy in ((0, 0), (3, 4), (-6, 5), (8, -7)):   # under RING_MOVE_PX
                self.assertEqual(self.L.music_ring_gesture(x, y, dx, dy), MG["MG_WAIT"], (x, y, dx, dy))
        self.assertIn("#define RING_MOVE_PX  12", H)

    def test_pulls_from_the_whole_top_band_go_home(self):
        for a, x, y in self.arc(180, 360):   # the upper half of the ring
            if y >= 140:
                continue
            for slant in (-25, -15, 0, 15, 25):   # straight and slightly slanted pulls
                g = self.ring(x, y, 90 + slant)
                self.assertNotEqual(g, MG["MG_RING"], f"pull from {a} deg ({x},{y}) slant {slant}")
        for x in range(70, 400, 20):   # and from inside the top band, not on the ring
            self.assertIn(self.ring(x, 100, 90), (None, MG["MG_IGNORE"]))

    def test_page_swipes_at_the_sides_are_pages(self):
        for y in range(180, 300, 15):
            for x, deg in ((22, 0), (30, 10), (444, 180), (436, 170)):
                self.assertNotEqual(self.ring(x, y, deg), MG["MG_RING"], (x, y, deg))

    def test_real_ring_drags_both_ways(self):
        for a, x, y in self.arc(140, 400, step=20):
            for turn in (90, -90):   # along the ring: clockwise and back
                deg = a + turn
                self.assertEqual(self.ring(x, y, deg), MG["MG_RING"], f"drag at {a} deg, {'cw' if turn > 0 else 'ccw'}")

    def test_the_ring_moves_from_its_level_never_to_the_finger(self):
        self.assertEqual(self.L.music_ring_move(70, 0), 70)          # no movement: where it was
        self.assertEqual(self.L.music_ring_move(70, 270), 80)        # 27 degrees along: +10 % of travel
        self.assertEqual(self.L.music_ring_move(70, -270), 60)
        self.assertEqual(self.L.music_vol_drag(70, 0, 346), 70)      # the Controls row too

    def test_controls_pulls_from_the_top_go_home_over_the_row(self):
        for x in range(80, 400, 40):
            for slant in (-20, 0, 20):
                self.assertEqual(self.controls(x, 60, 90 + slant), MG["MG_VERTICAL"], (x, slant))   # starts above the row
        self.assertEqual(self.controls(233, 324, 90), MG["MG_VERTICAL"])   # even straight down from on the row
        self.assertEqual(self.controls(233, 324, 0), MG["MG_VOLUME"])      # sideways on the row: its slider
        self.assertEqual(self.controls(233, 200, 180), MG["MG_PAGE"])      # sideways elsewhere: a page

    def test_speaker_commands_only_after_a_confirmed_drag(self):
        m = (FW / "music.c").read_text()
        self.assertIn("if (mode == D_WAIT) {   // a tap: never a volume", m)
        self.assertIn('if (v_now != v_begin) send_volume("", v_now);   // never just for a touch', m)
        self.assertEqual(m.count("send_volume("), 7)   # its definition, the side buttons (2), the slider and the ring (live, release)


if __name__ == "__main__":
    unittest.main()
