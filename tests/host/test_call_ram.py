"""Calls keep their big buffers (21 Dec 7:05 PM: after a call PSRAM's largest block was 288 KB and a camera clip had
no room to play): taken once, reused, never freed per call; the call's memory line says what it left."""
import pathlib
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
rd = lambda n: (FW / n).read_text()


class CallRam(unittest.TestCase):
    def test_kept_between_calls(self):
        live, rtc = rd("live.c"), rd("live_rtc.c")
        for gone in ("heap_caps_free(sdp);", "heap_caps_free(s_early.buf);", "heap_caps_free(s_ring.buf);"):
            self.assertNotIn(gone, live)
        for gone in ("heap_caps_free(s_mic.buf);", "heap_caps_free(s_pcm)", "heap_caps_free(s_offer)"):
            self.assertNotIn(gone, rtc)
        self.assertIn("if (!early_keep) early_keep = heap_caps_malloc(LIVE_EARLY_CAP * sizeof(int16_t), MALLOC_CAP_SPIRAM);", live)
        self.assertIn("if (!mic_buf) mic_buf = heap_caps_malloc(", rtc)

    def test_memory_line_has_the_largest_block(self):
        self.assertIn("live mem: psram low %u largest after %u; ", rd("live.c"))   # first: the log keeps 112 characters


if __name__ == "__main__":
    unittest.main()
