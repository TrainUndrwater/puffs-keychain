"""The new cell (16 Dec 10:45 PM): YTKavq 102535, 800 mAh, 425 mA max charge. Charge at 400 mA (0.5C),
never above the cell's 425 mA; still to 4.1 V (owner, 9 Dec: no 100% charge)."""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware"


class BatteryCharge(unittest.TestCase):
    def test_400ma_to_4v1(self):
        p = (FW / "main" / "power.cpp").read_text()
        self.assertIn("s_pmu.setChargerConstantCurr(XPOWERS_AXP2101_CHG_CUR_400MA);", p)
        self.assertEqual(len(re.findall(r"setChargerConstantCurr\(", p)), 1)
        self.assertIn("s_pmu.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V1);", p)
        self.assertIn("XPOWERS_AXP2101_CHG_ITERM_25MA", p)

    def test_400ma_is_register_0x0a_and_under_the_cell_max(self):
        h = (FW / "components" / "XPowersLib" / "src" / "XPowersParams.hpp").read_text()
        i = h.index("XPOWERS_AXP2101_CHG_CUR_0MA,")
        names = re.findall(r"XPOWERS_AXP2101_CHG_CUR_(\d+)MA", h[i:i + 800])
        # 0, then 100 = 4, counting up by one
        val = {int(n): (0 if n == "0" else 4 + k) for k, n in enumerate(names[1:])}
        self.assertEqual(val[400], 0x0A)
        self.assertLess(400, 425)
