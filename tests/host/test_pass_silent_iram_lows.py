"""A screen pass buzzed and clicked once a round (its strokes landed as taps on camera alert rows; the
click turned the amplifier on), and the once-a-boot internal-RAM trip came long after the dip it reported."""
import pathlib, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class PassSilent(unittest.TestCase):
    def test_haptic_task_plays_nothing_during_a_pass(self):
        h = (FW / "haptic.c").read_text()
        self.assertIn('#include "screen_pass.h"', h)
        i = h.index("xQueueReceive(s_q, &id, portMAX_DELAY)")
        guard = h.index("if (s_strength > 0 && (!screen_pass_running() || id == REMEASURE_SLOT)) {", i)
        self.assertLess(guard, h.index("play(p);", i))   # buzz and click (amp) both inside play()


class IramNewLows(unittest.TestCase):
    def test_each_new_low_is_named(self):
        c = (FW / "iram_trip.c").read_text()
        self.assertIn("#define IRAM_NEWLOW_KB 16", c)
        self.assertIn("if (low >= IRAM_NEWLOW_KB * 1024 || low + 1024 > s_low_said) return;", c)
        i = c.index("void iram_trip_poll(void)")
        self.assertIn("new_low(low);", c[i:i + 200])
        fmt = 'iram low+ %u B (now %uK blk %uK): live%d draw%d clip%d pal %s talk%d mic%d amp%d jpeg%u rd%u'
        self.assertIn(fmt, c)
        worst = fmt.replace("%u", "99999").replace("%d", "1").replace("%s", "freed")
        self.assertLess(len(worst), 112)   # the use log's line
