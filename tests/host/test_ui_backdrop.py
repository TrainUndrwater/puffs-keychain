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
        self.assertIn("lv_draw_dispatch_wait_for_request();", LIB)                 # nothing still drawing behind it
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
        b = NAV[NAV.index("static void chat_backdrop(bool opening)\n{"):][:2600]
        self.assertIn("bool fresh = avatar_pal_colours(&tl, &tr, &bot, CHAT_BACK_PCT);", b)
        self.assertIn("ui_backdrop_set(&s_chat_bd, s_chat_col[0], s_chat_col[1], s_chat_col[2], CHAT_BACK_FLOOR)", b)
        self.assertNotIn("ui_backdrop_free(&s_chat_bd)", NAV)   # kept for good: see ChatNeverBlack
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


class OverTheGradient(unittest.TestCase):
    """Owner, 13 Dec 10:43: no black bar behind "Watching", and Music's soft text shadow on text
    and titles drawn straight over a gradient."""
    WATCH = (MAIN / "watch.c").read_text()

    def test_no_black_boxes_over_the_gradient(self):
        w = self.WATCH
        self.assertIn("if (over_gradient()) lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);", w)
        for holder in ("on_gradient(box(parent, 466, h, 0, 0x000000))", "on_gradient(box(parent, 466, 64, 0, 0x000000))",
                       "on_gradient(box(parent, 466, 36, 0, 0x000000))"):
            self.assertIn(holder, w, holder)
        lo = w[w.index("static void list_open(int page)\n{"):]
        self.assertLess(lo.index("stack_backdrop(page == 3 || page == 0);"), lo.index("list_fill();"))   # known before the rows are made

    def test_shadow_is_musics(self):
        music = (MAIN / "music.c").read_text()
        self.assertIn("#define SHADOW_OPA  90", music)             # Music's own, unchanged
        self.assertIn("#define UI_BD_SHADOW_OPA 90", HDR)
        self.assertIn("#define UI_BD_SHADOW_DY  1", HDR)
        self.assertIn("d.color = lv_color_black();", LIB)
        self.assertIn("lv_obj_add_event_cb(label, shadow_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);", LIB)   # under the text, drawn by the label

    def test_titles_and_loose_text_have_it(self):
        w = self.WATCH
        self.assertIn("shadowed(label(h, &inter_bold_28, 0xF2F2F2, text))", w)        # Alerts, Watching, Watch
        self.assertIn("shadowed(label(h, &inter_semibold_16, 0x8A8A8A, text))", w)    # captions
        self.assertIn('shadowed(label(s_list, &inter_semibold_16, 0x98989F, "Ask Puffs to watch something"))', w)
        self.assertIn("if (over_gradient()) ui_backdrop_text_shadow(l);", w)          # only over a gradient

    def test_chat_stamps_and_hints(self):
        # the chat's loose text (time stamps, status lines, the empty hint), not the bubbles' own
        self.assertEqual(NAV.count("if (!s_light) ui_backdrop_text_shadow("), 4)


class ChatNeverBlack(unittest.TestCase):
    """Owner, 13 Dec 1:26 PM, beta build in real use (fox, spoken asks): the chat background was
    black. A voice ask takes the largest piece of PSRAM for the question before the chat opens;
    the bands then did not fit above the 300 KB floor, and a miss meant plain black."""
    BODY = NAV[NAV.index("static void chat_backdrop(bool opening)\n{"):NAV.index("// (No soft fades at the top and bottom edge any more")]

    def test_the_bands_are_taken_at_boot_and_kept(self):
        i = NAV.index("s_chat_bg = ui_backdrop_create(&s_chat_bd, chat, 466);")
        self.assertIn("ui_backdrop_set(&s_chat_bd, s_chat_col[0], s_chat_col[1], s_chat_col[2], 0)", NAV[i:i + 400])
        self.assertNotIn("ui_backdrop_free(&s_chat_bd)", NAV)
        # once held, a new set of colours needs no memory at all
        self.assertIn("if (!ui_backdrop_ready(b) && !music_bands_fit(", LIB)

    def test_no_pal_picture_uses_last_or_default_colours(self):
        import re
        self.assertIn("if (fresh && !(s_chat_col_pal && col_near(", self.BODY)   # (near colours kept, 19 Dec)
        self.assertIn("s_chat_col[0] = tl; s_chat_col[1] = tr; s_chat_col[2] = bot; s_chat_col_pal = true;", self.BODY)
        for name in ("CHAT_BACK_DEF_TL", "CHAT_BACK_DEF_TR", "CHAT_BACK_DEF_B"):
            v = int(re.search(r"#define %s\s+0x([0-9A-Fa-f]{6})" % name, NAV).group(1), 16)
            self.assertGreater((v >> 16) + ((v >> 8) & 255) + (v & 255), 90, name)   # a colour, not black

    def test_short_memory_gives_a_flat_colour_not_black(self):
        self.assertIn("if (flat) lv_obj_set_style_bg_color(s_chat_sheet, lv_color_hex(music_mix3(", self.BODY)

    def test_every_open_says_which_path_it_took(self):
        self.assertIn('"chat backdrop: colours %s, %s"', self.BODY)

    def test_light_theme_untouched(self):
        self.assertIn("if (opening && !s_light) {", self.BODY)

