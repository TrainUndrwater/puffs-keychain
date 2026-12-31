"""26 Dec 20:28: a 9 ms detent took 210 ms, ten 20 ms I2C timeouts in a row (ESP_ERR_INVALID_STATE, lines high).
One timeout now ends the buzz: no more transfers, one stop write, the rest skipped, one short line. And the haptic
bus is made on core 1 (its interrupt there, with the haptic task). Plus the ring hold's two log lines (Music)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, sig):
    s = src[src.index(sig):]
    return s[:s.index("\n}\n")]


class BuzzGuard(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.h = (FW / "haptic.c").read_text()

    def test_a_timeout_stops_further_transfers(self):
        note = body(self.h, "static void i2c_note(")
        self.assertIn("if (s_i2c_last_kind == 't' && s_guard && !s_i2c_dead) { s_i2c_dead = true; s_dead_reg = reg; }", note)
        self.assertIn("if (s_guard && s_i2c_dead) return ESP_ERR_TIMEOUT;", body(self.h, "static esp_err_t wr(uint8_t reg, uint8_t val)\n{"))
        self.assertIn("if (s_guard && s_i2c_dead) return 0;", body(self.h, "static uint8_t rd(uint8_t reg)\n{"))

    def test_one_stop_write_then_recovery_only_if_it_failed(self):
        g = body(self.h, "static bool buzz_guard_end(")
        self.assertEqual(g.count("i2c_master_transmit("), 1)
        self.assertIn("DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN", g)
        self.assertNotIn("for (", g)
        self.assertIn('use_log("buzz dropped: %.15s, I2C timeout on 0x%02x at %d ms; stop %s%s"', g)
        # 27 Dec 20:03: a stop that failed means a stuck bus: recovered (hb_recover), then stopped again
        self.assertIn("rec = bus_recover_after_timeout(&e);", g)

    def test_both_players_end_on_it(self):
        for sig, loop in (("static void play_seq(", "if (s_i2c_dead) { done = i; break; }"),
                          ("static void play_events(", "if (s_i2c_dead) { done = k; break; }")):
            b = body(self.h, sig)
            self.assertIn("buzz_guard_on();", b)
            self.assertIn(loop, b)
            end = b.index("if (buzz_guard_end(")
            self.assertLess(b.index("drive_off();"), end)
            self.assertIn("return;", b[end:end + 300])
            self.assertIn("s_guard = false;", b)
        ps = body(self.h, "static void play_seq(")
        # the NACK-only bus reset comes after the timeout check, so a timeout never reaches it
        self.assertLess(ps.index("if (buzz_guard_end(name))"), ps.index("i2c_master_bus_reset(s_bus)"))

    def test_left_state_put_back_next_time(self):
        pb = body(self.h, "static void buzz_put_back(")
        for need in ("if (s_smooth_on) smooth(false);", "wr(DA_TOP_CFG1, cfg_base());", "set_per(s_res_per);"):
            self.assertIn(need, pb)

    def test_bus_made_on_core_1(self):
        s = body(self.h, "esp_err_t haptic_start(void)")
        self.assertIn("if (xPortGetCoreID() == 1) return haptic_start_here();", s)
        # internal stack (NVS reads), pinned to core 1, waited for
        self.assertIn('xTaskCreatePinnedToCore(haptic_boot_task, "haptic_boot", 6144, &b, 5, NULL, 1)', s)
        self.assertIn("while (!b.done) vTaskDelay(pdMS_TO_TICKS(2));", s)
        self.assertIn("static esp_err_t haptic_start_here(void)", self.h)
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(haptic_task, "haptic", 10240, NULL, 11, &s_task, 1, MALLOC_CAP_SPIRAM)', self.h)

    def test_detent_is_motor_only(self):
        # the ring's and sliders' 1 % clicks ask for no sound, so they never wait for the speaker's amplifier
        m = (FW / "music.c").read_text()
        self.assertIn('haptic_click("detent", false)', m)

    def test_ring_hold_logged_once_each_end(self):
        m = (FW / "music.c").read_text()
        self.assertEqual(m.count('use_log("ring hold: from %d", v_begin);'), 1)
        self.assertEqual(m.count('use_log("ring hold: %d -> %d, %s (%d on the way), from %d,%d, %d speakers%s", v_begin, v_now, n_sent || v_now != v_begin ? "sent" : "no change",'), 1)
        start = m.index('use_log("ring hold: from %d"')
        self.assertIn("mode = D_RING;", m[start - 300:start])


if __name__ == "__main__":
    unittest.main()
