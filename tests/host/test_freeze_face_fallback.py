"""After one freeze the built-in face is used, but it isn't on the card any more: home stayed blank
Now the saved face stands in when the built-in one won't open; two freezes still mean no card face."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Fallback(unittest.TestCase):
    S = (FW / "sprites.c").read_text()

    def body(self):
        st = self.S[self.S.index("bool sprites_start(lv_obj_t *img)"):]
        return st[:st.index("\n}\n")]

    def test_saved_face_when_built_in_missing(self):
        b = self.body()
        i = b.index("if (!f && s_safe_mode == 1 && nvs_open(\"puffs\", NVS_READONLY, &n) == ESP_OK) {")
        self.assertLess(b.index('FILE *f = fopen(path, "rb");'), i)
        self.assertLess(i, b.index('ESP_LOGI(TAG, "no sprites at %s; using the drawn critter", s_dir);'))
        self.assertIn("read_hdr(saved, &hd)", b[i:])   # only a saved face that's really there
        self.assertIn("pal: after a freeze, the built-in face isn't on the card", b)

    def test_two_freezes_still_no_card_face(self):
        b = self.body()
        self.assertLess(b.index("if (s_safe_mode >= 2) {"), b.index('FILE *f = fopen(path, "rb");'))


if __name__ == "__main__":
    unittest.main()
