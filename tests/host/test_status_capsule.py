"""iOS redesign 18 (owner approved 12 Dec, 10:12 PM): problems on home show as one dark capsule
with an icon, a short title and one grey line (was small grey text over the pal), and the battery
% turns red with a low-battery glyph under 12% on battery, the drawer's rule."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
AVATAR = (FW / "avatar.c").read_text()


def body(src, start, n=1600):
    return src[src.index(start):][:n]


class Split(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "st.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "status_text.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def split(self, text):
        t, s = ctypes.create_string_buffer(96), ctypes.create_string_buffer(128)
        self.lib.avatar_status_split(text.encode(), t, ctypes.c_size_t(96), s, ctypes.c_size_t(128))
        return t.value.decode(), s.value.decode()

    def test_the_messages_home_shows(self):
        # talk.c's failures and main.c's own lines, as the capsule shows them
        self.assertEqual(self.split("Not on Wi-Fi. Try again in a moment."), ("Not on Wi-Fi", "Try again in a moment"))
        self.assertEqual(self.split("Couldn't reach your Mac. Try again."), ("Couldn't reach your Mac", "Try again"))
        self.assertEqual(self.split("Battery low: Hey Puff is off"), ("Battery low", "Hey Puff is off"))
        self.assertEqual(self.split("Couldn't save\nthe recording"), ("Couldn't save", "The recording"))   # sentence case
        self.assertEqual(self.split("microSD card is full"), ("microSD card is full", ""))                # the name keeps its case
        self.assertEqual(self.split("No microSD card.\nInsert a FAT32 card and restart."),
                         ("No microSD card", "Insert a FAT32 card and restart"))
        self.assertEqual(self.split("Your Mac didn't accept the keychain. Check the token."),
                         ("Your Mac didn't accept the keychain", "Check the token"))

    def test_a_long_line_is_cut_safely(self):
        t, s = self.split("x" * 300 + ". " + "y" * 300)
        self.assertEqual(len(t), 95)
        self.assertEqual(len(s), 127)


class Capsule(unittest.TestCase):
    def test_capsule(self):
        b = AVATAR[AVATAR.index("    s_status = lv_obj_create(s_scr);"):][:2200]
        self.assertIn("lv_obj_set_style_radius(s_status, CAPSULE_H / 2, 0);", b)   # fully rounded
        self.assertIn("lv_obj_set_style_bg_opa(s_status, 240, 0);", b)             # 94%, no blur
        self.assertIn("s_status_title = label(col, &inter_semibold_22, 0xFFFFFF);", b)
        self.assertIn("s_status_sub = label(col, &inter_semibold_16, 0x98989F);", b)
        self.assertIn("#define CAPSULE_H 60", AVATAR)
        self.assertNotIn("lv_anim", b)                                              # nothing blinking

    def test_set_status_fills_it(self):
        b = body(AVATAR, "void avatar_set_status(const char *text)\n{")
        self.assertIn("avatar_status_split(text, title, sizeof(title), sub, sizeof(sub));", b)
        self.assertIn("hide(s_status, true);", b)   # NULL still hides it

    def test_low_battery_red(self):
        b = body(AVATAR, "void avatar_set_battery(int percent, bool charging)")
        self.assertIn("bool low = percent < STATUS_LOW_PCT && !charging;", b)
        self.assertIn("lv_color_hex(low ? STATUS_RED : STATUS_GREY)", b)
        self.assertIn("#define STATUS_LOW_PCT   12", AVATAR)
        self.assertIn("#define STATUS_RED       0xFF453A", AVATAR)
        self.assertNotIn("s_sb_pct", (FW / "nav.c").read_text())   # (the drawer's hidden battery row is gone, 28 Dec)


if __name__ == "__main__":
    unittest.main()
