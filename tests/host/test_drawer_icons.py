"""Apps drawer, 19 Dec (owner, 7:41 AM "Let's try the watchOS variant"; mockup comments 7:39-7:43 AM):
round watchOS-style icons from tools/make_drawer_icons.py, Pals = the PuffsBar Monster, Haptics teal,
no LAB tag, grabber 4 px lower, Silent pill 12 px higher and orange while on. Presence checks only."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
ICONS = {"chat": "app_icons.c", "settings": "app_icons.c", "pals": "app_icons.c",
         "haptics": "icon_haptics.c", "music": "icon_music.c", "cameras": "icon_cameras.c"}
S = 100   # the drawer's icons: last night's again (owner, 21 Dec 2:14 PM; 92 and 76 for a few hours that day). Haptics left the drawer: its 100 px array stays as it was
SIZE = {n: (100 if n == "haptics" else S) for n in ICONS}


def pixels(name):
    s = (FW / ICONS[name]).read_text()
    body = re.search(r"static const uint8_t icon_%s_px\[\] = \{(.*?)\n\};" % name, s, re.S).group(1)
    return bytes(int(x) for x in re.findall(r"\d+", body))


class DrawerIcons(unittest.TestCase):
    def test_sources_and_generator(self):
        self.assertTrue((ROOT / "tools" / "make_drawer_icons.py").exists())
        for n in ICONS:
            self.assertTrue((ROOT / "tools" / "drawer-icons" / f"{n}.png").exists(), n)

    def test_icons_are_round(self):   # corners clear, centre solid: the watchOS circle, not the squircle
        for n in ICONS:
            b, z = pixels(n), SIZE[n]
            self.assertEqual(len(b), z * z * 3, n)
            a = b[z * z * 2:]
            self.assertEqual(a[12 * z + 12], 0, n)      # near the corner: outside the circle
            self.assertEqual(a[z // 2 * z + z // 2], 255, n)

    def test_drawn_at_100(self):   # the headers say what the arrays hold; the generator writes both
        for n in ("chat", "settings", "pals", "music", "cameras"):
            self.assertIn(f"icon_{n} = {{ .header = {{ .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, "
                          f".w = 100, .h = 100, .stride = 200 }}, .data_size = 30000,", (FW / ICONS[n]).read_text())
        self.assertIn("S = 100", (ROOT / "tools" / "make_drawer_icons.py").read_text())
        self.assertIn("#define APP_ICON 100", (FW / "nav.c").read_text())

    def test_haptics_is_teal(self):   # not purple next to the Monster
        b = pixels("haptics")
        px = b[2 * (50 * 100 + 8)] | (b[2 * (50 * 100 + 8) + 1] << 8)
        r, g, bl = (px >> 11) << 3, ((px >> 5) & 63) << 2, (px & 31) << 3
        self.assertGreater(g, r + 60, (r, g, bl))

    def test_drawer_tweaks(self):
        nav = (FW / "nav.c").read_text()
        self.assertNotIn('"LAB"', nav)
        self.assertIn("page_at(s_incog_pill, 233, APPS_PILL_TOP + APPS_PILL_H / 2);", nav)
        self.assertIn("#define APPS_ROW(r)  (APPS_ICON_TOP + APP_ICON / 2 - APPS_GRID_Y + (r) * 166)", nav)
        self.assertIn("lv_color_hex(on ? 0xFF9F0A : 0x2C2C2E)", nav)

    def test_tap_opens_at_once(self):   # 7:49 AM: no 140 ms wait between the tap and the slide
        nav = (FW / "nav.c").read_text()
        body = nav[nav.index("static void tile_cb(lv_event_t *e)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("tile_open((int)(intptr_t)lv_event_get_user_data(e));", body)
        self.assertNotIn("lv_timer_create", body)


    def test_settings_order(self):   # 21 Dec 12:53 PM: Display, AI, Sound & voice, Haptics | General
        nav = (FW / "nav.c").read_text()
        home = nav[nav.index("lv_obj_t *pg = s_mpage[MP_HOME] = m_page();"):nav.index("pg = s_mpage[MP_GENERAL] = m_page();")]
        i = [home.index(n) for n in ('"Display", MP_LOOK', '"AI", MP_AI', '"Sound & voice", MP_SOUND', '"Haptics"', '"General", MP_GENERAL')]
        self.assertEqual(i, sorted(i))

    def test_voice_page_and_no_chat_switch(self):   # 7:50-7:51 AM: Voice is its own page like Chime; no Replies in chat
        nav = (FW / "nav.c").read_text()
        self.assertIn("MP_VOICE, MP_COUNT };", nav)
        self.assertIn("lv_obj_t *vp = s_mpage[MP_VOICE] = m_page();", nav)
        self.assertIn('m_title(vp, "Voice", true);', nav)
        self.assertNotIn("s_voices_open", nav)
        self.assertNotIn('"Replies in chat"', nav)
        self.assertIn("static inline bool voices_chat_replies(void) { return true; }", (FW / "voices.h").read_text())


class DrawerClearsStatusBar(unittest.TestCase):
    """19 Dec 8:31 AM owner photo: the status strip sat on top of the drawer's grabber and the
    Silent pill. Nothing in the drawer may start above the strip's bottom edge, and the grabber,
    pill and first icon row stay equal gaps apart."""
    def test_below_status_strip(self):
        import re
        nav = (FW / "nav.c").read_text()
        bottom = int(re.search(r"#define UI_STATUS_BOTTOM (\d+)", (FW / "ui_status.h").read_text()).group(1))
        d = {k: v for k, v in re.findall(r"#define (APPS_\w+)\s+(\([^\n]*?\)|\d+)(?:\s|$)", nav)}
        env = {"UI_STATUS_BOTTOM": bottom}
        def val(name):
            if name not in env:
                expr = re.sub(r"[A-Z_]{4,}", lambda m: str(val(m.group(0))), d[name])
                env[name] = eval(expr)
            return env[name]
        grab, pill, icon = val("APPS_GRAB_TOP"), val("APPS_PILL_TOP"), val("APPS_ICON_TOP")
        self.assertGreaterEqual(grab, bottom)        # grabber below the strip
        self.assertGreaterEqual(pill, bottom)        # pill below the strip
        self.assertGreaterEqual(icon, bottom)
        g1 = pill - (grab + val("APPS_GRAB_H"))
        g2 = icon - (pill + val("APPS_PILL_H"))
        self.assertEqual(icon, 146)   # first row at y 146, 18 px under the pill: last night's (owner, 21 Dec 2:14 PM)
        self.assertGreater(g1, 0)     # (where they really land: test_drawer_layout.py)
        self.assertGreater(g2, 0)
        # scrolled anywhere, the page stops 8 px under the bar: it can never slide behind it
        self.assertEqual(val("APPS_CLIP") - (grab + val("APPS_GRAB_H")), 8)
        self.assertGreaterEqual(pill, val("APPS_CLIP"))
        self.assertIn("lv_obj_set_size(s_apps_grid, 466, 466 - APPS_CLIP);", nav)
        self.assertIn("lv_obj_set_pos(s_apps_grid, 0, APPS_CLIP);", nav)
        self.assertIn("lv_obj_scroll_to_y(s_apps_grid, 0, LV_ANIM_OFF);   // always from its top", nav)
        # and the code places them from these numbers, not hard-coded y's
        self.assertIn("page_at(s_incog_pill, 233, APPS_PILL_TOP + APPS_PILL_H / 2);", nav)
        self.assertIn("box(s_apps_grid, 220, APPS_PILL_H,", nav)
        dh = (FW / "ui_drag.h").read_text()          # the shared bar sits in the room kept for it
        self.assertEqual(int(re.search(r"#define UI_SHEET_GRAB_Y +(\d+)", dh).group(1)), grab)
        self.assertEqual(int(re.search(r"#define UI_SHEET_GRAB_H +(\d+)", dh).group(1)), val("APPS_GRAB_H"))


class SonosTile(unittest.TestCase):
    """19 Dec 11:42 AM: the drawer's Music tile is named Sonos and shows the Sonos logo on a black tile
    (mockup firmware/mockups/sonos-icon/, option D)."""
    def test_label_is_sonos(self):
        nav = (FW / "nav.c").read_text()
        self.assertIn('&icon_music, "Sonos");', nav)
        self.assertNotIn('&icon_music, "Music")', nav)

    def test_icon_is_dark_with_white_logo(self):
        b = pixels("music")
        def rgb(x, y):
            px = b[2 * (y * S + x)] | (b[2 * (y * S + x) + 1] << 8)
            return (px >> 11) << 3, ((px >> 5) & 63) << 2, (px & 31) << 3
        self.assertLess(max(rgb(50, 85)), 60)                      # black tile below the wordmark
        self.assertGreater(max(max(rgb(x, 50)) for x in range(20, 80)), 200)   # white letters across the middle


class TileOpensOnce(unittest.TestCase):
    def test_a_double_tap_opens_once(self):
        nav = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "nav.c").read_text()
        cb = nav[nav.index("static void tile_cb(lv_event_t *e)"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("if (now - last_us < TILE_TAP_GAP_US) return;", cb)
        self.assertNotIn("lv_timer_create", cb)


if __name__ == "__main__":
    unittest.main()
