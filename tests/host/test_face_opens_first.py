"""A new face's file opens before the old face's frames are freed (never a blank home), the reason a face won't
open is logged, and the microSD allows 10 files at once."""
import pathlib, re, unittest

M = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class FaceOpensFirst(unittest.TestCase):
    def setUp(self):
        self.s = (M / "sprites.c").read_text()

    def test_open_before_resize(self):
        s = self.s
        pre = s.index("if (s_resize_w && !pre_f)")
        rs = s.index("bool sized = resize_buffers(nw, nh);")
        self.assertLess(pre, rs)
        block = s[pre:s.index("if (s_resize_w) {", pre)]
        self.assertIn("open_state_wh(pre_want, &pre_h, s_resize_w, s_resize_h)", block)
        self.assertIn("continue;", block)              # waits with the old frames in place
        self.assertIn("the last face stays", block)

    def test_reopen_uses_pre_opened(self):
        self.assertIn("if (pre_f && pre_want == want && pre_h.w == s_w && pre_h.h == s_h)", self.s)
        self.assertIn("if (pre_f) { fclose(pre_f); pre_f = NULL; }", self.s)   # no room: not leaked

    def test_reasons_logged(self):
        s = self.s
        self.assertIn('s_open_err = errno;', s)
        self.assertIn('"%s: %dx%d, wanted %dx%d"', s)
        self.assertIn('face_open_log("won\'t open")', s)
        self.assertIn("didn't read (%s, errno %d, from %s)", s)
        self.assertIn("moving-pal maker %d", s)

    def test_sd_ten_files(self):
        b = (M / "board.c").read_text()
        self.assertIn("#define SD_MAX_FILES 10", b)
        self.assertIn("more.max_files = SD_MAX_FILES", b)
        self.assertIn("__real_esp_vfs_fat_sdmmc_mount(base, &fast, slot, cfg, card)", b)


if __name__ == "__main__":
    unittest.main()


class StageWithFrames(unittest.TestCase):
    """"moss frame 0 of 36 didn't read": the read stage was made after the talk stills and idle
    loop took PSRAM's big blocks, so no frame read for 35 s. It is made with the frames now."""

    def setUp(self):
        self.s = (M / "sprites.c").read_text()

    def test_resize_makes_stage(self):
        s = self.s
        body = s[s.index("static bool resize_buffers(int nw, int nh)\n{"):]
        body = body[:body.index("\n}\n")]
        # The stage is STAGE_BYTES for every face, kept; made here if it's missing, before the new size is set
        self.assertIn("if (!s_stage) s_stage = heap_caps_malloc(STAGE_BYTES, MALLOC_CAP_SPIRAM);", body)
        self.assertIn("s_span[i] = heap_caps_malloc(SPAN_BYTES", body)
        self.assertLess(body.index("s_stage = heap_caps_malloc(STAGE_BYTES"), body.index("s_w = s_fw = nw;"))

    def test_stage_make_frees_stills(self):
        s = self.s
        self.assertIn("if (!s_stage) s_stage = stage_make();", s)
        body = s[s.index("static uint8_t *stage_make(void)\n{"):]
        self.assertIn("heap_caps_free(s_talk_still[i])", body)
        self.assertIn("idle_cache_drop();", body)
        self.assertIn("read stage (largest %u KB)", body)
