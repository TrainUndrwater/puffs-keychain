"""The Mac's address kept
Plus the drawing retry and the words."""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def lib(*srcs):
    d = Path(tempfile.mkdtemp())
    so = d / "x.so"
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so)] + [str(FW / s) for s in srcs], check=True)
    return ctypes.CDLL(str(so))


class Addr(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib("bridge_addr_logic.c")
        cls.L.bridge_url_with_ip.restype = ctypes.c_bool
        cls.L.bridge_url_host.restype = ctypes.c_bool
        cls.L.bridge_addr_due.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_bool, ctypes.c_int64, ctypes.c_int64]
        cls.L.bridge_addr_due.restype = ctypes.c_bool

    def swap(self, url, ip, n=96):
        b = ctypes.create_string_buffer(n)
        ok = self.L.bridge_url_with_ip(url.encode(), ip.encode(), b, n)
        return ok, b.value.decode()

    def test_swap(self):
        self.assertEqual(self.swap("http://mac.local:8765", "10.0.0.5"), (True, "http://10.0.0.5:8765"))
        self.assertEqual(self.swap("http://mac.local:8765/x?y=1", "10.0.0.5"), (True, "http://10.0.0.5:8765/x?y=1"))
        self.assertEqual(self.swap("http://mac.local", "10.0.0.5"), (True, "http://10.0.0.5"))
        self.assertEqual(self.swap("nohost", "10.0.0.5"), (False, ""))
        self.assertEqual(self.swap("http://mac.local:8765", ""), (False, ""))
        self.assertEqual(self.swap("http://mac.local:8765", "10.0.0.5", 10), (False, ""))   # doesn't fit

    def test_host(self):
        b = ctypes.create_string_buffer(64)
        self.assertTrue(self.L.bridge_url_host(b"http://mac.local:8765/a", b, 64))
        self.assertEqual(b.value, b"mac.local")

    def test_due(self):
        D = self.L.bridge_addr_due
        self.assertFalse(D(False, True, False, 0, 0))          # away: never
        self.assertFalse(D(True, False, False, 0, 0))          # the check-in failed (Mac off): no lookup
        self.assertTrue(D(True, True, False, 1000, 0))         # none kept
        self.assertFalse(D(True, True, True, 100000, 0))       # kept, fresh
        self.assertTrue(D(True, True, True, 300000, 0))        # stale: looked up again in the background

    def test_wired(self):
        s = (FW / "sync.c").read_text()
        self.assertIn("sync_bridge_forget();   // a new join may be another network", s)   # Wi-Fi drop / network change
        self.assertIn("if (s_net != 1 && cur >= 0) return s_mac_url[cur];", s)               # home only
        self.assertIn("if (!ok) { s_mac_cur = -1; return; }", s)                             # failed check-in drops it
        m = (FW / "mac_status.c").read_text()
        self.assertIn("sync_bridge_checkin(ok);", m)
        lv = (FW / "live.c").read_text()
        self.assertIn("if (len < 0) sync_bridge_forget();", lv)
        self.assertIn("now_ms() - m0 < LIVE_MAC_RETRY_BEFORE_MS", lv)                         # one retry, same wait


class Words(unittest.TestCase):
    def test_never_mac_off(self):
        c = (FW / "live_chat.c").read_text()
        self.assertIn('#define SOLO_LINE "Can\'t reach your Mac: no notes, mail or cameras"', c)
        self.assertNotIn('"Mac is off', c)

    def test_lines_white(self):
        n = (FW / "nav.c").read_text()
        self.assertIn("label(row, CHAT_FONT_TIME, s_light ? 0x000000 : 0xFFFFFF, text);   // white", n)
        self.assertIn("uint32_t c = s_light ? 0x000000 : 0xFFFFFF;   // every note line white", n)


class DrawRetry(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = lib("draw_logic.c")
        cls.L.draw_cut_retry.argtypes = [ctypes.c_bool, ctypes.c_int, ctypes.c_bool, ctypes.c_char_p, ctypes.c_int]
        cls.L.draw_cut_retry.restype = ctypes.c_bool
        cls.L.draw_fail_line.argtypes = [ctypes.c_bool, ctypes.c_bool, ctypes.c_char_p]
        cls.L.draw_fail_line.restype = ctypes.c_char_p

    def test_retry_rules(self):
        R = self.L.draw_cut_retry
        self.assertTrue(R(True, 200, False, b", cut off", 0))
        self.assertFalse(R(True, 200, False, b", cut off", 1))     # once only
        self.assertFalse(R(True, 200, True, b", cut off", 0))      # a picture landed: never two
        self.assertFalse(R(True, 400, False, b", cut off", 0))     # an error code
        self.assertFalse(R(True, 200, False, b", no room", 0))     # not a drop
        self.assertFalse(R(False, 200, False, b", cut off", 0))

    def test_lines(self):
        F = self.L.draw_fail_line
        self.assertIn(b"Wi-Fi dropped", F(False, False, b", cut off"))
        self.assertIn(b"wouldn't draw", F(True, False, b""))
        self.assertIn(b"key", F(False, True, b""))

    def test_wired(self):
        d = (FW / "draw.c").read_text()
        self.assertIn("draw_cut_retry(o == DRAW_FAIL, status, got, s_why, attempt)", d)
        self.assertNotIn("nav_chat_live_line(draw_fail_line(", d)   # one failure line: its own bubble (draw_fail_text)
        self.assertIn("esp_wifi_set_ps(WIFI_PS_NONE);   // full speed while ~1 MB comes in", d)
        self.assertIn("if (!draw_busy()) esp_wifi_set_ps(WIFI_PS_MIN_MODEM);", (FW / "live.c").read_text())


if __name__ == "__main__":
    unittest.main()
