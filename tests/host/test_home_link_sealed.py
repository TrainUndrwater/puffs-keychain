"""The keychain's own /api server (review, 22 Dec): signed requests only in shipped builds, no request
before the clock is set (but setting it), and a longer memory of used signatures."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware"
SYNC = (FW / "main" / "sync.c").read_text()


class HomeLinkSealed(unittest.TestCase):
    def test_shipped_is_signed_only(self):
        self.assertIn("CONFIG_PUFFS_HOME_SIGNED_ONLY=y", (FW / "config" / "shipped.cfg").read_text())

    def test_no_clock_no_requests(self):
        self.assertIn("if (ok && !any_time && !wallclock_valid()) ok = false;", SYNC)
        self.assertIn("if (ok && !any_time && off > 120) ok = false;", SYNC)

    def test_nonce_memory(self):
        self.assertIn("#define SEEN_N 256", SYNC)

    def test_mac_never_sends_the_plain_token_when_sealed(self):
        away = (FW.parent / "companion" / "puffs_away.py").read_text()
        self.assertIn('if not token_stays_home():\n        h["X-Puffs-Token"] = token', away)



class BodySigned(unittest.TestCase):
    def test_every_body_read_is_hashed(self):
        rest = SYNC[SYNC.index("static int body_recv("):]
        rest = rest[rest.index("\n}\n"):]
        self.assertNotIn("httpd_req_recv(", rest)
        self.assertGreaterEqual(rest.count("body_recv("), 9)

    def test_a_body_needs_its_digest(self):
        self.assertIn('httpd_req_get_hdr_value_str(req, "X-Puffs-Body", digest, sizeof(digest)) == ESP_OK && strlen(digest) == 64', SYNC)
        self.assertIn("if (diff) { ESP_LOGW(TAG, \"request body doesn't match its signature: refused\"); return -1; }", SYNC)
        seal = (FW / "main" / "seal.c").read_text()
        self.assertIn('digest ? "\\n" : "", digest ? digest : ""', seal)


if __name__ == "__main__":
    unittest.main()
