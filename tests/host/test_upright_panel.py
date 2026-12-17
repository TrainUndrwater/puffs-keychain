"""16 Dec: the panel stays upright (MADCTL MV left the frame's last strip stale for a week and a half),
and accelerometer auto-rotate stays off (its first build held the display lock in the motion task
and restarted the keychain four times, 2:17-2:19 PM)."""
import pathlib
import re
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware"
KCONFIG = (FW / "main" / "Kconfig.projbuild").read_text()


def default_of(name):
    i = KCONFIG.index(f"config {name}\n")
    m = re.search(r"\n\s+default (\S+)", KCONFIG[i:i + 600])
    return m.group(1)


class UprightPanel(unittest.TestCase):
    def test_rotation_choice_is_upright(self):
        i = KCONFIG.index("choice PUFFS_ROTATION_CHOICE")
        self.assertIn("default PUFFS_ROTATION_0", KCONFIG[i:i + 200])

    def test_no_build_config_turns_the_panel(self):
        for cfg in (FW / "config").glob("*.cfg"):
            if cfg.name in ("rot90.cfg",):   # kept for reference, never in a shipped build
                continue
            text = cfg.read_text()
            self.assertNotIn("\nCONFIG_PUFFS_ROTATION_90=y", "\n" + text, cfg.name)
            self.assertNotIn("\nCONFIG_PUFFS_ROTATION_270=y", "\n" + text, cfg.name)


class StaleBuildFolderStops(unittest.TestCase):
    """16 Dec 6 PM: a build folder with an old sdkconfig (ROTATION_90) brought the band back."""
    def test_error_guard(self):
        b = (FW / "main" / "board.c").read_text()
        self.assertIn("#if CONFIG_PUFFS_ROTATION != 0 && !defined(CONFIG_PUFFS_ALLOW_PANEL_TURN)\n#error", b)


class SwapInTheTurn(unittest.TestCase):
    """16 Dec: the turned copy sets the panel's byte order; the adapter's separate swap pass is skipped."""
    def test_swap_folded_into_turn(self):
        f = (FW / "main" / "flushwatch.c").read_text()
        self.assertIn("dst[c] = __builtin_bswap16(s[c * w])", f)
        self.assertIn("void __wrap_lv_draw_sw_rgb565_swap(", f)
        self.assertIn('"-Wl,--wrap=lv_draw_sw_rgb565_swap"', (FW / "main" / "CMakeLists.txt").read_text())


class NothingTurned(unittest.TestCase):
    """Owner, 16 Dec 7:31 PM ("do it"): the picture in the panel's own direction, USB on the side;
    turning every frame cost about half of it."""
    def test_default_unturned(self):
        self.assertEqual(default_of("PUFFS_ROTATE_START"), "0")

    def test_build_check_wants_it(self):
        c = (FW.parent / "tools" / "check_build_config.py").read_text()
        self.assertIn('"CONFIG_PUFFS_ROTATE_START": ("0"', c)


class AutoRotateOff(unittest.TestCase):
    def test_default_off(self):
        self.assertEqual(default_of("PUFFS_AUTO_ROTATE"), "n")

    def test_no_config_turns_it_on(self):
        for cfg in (FW / "config").glob("*.cfg"):
            self.assertNotIn("CONFIG_PUFFS_AUTO_ROTATE=y", cfg.read_text(), cfg.name)
        self.assertNotIn("CONFIG_PUFFS_AUTO_ROTATE=y", (FW / "sdkconfig.defaults").read_text())


if __name__ == "__main__":
    unittest.main()
