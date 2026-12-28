"""28 Dec: after the boot-lean commits many things are made at first use, not at boot. Every tick, timer, remote
"show" command or compare that can run before that first build must cope with the object missing (NULL). First boot of
1dab3291 panicked because s_panel (no panel) == s_settings (not built yet): both NULL. This pins the guards per object."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
NAV = (FW / "nav.c").read_text()
VC = (FW / "voicechat.c").read_text()
HW = (FW / "home_watch.c").read_text()


def func(src, head):
    i = re.search(re.escape(head) + r"[^\n;]*\n\{", src).start()
    return src[i:src.index("\n}\n", i)]


def lines_with(src, pattern):
    for m in re.finditer(pattern, src):
        yield src[src.rfind("\n", 0, m.start()) + 1: src.find("\n", m.end())]


class NoPanelIsNotALazyPanel(unittest.TestCase):
    def test_panel_compares_need_it_built(self):
        # s_panel / s_pd.panel are NULL with nothing open: a lazy panel not made yet is NULL too
        for obj in ("s_settings", "s_pals", "s_music", "s_gallery", "s_cams", "s_notes"):
            for line in lines_with(NAV, r"(s_panel|s_pd\.panel|under)\s*==\s*" + obj + r"\b"):
                self.assertIn(obj + " &&", line, line.strip())

    def test_remote_pal_commands_need_faces_built(self):
        # /api/show "palnext" etc. with nothing open and Faces never opened: s_pal_row is NULL
        self.assertIn("ok = s_pals && s_panel == s_pals;", NAV)

    def test_faces_helpers_guarded(self):
        self.assertIn("if (!s_pals || !s_pal_row) return false;", NAV)
        self.assertEqual(NAV.count("if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();"), 3)
        self.assertIn("if (!s_pal_live_on) return;", func(NAV, "static void pal_live_stop(void)"))
        self.assertIn("if (!s_pals) {", func(NAV, "static void open_pals(void)"))


class SettingsNotBuilt(unittest.TestCase):
    def test_tick(self):
        self.assertIn("if (s_settings && s_panel == s_settings) settings_tick();", NAV)


class VoiceStripNotBuilt(unittest.TestCase):
    def test_tick_does_not_need_it(self):
        self.assertNotIn("    build();", func(VC, "static void tick(lv_timer_t *tm)"))
        self.assertIn("if (s_chat_built || !s_sheet) return;", func(VC, "static void chat_build(void)"))

    def test_first_talk_builds_and_checks(self):
        for head in ("static void rec_begin(bool from_chat, int64_t now)", "void voicechat_rise(void)"):
            body = func(VC, head)
            self.assertLess(body.index("build();"), body.index("if (!s_built) return;"), head)

    def test_outside_users_guarded(self):
        self.assertIn("if (!o ||", func(VC, "static void hide(lv_obj_t *o, bool h)"))
        self.assertIn("if (!s_ov) return;", func(VC, "static void call_look(bool on)"))
        self.assertIn("if (s_send) hide(s_send, true);", VC)
        # overlay_off touches s_ov unguarded: only reached with a phase begun, i.e. after the strip was built
        for line in lines_with(VC, r"overlay_off\(\);"):
            self.assertRegex(line, r"s_phase|^\s*overlay_off\(\);$", line.strip())


class WatchFaceNotBuilt(unittest.TestCase):
    def test_tick_and_release(self):
        tick = func(HW, "void home_watch_tick(bool pal_busy)")
        self.assertIn("if (!s_face && !s_on) return;", tick)
        self.assertLess(tick.index("face_build();"), tick.index("if (!s_face) { bsp_display_unlock(); return; }"))
        self.assertIn("if (s_on && s_face) { layout(0, 0); premake_soon(); }", func(HW, "void home_watch_release(bool on)"))
        self.assertIn("if (on == s_shown) return;", func(HW, "static void face_show(bool on)"))   # set(false) unbuilt
        self.assertIn("bool ok = s_shown &&", func(HW, "bool home_watch_show(const char *what)"))


if __name__ == "__main__":
    unittest.main()
