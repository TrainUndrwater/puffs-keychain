"""perf/30fps (13 Dec): the shared gradient backdrop (firmware/main/ui_backdrop.c) and the chat
on it. The chat's blurred-pal picture (434 KB read from PSRAM under every frame, and a blur
at every open) is replaced by opaque dithered bands in the pal's own colours (owner, 13 Dec).
The band arithmetic itself is music_band_tile, tested in test_music.py."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MAIN = ROOT / "firmware/main"
LIB = (MAIN / "ui_backdrop.c").read_text()
HDR = (MAIN / "ui_backdrop.h").read_text()
NAV = (MAIN / "nav.c").read_text()


class UiBackdrop(unittest.TestCase):
    def test_bands_are_plain_copies(self):
        # one object copies each row from its band's small tile straight onto the strip
        self.assertIn("lv_obj_add_event_cb(box, draw_cb, LV_EVENT_DRAW_MAIN, b);", LIB)
        self.assertIn("lv_memcpy(d, src, (size_t)(c.x2 - c.x1 + 1) * 2);", LIB)
        self.assertIn("(by - band_y(i)) % band_rows(i)", LIB)                      # the tile repeats down its band
        self.assertIn("CONFIG_LV_OS_NONE=y", (ROOT / "firmware/sdkconfig.defaults").read_text())   # nothing still drawing behind it
        self.assertIn("d.tile = 1;", LIB)                                          # other layers: LVGL tiles it
        self.assertIn(".cf = LV_COLOR_FORMAT_RGB565", LIB)                         # opaque: no blend
        self.assertNotIn("lv_image_create", LIB)
        self.assertIn("music_band_tile(tl, tr, bot, b->tile[i], b->w, rows, band_y(i), i ? UI_BD_BAND_H : rows, UI_BD_H, UI_BD_GLOW_Y);", LIB)

    def test_music_uses_it(self):
        music = (MAIN / "music.c").read_text()
        self.assertIn("ui_backdrop_create(&s_bd, par, PAGE_W)", music)
        self.assertIn("ui_backdrop_set(&s_bd, tl, tr, bot, 0)", music)
        self.assertNotIn("music_band_tile(", music)          # one copy of the band drawing, in the library
        self.assertIn("else b->more = box;", LIB)           # Music's second view (the Volume panel)
        for k, v in (("UI_BD_ROWS", 8), ("UI_BD_ROWS_B", 4), ("UI_BD_BAND_H", 8), ("UI_BD_GLOW_Y", 184)):   # Music's numbers of 11 Dec
            self.assertEqual(int(re.search(rf"#define {k}\s+(\d+)", HDR).group(1)), v, k)

    def test_memory(self):
        d = {k: int(v) for k, v in re.findall(r"#define (UI_BD_ROWS_B|UI_BD_ROWS|UI_BD_BAND_H|UI_BD_GLOW_Y)\s+(\d+)", HDR)}
        nb = (466 - d["UI_BD_GLOW_Y"] + d["UI_BD_BAND_H"] - 1) // d["UI_BD_BAND_H"]
        total = 466 * 2 * (d["UI_BD_ROWS"] + nb * d["UI_BD_ROWS_B"])
        self.assertLess(total, 150 * 1024)             # 138 KB, was a 434 KB picture
        self.assertIn("MALLOC_CAP_SPIRAM", LIB)
        self.assertNotIn("MALLOC_CAP_INTERNAL", LIB)
        self.assertIn("music_bands_fit(heap_caps_get_free_size(MALLOC_CAP_SPIRAM), ui_backdrop_bytes(b->w), floor)", LIB)   # or nothing: plain black

    def test_chat_uses_it(self):
        b = NAV[NAV.index("static void chat_backdrop(bool opening)\n{"):][:1200]
        self.assertIn("avatar_pal_colours(&tl, &tr, &bot, CHAT_BACK_PCT) && ui_backdrop_set(&s_chat_bd, tl, tr, bot, CHAT_BACK_FLOOR)", b)
        self.assertIn("if (!opening) ui_backdrop_free(&s_chat_bd);", b)       # the room goes back when the chat closes
        self.assertIn("opening && !s_light", b)                               # light mode: plain, as before
        self.assertNotIn("avatar_pal_blur(", NAV)                             # no blur at chat open any more
        self.assertNotIn("466 * 466 * 2", b)
        self.assertIn("s_chat_bg = ui_backdrop_create(&s_chat_bd, chat, 466);", NAV)
        # visible colour, as Music's: the pal's own pixels only (not the black around it), at 65%
        av = (MAIN / "avatar.c").read_text()
        self.assertIn("#define CHAT_BACK_PCT   65", NAV)
        self.assertIn("if (pr + pg + pb < PAL_DARK) continue;", av)
        self.assertIn('"ui_backdrop.c"', (MAIN / "CMakeLists.txt").read_text())






class RefreshPeriod(unittest.TestCase):
    def test_twenty_ms(self):
        # perf/30fps, 13 Dec: 10 ms froze the Pals screen for 20 s and the keychain restarted itself
        self.assertIn("\nCONFIG_LV_DEF_REFR_PERIOD=20\n", (ROOT / "firmware/sdkconfig.defaults").read_text())
