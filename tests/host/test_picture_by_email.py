"""Pictures by email (25 Dec): the Mac fetches a drawing from the card when asked. Checked in the sources."""
import pathlib
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


class Handlers(unittest.TestCase):
    def test_signed_and_offered(self):
        s = read("sync.c")
        for h in ("h_pictures", "h_picture"):
            self.assertIn("if (!authorized(req)) return ESP_OK;", body(s, f"static esp_err_t {h}(httpd_req_t *req)"))
            self.assertIn(f".handler = {h} }}", s)

    def test_gentle_in_a_call(self):   # internal RAM is ~10 KB then
        b = body(read("sync.c"), "static esp_err_t h_picture(httpd_req_t *req)")
        self.assertIn("MALLOC_CAP_SPIRAM", b)
        self.assertNotIn("MALLOC_CAP_INTERNAL", b)
        self.assertIn("draw_read_gap_ms(true)", b)
        self.assertNotIn("radio_fast", b)   # it would switch a call's Wi-Fi to power save at the end

    def test_the_gif_is_kept_and_goes_with_its_frames(self):
        self.assertIn('rename(ANIM_GIF, ANIM_DIR "/" DRAW_ANIM_GIF)', read("draw.c"))
        self.assertIn("DRAW_ANIM_GIF", body(read("draw_anim.c"), "void draw_anim_remove(const char *dir)"))

    def test_this_is_the_one_looked_at(self):
        g = read("gallery.c")
        self.assertIn("gallery_seen(s_tile_id[i], true);", body(g, "static void view_show(int i)   //"))
        self.assertIn("gallery_seen(s_tile_id[was], false);", body(g, "static void view_close(void)"))
        self.assertIn("gallery_seen(gid, true)", body(read("draw.c"), "void draw_card_tap(const char *id)"))


if __name__ == "__main__":
    unittest.main()
