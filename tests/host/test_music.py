"""Music app (Sonos, owner 11 Dec 7:36): source guards for how it's reached, how the
finger works on it (pages sideways; up is always the drawer, down always the chat),
the one-minute close, waking to Now playing, and its pictures going back to PSRAM."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/main"
MUSIC = (FW / "music.c").read_text()
NAV = (FW / "nav.c").read_text()
MAIN = (FW / "main.c").read_text()


def body(src, start):
    i = src.index(start)
    return src[i:src.index("\n}\n", i)]


class Drawer(unittest.TestCase):
    def test_icon_after_watching(self):
        w = NAV.index('&icon_watch, "Watching")')
        m = NAV.index('&icon_music, "Music")')
        self.assertLess(w, m)
        self.assertIn("icon_tile(TILE_MUSIC, APPS_COL(1), APPS_ROW(1)", NAV)
        self.assertIn('"icon_music.c"', (FW / "CMakeLists.txt").read_text())

    def test_tile_opens_music(self):
        self.assertIn("case TILE_MUSIC: music_open_panel(); break;", NAV)

    def test_statics_in_psram(self):
        self.assertIn("music (extram_bss)", (FW / "extram.lf").read_text())


class Finger(unittest.TestCase):
    def test_no_swipe_up_to_home_on_music(self):
        # the other panels close with a swipe up from the bottom (notes_drag_cb); Music's
        # swipe up is the drawer, so it isn't one of them
        i = NAV.index("lv_obj_t *panels[] = {")
        self.assertNotIn("s_music", NAV[i:NAV.index("};", i)])

    def test_vertical_goes_to_the_sheets(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("nav_music_sheet(0, dy, 0);", d)
        self.assertIn("nav_music_sheet(2, p.y - p0.y, ui_drag_velocity(&gy));", d)
        s = body(NAV, "void nav_music_sheet(int phase, int dy, float v)")
        self.assertIn("s_music_sheet = dy > 0 ? SHEET_CHAT : SHEET_TRAY;", s)   # down: chat, up: drawer
        self.assertIn("settle_v(s_music_sheet, open, toward);", s)
        self.assertIn("ui_drag_past_half(s_v[s_music_sheet] * SHEET_D, toward, SHEET_D)", s)

    def test_lists_scroll_before_the_sheets(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("lv_obj_get_scroll_y(list) > 0", d)
        self.assertIn("lv_obj_get_scroll_bottom(list) > 0", d)

    def test_pages_follow_the_finger_and_spring(self):
        d = body(MUSIC, "static void drag_tick(lv_timer_t *t)")
        self.assertIn("strip_apply(NULL, (int32_t)x);", d)      # 1:1 with the finger
        self.assertIn("gp_rubber(", d)                          # past the ends
        self.assertIn("ui_drag_project(s_off, v)", d)                # the flick is projected
        self.assertIn("if (page > start_page + 1) page = start_page + 1;", d)
        self.assertIn("gp_spring(&s_off, strip_apply", MUSIC)

    def test_page_choice_model(self):
        # the same arithmetic as drag_tick: nearest page to where the flick would rest
        def choose(off, v, start):
            rest = off + v * 0.998 / (1 - 0.998)
            page = int((-rest + 233) / 466)
            if rest > 0:
                page = 0
            return max(start - 1, min(start + 1, max(0, min(2, page))))
        self.assertEqual(choose(-466 - 100, 0, 1), 1)      # a short drag springs back
        self.assertEqual(choose(-466 - 240, 0, 1), 2)      # past halfway: the next page
        self.assertEqual(choose(-466 - 60, -1.2, 1), 2)    # a quick flick turns it too
        self.assertEqual(choose(-466 + 60, 1.2, 1), 0)
        self.assertEqual(choose(-2 * 466 - 300, -3.0, 2), 2)   # never past the last page
        self.assertEqual(choose(-300, -9.0, 0), 1)             # at most one page per swipe

    def test_swipe_is_never_a_tap(self):
        for cb in ("static void play_cb", "static void rec_cb", "static void room_cb", "static void rep_cb"):
            self.assertIn("if (s_swiped) return;", body(MUSIC, cb), cb)

    def test_volume_slider_keeps_its_touch(self):
        self.assertIn("if (s_vol_held) { mode = D_IGNORE; return; }", MUSIC)


class Screens(unittest.TestCase):
    def test_opens_on_now_playing(self):
        self.assertIn("s_cur = PG_NOW;", body(MUSIC, "void music_shown(void)"))

    def test_one_minute_close_is_the_panels(self):
        # Music is a nav panel: screens_idle_tick's go(s_home) closes it like Settings
        self.assertIn("s_music = new_screen();", NAV)
        self.assertIn("go(s_music, LV_SCR_LOAD_ANIM_NONE);", NAV)
        self.assertIn("if (s_panel) go(s_home, LV_SCR_LOAD_ANIM_NONE);", body(NAV, "static void screens_idle_tick(void)"))

    def test_pictures_freed_when_closed(self):
        self.assertIn("if (s_music && a->var == s_music) music_hidden();", NAV)
        h = body(MUSIC, "void music_hidden(void)")
        for buf in ("s_artpic", "s_bgpic", "s_thumb[k]"):
            self.assertIn(f"pic_free(&{buf}.px", h)

    def test_drawer_or_chat_take_over(self):
        t = body(NAV, "static void music_panel_tick(void)")
        self.assertIn("panel_close_now();", t)
        self.assertIn("panel_closed(&(lv_anim_t){ .var = s_music });", t)

    def test_wake_with_music_opens_it(self):
        self.assertIn("music_on_wake();", MAIN)
        w = body(MUSIC, "static void worker(void *arg)")
        self.assertIn("if (n > 0 && parse_summary(buf) && j.k == J_WAKE && s_d->any_playing)", w)
        t = body(MUSIC, "void music_tick(void)")
        self.assertIn("if (nav_on_home() && !talk_busy()) nav_open_music();", t)

    def test_chat_card(self):
        self.assertIn("music_card_json(json) ? music_card_create(row, json) : weather_card_create(row, json)", NAV)
        self.assertIn("music_card_json(card) ? music_card_create(crow, card)", NAV)
        self.assertIn("static void card_cb(lv_event_t *e) { (void)e; nav_open_music(); }", MUSIC)

    def test_repeat_cycles_off_all_one(self):
        r = body(MUSIC, "static void rep_cb(lv_event_t *e)")
        self.assertIn('!strcmp(r, "all") ? "one" : !strcmp(r, "one") ? "off" : "all"', r)

    def test_inter_everywhere_but_symbols(self):
        fonts = set(re.findall(r"&(\w+_\d+)", MUSIC))
        self.assertTrue(all(f.startswith(("inter_", "lv_font_montserrat_")) for f in fonts), fonts)
        for m in re.finditer(r"label\([^,]+, &lv_font_montserrat_\d+, [^,]+, ([^)]+)\)", MUSIC):
            self.assertTrue(m.group(1).startswith("LV_SYMBOL_"), m.group(0))   # Montserrat only for glyphs


if __name__ == "__main__":
    unittest.main()
