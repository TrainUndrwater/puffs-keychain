"""23 Dec 12:05 PM restart loop: the main loop waited on the SD card behind the face player and the freeze check
restarted Puffs every 30 s. The card's log lines (storage_event, storage_append: battery.log) are queued and written
by a task of their own; restarts, power off and deep sleep drain the queue first; and the main loop itself names no
direct card call (fopen/opendir/readdir/stat/unlink/rename, storage_count_inbox)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


class LogLinesQueued(unittest.TestCase):
    def test_event_and_append_queue(self):
        s = (FW / "storage.c").read_text()
        ev = body(s, "void storage_event(const char *fmt, ...)\n{")
        self.assertIn('queue_append("events.log", out)', ev)
        self.assertNotIn("fopen(", ev)
        ap = body(s, "void storage_append(const char *name, const char *text)\n{")
        self.assertIn("queue_append(name, text)", ap)
        self.assertNotIn("fopen(", ap)
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(writer_task, "sdlog"', s)
        self.assertIn("xMessageBufferSend(s_wq, m, a + 1 + b, 0)", s)   # never waits for room

    def test_drained_before_restart_power_off_and_sleep(self):
        m = (FW / "main.c").read_text()
        for end in ("esp_restart();   // a software restart: no chime or buzz", "power_off();", "pwrsleep_now();"):
            i = m.index(end)
            self.assertIn("storage_drain(2000);", m[i - 300:i], end)
        o = (FW / "ota.c").read_text()
        i = o.rindex("esp_restart();")
        self.assertIn("storage_drain(2000);", o[i - 100:i])


class PlayerLetsOthersIn(unittest.TestCase):
    def test_yield_between_frames(self):
        s = (FW / "sprites.c").read_text()
        i = s.index("        n_loop_read++;\n")
        self.assertIn("vTaskDelay(1);   // 1 ms between frames", s[i:i + 200])


class MainLoopNamesNoCardCall(unittest.TestCase):
    def test(self):
        m = (FW / "main.c").read_text()
        start = m.index("void app_main(void)")
        loop = m[m.index("for (;;) {", start):]
        direct = re.findall(r"\b(fopen|opendir|readdir|unlink|rename|storage_count_inbox)\s*\(", loop)
        self.assertEqual(direct, [], "a direct card call in app_main's loop: give it a task of its own (23 Dec)")


if __name__ == "__main__":
    unittest.main()
