"""Owner, 17 Dec: turn by turn only, and "If nothing is on anymore, then get rid of the always on dot".
Always-on listening is gone: by default nothing opens the mic without a press, a tap or BOOT, and
Settings has no Always on row."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware"
rd = lambda f: (FW / f).read_text()


def kdefault(name):
    k = rd("main/Kconfig.projbuild")
    m = re.search(rf"config {name}\n(?:.*\n)*?\s+default (\w+)", k)
    return m.group(1)


class NoAlwaysOn(unittest.TestCase):
    def test_off_by_default(self):
        self.assertEqual(kdefault("PUFFS_ALWAYS_ON"), "n")
        self.assertEqual(kdefault("PUFFS_WAKE_WORD"), "n")   # no listening for a word either
        for f in ("sdkconfig.defaults", "sdkconfig.defaults.esp32s3"):
            p = FW / f
            if p.exists():
                self.assertNotIn("CONFIG_PUFFS_ALWAYS_ON=y", p.read_text())

    def test_nothing_turns_it_on(self):
        a = rd("main/audio.c")
        self.assertIn("void audio_set_ambient(bool on) { atomic_store(&s_ambient_enabled, AMBIENT_BUILT && on); mic_poke(); }", a)
        self.assertIn('if (nvs_erase_key(n, "rec") == ESP_OK)', a)   # an old saved "on" is cleared

    def test_no_settings_row(self):
        n = rd("main/nav.c")
        i = n.index('r = m_row(pg, LV_SYMBOL_AUDIO, "Always on"')
        self.assertIn("#ifdef CONFIG_PUFFS_ALWAYS_ON", n[i - 200:i])


if __name__ == "__main__":
    unittest.main()
