"""The home Sonos button turns to the conic gradient while Sonos plays (22 Dec), clear glass otherwise
(27 Dec)."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


class MusicTile(unittest.TestCase):
    def test_the_playing_tile_is_baked(self):
        src = (FW / "home_tiles.c").read_text()
        self.assertIn("const lv_image_dsc_t home_tile_sonos_on", src)
        self.assertNotIn("const lv_image_dsc_t home_tile_sonos ", src)   # the dark tile went: glass instead
        self.assertIn("home_tile_sonos_on", (FW / "home_tiles.h").read_text())

    def test_gradient_is_the_approved_one(self):
        t = (ROOT / "tools" / "make_home_tiles.py").read_text()
        self.assertIn('PLAYING = ["#5B7CFA", "#8A4FE0", "#E06BC8", "#FF9A9E", "#5B7CFA"]', t)
        self.assertIn("PLAYING_FROM = 225.0", t)

    def test_play_and_stop_swap_the_picture_from_music_state(self):
        c = (FW / "home_mic.c").read_text()
        tick = c[c.index("void home_mic_tick(void)"):]
        self.assertIn("music_now_playing(", tick)
        self.assertIn("show(s_music, !playing);   // paused or unknown: the glass", tick)
        self.assertIn("show(s_music_on, playing);", tick)
        self.assertIn("show(s_music, on && !s_playing);", tick)

    def test_no_new_polling(self):
        c = (FW / "home_mic.c").read_text()
        self.assertNotRegex(c, r"music_(refresh|poll|fetch)|request\(\"/music\"")


if __name__ == "__main__":
    unittest.main()
