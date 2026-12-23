"""The link password swap on the keychain (owner, 22 Dec 6:02 PM "Yes, swap it once"): /api/homekey takes a masked new
key in a request signed with the current one; it waits (home_key_new) and both work until a request signed with the new
one arrives, then only the new. NVS keeps it, so an OTA build with the old token in it still uses the handed-over key.
Neither key is logged. (The Mac's half and the masking: companion/tests/test_rekey.py, test_away.py.)"""
import re
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
SYNC = (FW / "sync.c").read_text()
SEAL = (FW / "seal.c").read_text()


def fn(head):
    i = SYNC.index(head)
    return SYNC[i:SYNC.index("\n}\n", i)]


class HomeKey(unittest.TestCase):
    def test_registered_signed_only(self):
        self.assertIn('{ .uri = "/api/homekey", .method = HTTP_POST,   .handler = h_homekey },', SYNC)
        h = fn("static esp_err_t h_homekey(httpd_req_t *req)")
        self.assertIn("if (!sync_authorized_signed_only(req)) return ESP_OK;", h)
        self.assertIn("seal_rekey_unmask(home_key(), nonce, masked, nk)", h)
        self.assertIn('home_key_store("home_key_new", nk);', h)

    def test_nvs_key_wins_over_the_built_in_token(self):
        k = fn("static const char *home_key(void)")
        self.assertLess(k.index('nvs_get_str(n, "home_key", s_key, &l)'), k.index("seal_home_key(CONFIG_PUFFS_SYNC_TOKEN, s_key)"))
        self.assertIn("if (!s_key[0] && strcmp(CONFIG_PUFFS_SYNC_TOKEN", k)

    def test_both_until_the_new_one_is_used(self):
        a = fn("static bool authorized_how(httpd_req_t *req, bool any_time, bool signed_only)")
        self.assertIn("with_new = s_key_new[0] && seal_verify(s_key_new,", a)
        self.assertIn("if (with_new) home_key_confirm();", a)
        c = fn("static void home_key_confirm(void)")
        self.assertIn('home_key_store("home_key", s_key_new);', c)
        self.assertIn('home_key_store("home_key_new", NULL);', c)

    def test_never_logged(self):
        for line in re.findall(r"ESP_LOG\w\(TAG, [^;]*;", SYNC):
            if "home key" in line:
                self.assertNotRegex(line, r"s_key(_new)?\b(?!\[0\])|\bnk\b|masked")   # (s_key_new[0]: only whether one waits)

    def test_unmask_in_seal(self):
        self.assertIn("bool seal_rekey_unmask(const char *cur_key, const char *nonce, const char *masked, char out[65])", SEAL)
        self.assertIn('"puffs-rekey-v1\\n%s"', SEAL)


if __name__ == "__main__":
    unittest.main()


class QueryRoom(unittest.TestCase):   # 22 Dec 8:56 PM: the handover got a 400, its query was longer than query_value's buffer
    def test_handover_query_fits(self):
        import re
        src = (Path(__file__).resolve().parents[2] / "firmware" / "main" / "sync.c").read_text()
        h = src[src.index("static esp_err_t h_homekey(httpd_req_t *req)"):]
        h = h[:h.index("\n}\n")]
        size = int(re.search(r"char q\[(\d+)\]", h).group(1))
        self.assertGreater(size, len("nonce=" + "0" * 32 + "&key=" + "0" * 64))
        self.assertNotIn("query_value(req,", h)
