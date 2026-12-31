"""Now playing sits inside the volume ring with room to spare: the cover's corners, the title and artist lines, the
room chip at its widest (a long room name plus "+ N") and the transport each keep NP_RING_CLEAR px or more inside
the ring's inner edge with a finger on it. The chip sits above the cover (27 Dec), and the
ring's ends stay clear of the page dots. Worked out from the numbers the code lays out with."""
import math
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
LOGIC = (FW / "music_logic.h").read_text()
MUSIC = (FW / "music.c").read_text()
PAGER = (FW / "ui_pager.h").read_text()


def d(src, name):
    m = re.search(rf"#define {name} +\(?(-?\d+)", src)
    assert m, name
    return int(m.group(1))


R, W_HELD, CX, CY = d(LOGIC, "RING_R"), d(LOGIC, "RING_W_HELD"), d(LOGIC, "RING_CX"), d(LOGIC, "RING_CY")
INNER = R - W_HELD // 2
CLEAR = d(LOGIC, "NP_RING_CLEAR")
LINE = {"title": 32, "sub": 28}   # Inter 26 / 22 line heights


def far(x, y):
    return math.hypot(x - CX, y - CY)


def box_far(cx, cy, w, h, radius=0):
    """The farthest point of a (rounded) box from the ring's centre."""
    x, y = abs(cx - CX) + w / 2 - radius, abs(cy - CY) + h / 2 - radius
    return math.hypot(x, y) + radius if radius else math.hypot(x, y)


class NowPlayingInsideTheRing(unittest.TestCase):
    def inside(self, what, dist):
        self.assertGreaterEqual(INNER - dist, CLEAR, f"{what}: {INNER - dist:.0f} px inside the ring")

    def test_cover(self):
        n = d(MUSIC, "ART_N")
        self.assertIn("at(s_art, 233, NP_ART_Y);", MUSIC)
        self.inside("cover", box_far(233, d(LOGIC, "NP_ART_Y"), n, n, 24))
        self.inside("cover (square corner)", box_far(233, d(LOGIC, "NP_ART_Y"), n, n))

    def test_title_and_artist(self):
        self.inside("title", box_far(233, d(LOGIC, "NP_TITLE_Y"), 334, LINE["title"]))
        self.inside("artist", box_far(233, d(LOGIC, "NP_SUB_Y"), 306, LINE["sub"]))
        cover_bottom = d(LOGIC, "NP_ART_Y") + d(MUSIC, "ART_N") // 2
        self.assertGreaterEqual(d(LOGIC, "NP_TITLE_Y") - LINE["title"] // 2, cover_bottom)

    def test_button_clear_of_the_held_ring(self):   # its widest, alone and with two lines; its words: test_status_bubble.py
        logic = (FW / "status_bubble_logic.c").read_text()
        for name in ("SB_ALONE", "SB_SAID"):
            h, rnd, _, _, most = map(int, re.search(name + r" = \{ (\d+), (\d+), (\d+), (\d+), (\d+) \}", logic).groups())
            self.assertLessEqual(box_far(233, 102 - h / 2, most, h, rnd), R - W_HELD / 2, name)

    def test_artist_clear_of_the_transport(self):
        self.assertGreaterEqual(d(LOGIC, "NP_CTRL_Y") - d(LOGIC, "NP_PLAY_D") // 2 - (d(LOGIC, "NP_SUB_Y") + LINE["sub"] // 2), 4)
        self.assertLess(d(LOGIC, "NP_CTRL_Y") + d(LOGIC, "NP_PLAY_D") // 2, d(PAGER, "UI_DOTS_Y") - 30)   # over the dots

    def test_transport(self):
        y, play, side, dx = (d(LOGIC, k) for k in ("NP_CTRL_Y", "NP_PLAY_D", "NP_SIDE_D", "NP_SIDE_DX"))
        self.inside("play", box_far(233, y, play, play, play // 2))
        self.inside("previous / next", box_far(233 + dx, y, side, side, side // 2))
        self.assertGreaterEqual(dx - side // 2 - play // 2, 8)   # the buttons apart

    def test_ring_ends_clear_the_dots(self):
        start, span = d(LOGIC, "RING_START"), d(LOGIC, "RING_SPAN")
        dots_y = d(PAGER, "UI_DOTS_Y")
        for deg in (start, start + span / 10):
            a = math.radians(deg)
            x, y = CX + R * math.cos(a), CY + R * math.sin(a)
            # the end cap (a round end, W_HELD wide) against the dots (a row about 80 px wide, 10 high)
            dx = max(0, abs(x - 233) - 40 - W_HELD / 2)
            dy = max(0, abs(y - dots_y) - 5 - W_HELD / 2)
            self.assertGreaterEqual(math.hypot(dx, dy), 12, f"ring end at {deg}°")


if __name__ == "__main__":
    unittest.main()
