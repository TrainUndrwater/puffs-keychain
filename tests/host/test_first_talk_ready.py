"""31 Dec: a boot's first talk made the connection's certificate at a talk's priority, 400 to 700 ms, and the bar stood still for it.
Now it's made once a boot as a chore; a talk that comes meanwhile waits for it, as both would write the same one."""
import re
import unittest

import lvgl_host as H

RTC = (H.FW / "live_rtc.c").read_text()


class FirstTalkReady(unittest.TestCase):
    def test_once_as_a_chore_below_what_is_drawn(self):
        tick = H.func(RTC, "void live_rtc_ready_tick(void)")
        self.assertIn("if (atomic_load(&s_cert) || !chore_begin()) return;", tick)
        self.assertRegex(tick, r'xTaskCreateWithCaps\(cert_task, "livecert", \d+, NULL, 2, NULL, MALLOC_CAP_SPIRAM\)')
        self.assertEqual(tick.count("chore_end();"), 1)                 # no task: the turn goes back
        self.assertEqual((H.FW / "main.c").read_text().count("live_rtc_ready_tick();"), 1)
        task = H.func(RTC, "static void cert_task(void *arg)")
        self.assertLess(task.index("esp_peer_pre_generate_cert()"), task.index("atomic_store(&s_cert, 2)"))
        self.assertIn("chore_end();", task)

    def test_a_talk_waits_for_one_being_made(self):
        o = H.func(RTC, "bool live_rtc_open(const live_rtc_events_t *ev)")
        self.assertLess(o.index("atomic_load(&s_cert) == 1"), o.index("esp_peer_open("))
        self.assertLess(o.index("atomic_store(&s_cert, 2)"), o.index("esp_peer_open("))
        most = int(re.search(r"s_cert\) == 1 && w < (\d+)", o)[1])
        self.assertLessEqual(most, 3000)


if __name__ == "__main__":
    unittest.main()
