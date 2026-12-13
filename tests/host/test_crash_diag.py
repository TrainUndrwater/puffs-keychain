"""Crashes on battery, 13 Dec 1:28 and 1:33 PM: the reason sat in events.log, readable only over
Wi-Fi. Now its tail goes to serial at boot, and the battery is kept in it while the pal speaks."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, head):
    t = src[src.index(head):]
    return t[:t.index("\n}\n")]


class CrashDiag(unittest.TestCase):
    def test_tail_at_boot_before_the_reset_reason(self):
        m = (FW / "main.c").read_text()
        self.assertIn("storage_events_tail(20);", m)
        self.assertLess(m.index("storage_events_tail(20);"), m.index('storage_event("boot: reset reason'))
        b = body((FW / "storage.c").read_text(), "void storage_events_tail(int n)")
        self.assertIn('fopen(STORAGE_ROOT "/puffs/events.log", "r")', b)
        self.assertIn("size - 16384", b)   # the tail only: the file runs to 256 KB
        self.assertIn('ESP_LOGI("event", "earlier: %s"', b)

    def test_battery_while_speaking_on_battery(self):
        m = (FW / "main.c").read_text()
        i = m.index("static int64_t batt_at;")
        blk = m[i:i + 600]
        self.assertIn("talk == TALK_SPEAKING && now_ms - batt_at >= 10000", blk)
        self.assertIn("if (!bp.usb) storage_event(\"speaking on battery: %d mV\", bp.battery_mv);", blk)
