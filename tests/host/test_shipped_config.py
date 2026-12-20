"""The shipped settings live in a tracked file, and preflash proves a fresh build folder matches (18 Dec)."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]


class ShippedConfig(unittest.TestCase):
    def test_shipped_cfg_has_the_hand_set_values(self):
        c = (ROOT / "firmware" / "config" / "shipped.cfg").read_text()
        for line in ("CONFIG_PUFFS_MILESTONE_5=y", "CONFIG_PUFFS_LCD_BUF_LINES=48", "CONFIG_PUFFS_REST_BOTH=y",
                     "CONFIG_LWIP_TCP_SND_BUF_DEFAULT=32768", "CONFIG_LWIP_TCP_WND_DEFAULT=16384",
                     "CONFIG_SR_WN_WN10_HIMUSE=y"):
            self.assertIn(line + "\n", c)
        self.assertNotIn("PASSWORD", c.replace("Wi-Fi, token", ""))   # secrets stay in secrets.cfg

    def test_preflash_runs_the_regen_check(self):
        self.assertIn("python3 tools/check_regen.py", (ROOT / "tools" / "preflash.sh").read_text())
        r = (ROOT / "tools" / "check_regen.py").read_text()
        self.assertIn('parts = ["sdkconfig.defaults", "config/shipped.cfg"]', r)
        self.assertIn("differs (value not shown)", r)

    def test_music_compares_are_bounded(self):
        m = (ROOT / "firmware" / "main" / "music.c").read_text()
        self.assertIn('!strncmp(s_d->now.state, "playing", sizeof(s_d->now.state))', m)
        self.assertIn("strncmp(room, s_d->now.room, sizeof(s_d->now.room))", m)


class RegenKnowsBluetooth(unittest.TestCase):
    """19 Dec: a Bluetooth build (config/ble.cfg) failed preflash's regen check, which rebuilt it
    without ble.cfg. A build with CONFIG_PUFFS_BLE=y is regenerated with ble.cfg."""

    def test_ble_defaults(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("check_regen", ROOT / "tools" / "check_regen.py")
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        self.assertNotIn("ble.cfg", m.defaults(None))
        self.assertEqual(m.defaults(None, True), "sdkconfig.defaults;config/shipped.cfg;config/ble.cfg")
        self.assertIn('get("CONFIG_PUFFS_BLE") == "y"', (ROOT / "tools" / "check_regen.py").read_text())
