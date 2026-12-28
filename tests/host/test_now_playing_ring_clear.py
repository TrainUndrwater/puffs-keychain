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

    def test_room_chip_at_its_widest(self):
        # above the cover since 27 Dec (under the artist it was too easy to hit instead of play)
        y, h, w = d(LOGIC, "NP_CHIP_Y"), d(LOGIC, "NP_CHIP_H"), d(LOGIC, "NP_CHIP_MAX_W")
        self.assertEqual(w, 220)
        self.inside("room chip, 220 px (its round ends)", box_far(233, y, w, h, h // 2))
        self.assertIn("lv_obj_set_style_max_width(s_chip, NP_CHIP_MAX_W, 0);", MUSIC)
        self.assertIn("at(s_chip, 233, NP_CHIP_Y);", MUSIC)
        # over the cover, 8 px or more apart
        self.assertGreaterEqual(d(LOGIC, "NP_ART_Y") - d(MUSIC, "ART_N") // 2 - (y + h // 2), 8)

    def test_artist_clear_of_the_transport(self):
        self.assertGreaterEqual(d(LOGIC, "NP_CTRL_Y") - d(LOGIC, "NP_PLAY_D") // 2 - (d(LOGIC, "NP_SUB_Y") + LINE["sub"] // 2), 4)
        self.assertLess(d(LOGIC, "NP_CTRL_Y") + d(LOGIC, "NP_PLAY_D") // 2, d(PAGER, "UI_DOTS_Y") - 30)   # over the dots

    def test_long_names_keep_the_count(self):
        self.assertIn("lv_label_set_long_mode(s_chip_l, LV_LABEL_LONG_DOT);", MUSIC)
        self.assertIn('if (nmem > 1) snprintf(n, sizeof(n), "+ %d", nmem - 1);', MUSIC)
        self.assertIn("lv_obj_set_style_max_width(s_chip_l, *n ? CHIP_NAME_W - CHIP_PLUS_W : CHIP_NAME_W, 0);", MUSIC)
        # the name's room plus the rest of the chip never passes the chip's own limit
        self.assertIn("#define CHIP_NAME_W  (NP_CHIP_MAX_W - 26 - 20 - 16 - 3 * 7)", MUSIC)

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
