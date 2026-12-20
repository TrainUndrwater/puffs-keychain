"""19 Dec 1:13 PM: a Wi-Fi flash failed "no room for the task" (internal RAM, largest block ~7 KB).
Big static buffers that need neither DMA nor an interrupt live in PSRAM (EXT_RAM_BSS_ATTR)."""
import pathlib
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class BigStaticsInPsram(unittest.TestCase):
    def test_each_one(self):
        want = {
            "haptic.c": ["EXT_RAM_BSS_ATTR static hl_seq_t seqs[WM_MAX];", "EXT_RAM_BSS_ATTR static hx_seg_t seg[HX_SEG_MAX];",
                         "EXT_RAM_BSS_ATTR static hl_seq_t s_lab[LAB_SLOTS];", "EXT_RAM_BSS_ATTR static hx_event_t s_hx_ev[HX_SLOTS][HX_EV_MAX];"],
            "home_watch.c": ["EXT_RAM_BSS_ATTR static watch_alert_t al[12];", "EXT_RAM_BSS_ATTR static hw_card_t deck[HW_MAX_CARDS];",
                             "EXT_RAM_BSS_ATTR static hw_card_t s_deck[HW_MAX_CARDS];"],
            "sync.c": ["EXT_RAM_BSS_ATTR static char s_seen[SEEN_N][33];"],
        }
        for f, lines in want.items():
            src = (FW / f).read_text()
            self.assertIn('#include "esp_attr.h"', src, f)
            for l in lines:
                self.assertIn(l, src, f)


if __name__ == "__main__":
    unittest.main()
