"""a first call's offer took 590-980 ms, the next 150-235. The offer step is logged split (press to task,
open, offer) with the CPU speed and the radio's power save at the press, so first calls can be compared."""
import pathlib, unittest
FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class OfferSplit(unittest.TestCase):
    def test_logged(self):
        s = (FW / "live.c").read_text()
        self.assertIn('use_log_keep("live offer: task %d open %d offer %d ms; cpu %d MHz, power save was %d', s)
        i = s.index("static void run_call(char *sdp)\n")
        body = s[i:s.index("\n}\n", i)]
        self.assertIn("live_rtc_open(&ev)", s[s.index("static bool run_link("):i])   # the opening is in run_link, after them
        self.assertLess(body.index("esp_wifi_get_ps(&ps);"), body.index("esp_wifi_set_ps(WIFI_PS_NONE);"))
        self.assertLess(body.index("esp_wifi_set_ps(WIFI_PS_NONE);"), body.index("run_link(sdp, began)"))
