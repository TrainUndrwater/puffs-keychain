"""23 Dec 7:01 PM (owner): "Background missing" and "Clicking alerts doesn't play video" and "Animated gifs not
animated after clicking to full page": PSRAM in pieces (largest 296 KB). The face's 434 KB frames never came back
after the camera player, a hidden face's replacement was never loaded, and 464 px frames were refused by 352 px
buffers. Source checks that each fix is in the build."""
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i)]


class FaceNeverMissing(unittest.TestCase):
    def setUp(self):
        self.spr = (FW / "sprites.c").read_text()

    def test_one_buffer_after_two_seconds_without_room(self):
        b = body(self.spr, "static bool frames_rebuild(void)")
        self.assertIn("s_buf[1] = s_buf[0];", b)
        self.assertIn("> 2000000", b)
        self.assertIn('use_log("pal: back with one frame buffer', b)

    def test_an_aliased_buffer_is_freed_once(self):
        for head in ("static void frames_release(void)", "static bool resize_buffers(int nw, int nh)"):
            b = body(self.spr, head)
            self.assertIn("if (s_buf[1] == s_buf[0]) s_buf[1] = NULL;", b, head)
            self.assertLess(b.index("if (s_buf[1] == s_buf[0]) s_buf[1] = NULL;"), b.index("bigbuf_put(s_buf[i])"), head)

    def test_a_new_pal_chosen_while_away_is_made_at_its_own_size(self):
        self.assertIn("if (!s_resize_w && !frames_rebuild()) { ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(FACE_RETRY_MS)); continue; }", self.spr)
        # the rebuild wait comes before the re-size, so it must step aside for it
        self.assertLess(self.spr.index("if (!s_resize_w && !frames_rebuild())"), self.spr.index("if (s_resize_w) {   // a pal of another size"))

    def test_the_face_showing_is_not_hidden_from_under_it(self):
        b = body((FW / "sync.c").read_text(), "static esp_err_t h_sprite_retire(httpd_req_t *req)")
        self.assertIn('"409 Conflict"', b)
        self.assertLess(b.index('"409 Conflict"'), b.index("rename(from, to)"))


class BiggerFramesShrink(unittest.TestCase):
    def test_a_464_frame_plays_in_352_buffers(self):
        cp = (FW / "camplay.c").read_text()
        d = body(cp, "static bool decode_sz(")
        self.assertIn("if (!ok && bigger)", d)
        self.assertIn("decode_crop(in, len, px, side, side, NULL, NULL)", d)
        self.assertLess(d.index("xSemaphoreGive(s_dec_mu);"), d.index("decode_crop("))   # decode_crop takes the lock itself
        self.assertIn("if (hdr && info.width > side && info.width == info.height) s_bigger = true;", cp)


if __name__ == "__main__":
    unittest.main()
