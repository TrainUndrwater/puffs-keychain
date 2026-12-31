"""The DA7280 kept its power through ESP resets and NACKed on 3 boots (GF, 17 Dec 1:11 PM): a general-call
reset joins the bus recovery between probe tries, and a shutdown handler leaves the chip idle before any
esp_restart."""
import pathlib
import unittest

SRC = (pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main" / "haptic.c").read_text()


class Unwedge(unittest.TestCase):
    def test_general_call_reset_between_tries(self):
        self.assertIn(".device_address = 0x00", SRC)
        self.assertIn("uint8_t rst = 0x06;", SRC)
        i = SRC.index("bus_recover(c[0].sda, c[0].scl);\n        bus_general_reset(")
        self.assertGreater(i, 0)

    def test_idle_before_restart(self):
        self.assertIn("esp_register_shutdown_handler(haptic_shutdown);", SRC)
        body = SRC[SRC.index("static void haptic_shutdown(void)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn("wr(DA_TOP_CTL1, DA_MODE_INACTIVE | DA_STANDBY_EN);", body)
        self.assertNotIn("BUS_UNLOCK", body)   # 28 Dec: a buzz still playing could start the motor again, or be cut mid-transfer


if __name__ == "__main__":
    unittest.main()
