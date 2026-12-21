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
            b = pixels(n)
            self.assertEqual(len(b), 30000, n)
            a = b[20000:]
            self.assertEqual(a[12 * 100 + 12], 0, n)      # (12, 12) is outside a 50 px radius circle
            self.assertEqual(a[50 * 100 + 50], 255, n)

    def test_haptics_is_teal(self):   # not purple next to the Monster
        b = pixels("haptics")
        px = b[2 * (50 * 100 + 8)] | (b[2 * (50 * 100 + 8) + 1] << 8)
        r, g, bl = (px >> 11) << 3, ((px >> 5) & 63) << 2, (px & 31) << 3
        self.assertGreater(g, r + 60, (r, g, bl))

    def test_drawer_tweaks(self):
        nav = (FW / "nav.c").read_text()
        self.assertNotIn('"LAB"', nav)
        self.assertIn("page_at(s_incog_pill, 233, APPS_PILL_TOP + APPS_PILL_H / 2);", nav)
        self.assertIn("#define APPS_ROW(r)  (APPS_ICON_TOP + 50 - APPS_GRID_Y", nav)
        self.assertIn("lv_color_hex(on ? 0xFF9F0A : 0x2C2C2E)", nav)

    def test_tap_opens_at_once(self):   # 7:49 AM: no 140 ms wait between the tap and the slide
        nav = (FW / "nav.c").read_text()
        body = nav[nav.index("static void tile_cb(lv_event_t *e)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("tile_open((int)(intptr_t)lv_event_get_user_data(e));", body)
        self.assertNotIn("lv_timer_create", body)


    def test_settings_order(self):   # 7:50 AM: Appearance, Sound & voice | Connectivity, Battery, Device
        nav = (FW / "nav.c").read_text()
        i = [nav.index(f'"{n}", MP_') for n in ("Appearance", "Sound & voice", "Connectivity", "Battery", "Device")]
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
        self.assertEqual(g1, g2)   # (where they really land: test_drawer_layout.py)
        self.assertGreater(g1, 0)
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
            px = b[2 * (y * 100 + x)] | (b[2 * (y * 100 + x) + 1] << 8)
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
