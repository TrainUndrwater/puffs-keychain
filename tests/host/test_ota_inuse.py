"""26 Dec: an install offered while Puffs is in use is turned down with the reason (409 "in use: touched 40 s ago"),
which tools/puffs_ota.py prints before it stops, no retry. Music left open on a resting screen isn't in use: that's
the case ota-retry's rest_close_for_room closes for room once the pull has started (inside the pull, not an offer)."""
import ctypes
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
MIN = 60000


class OtaInUse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = Path(tempfile.mkdtemp()) / "inuse.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "ota_inuse_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.ota_in_use.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int64, ctypes.c_bool, ctypes.c_bool,
                                     ctypes.c_bool, ctypes.c_bool, ctypes.c_bool]
        cls.L.ota_in_use.restype = ctypes.c_char_p

    def why(self, idle=10 * MIN, awake=False, music=False, live=False, talk=False, clip=False):
        b = ctypes.create_string_buffer(48)
        r = self.L.ota_in_use(b, 48, idle, awake, music, live, talk, clip)
        return r.decode() if r else None

    def test_free(self):
        self.assertIsNone(self.why())
        self.assertIsNone(self.why(idle=2 * MIN))

    def test_touched(self):
        self.assertEqual(self.why(idle=40000), "in use: touched 40 s ago")
        self.assertEqual(self.why(idle=2 * MIN - 1, awake=True), "in use: touched 119 s ago")

    def test_call_talk_clip(self):
        self.assertEqual(self.why(live=True), "in use: a call")
        self.assertEqual(self.why(talk=True), "in use: talking or recording")
        self.assertEqual(self.why(clip=True), "in use: a camera clip playing")
        self.assertEqual(self.why(live=True, talk=True, idle=0), "in use: a call")   # the strongest reason first

    def test_music_open_on_an_awake_screen(self):
        self.assertEqual(self.why(music=True, awake=True), "in use: Music open")

    def test_music_left_open_resting_is_not_in_use(self):
        # the rest_close_for_room case (screen asleep, no touch 2 min, on the charger): the pull starts and may close it
        self.assertIsNone(self.why(music=True, awake=False, idle=2 * MIN))

    def test_wired_into_the_offer(self):
        o = (FW / "ota.c").read_text()
        off = o[o.index("void ota_offer("):o.index("void ota_poll(")]
        # (27 Dec: through ota_refuse, which asks ota_in_use unless the owner said push: test_ota_space.py)
        g = off.index("ota_refuse(busy, sizeof(busy), push, app_idle_ms(), app_screen_awake(), app && !strcmp(app, \"Music\"), live_busy(),")
        self.assertIn("talk_busy(), camplay_busy(), audio_note_active()))", off)
        self.assertIn('else if (idle_ms >= 0 && idle_ms < OTA_FINGER_MS) snprintf(buf, n, "in use: a finger down");',
                      (FW / "ota_space_logic.c").read_text())   # (27 Dec 5:06 PM: no 2-minute touch wait any more)
        self.assertIn("report_code(\"refused\", busy, 0, OTA_INUSE_CODE);", off)
        self.assertLess(g, off.index("xTaskCreatePinnedToCoreWithCaps(pull_task"))   # before the pull starts
        self.assertNotIn("s_offer_size = -1;\n        return;\n    }\n    s_offer_size", off[g:])   # a restage is taken
        self.assertIn('\\"code\\":%d', o)
        # the rest close runs inside the pull (no new offer): the guard isn't on its path
        rc = o[o.index("static bool rest_close_for_room(void)"):o.index("static void pull_task(void *arg)")]
        self.assertNotIn("ota_in_use", rc)
        self.assertIn("#define OTA_INUSE_TOUCH_MS (2 * 60 * 1000)", (FW / "ota_inuse_logic.h").read_text())
        self.assertIn("#define OTA_REST_IDLE_MS (2 * 60 * 1000)", (FW / "ota_retry_logic.h").read_text())
        self.assertIn('"ota_inuse_logic.c"', (FW / "CMakeLists.txt").read_text())

    def test_the_tool_and_bridge_say_it(self):
        t = (ROOT / "tools" / "puffs_ota.py").read_text()
        self.assertIn("print(f\"the keychain {state} it{f' ({code})' if code else ''}: {why}\")", t)
        r = (ROOT / "companion" / "puffs_ota_relay.py").read_text()
        self.assertIn('keep["code"] = int(r.get("code") or 0)', r)


if __name__ == "__main__":
    unittest.main()
