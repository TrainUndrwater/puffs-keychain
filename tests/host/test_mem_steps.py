"""internal low-water fell 23 -> 14 KB in one minute with only a clip save logged, and PSRAM largest
fell 800 -> 512 KB after Alerts. Each step that can take either memory logs one "mem" line, so the next dip names
its step (presence test: the lines are in the build)."""
import pathlib
import re
import unittest

MAIN = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


def src(name):
    return (MAIN / name).read_text()


class MemSteps(unittest.TestCase):
    def test_helper_logs_both_memories(self):
        c = src("mem_note.c")
        body = c[c.index("void mem_note("):]
        for part in ("MALLOC_CAP_INTERNAL", "heap_caps_get_minimum_free_size", "MALLOC_CAP_SPIRAM", "bigbuf_pooled()"):
            self.assertIn(part, body)
        self.assertIn("void mem_note(const char *where);", src("mem_note.h"))
        # builds with or without the pool: a weak stand-in until bigbuf.c brings the real one
        self.assertIn("__attribute__((weak)) size_t bigbuf_pooled(void)", c)
        self.assertIn('"mem_note.c"', src("CMakeLists.txt"))

    def test_clip_save_logs_before_and_after(self):
        c = src("camplay.c")
        body = c[c.index("static void cache_clip(const char *id)\n{"):c.index("static void rm_dir(")]
        self.assertLess(body.index('mem_note("clip save begins")'), body.index("for (; i < 100; i++)"))
        self.assertLess(body.index('use_log("camera clip saved'), body.index('mem_note("clip saved")'))

    def test_alerts_and_face_steps(self):
        w = src("watch.c")
        for where in ("now pull begins",):
            self.assertIn(f'mem_note("{where}")', w)
        # under its if, with the close line
        self.assertIn('mem_note(now ? "now closed" : "alerts closed");', w)
        self.assertIn('if (was && s_list_page >= P_ALERTS) use_log("%s close: %s (%p)"', w)
        s = src("sprites.c")
        body = s[s.index("static bool frames_rebuild(void)"):]
        body = body[:body.index("\n}\n")]
        self.assertIn('if (was_out) { mem_note("face frames back"); mem_map("face frames back"); }', body)

    def test_boot_and_gallery_steps(self):
        """the pool is measured after boot and around a Gallery open and close (what Gallery gives back)."""
        self.assertIn('mem_note("after boot");', src("main.c"))
        g = src("gallery.c")
        self.assertIn('mem_note("gallery open");', g)
        self.assertIn('mem_note("gallery closed");', g)

    def test_not_in_a_loop_every_frame(self):
        # once per step: never inside the clip's frame loop or the pull's per-frame move
        c = src("camplay.c")
        loop = c[c.index("for (; i < 100; i++)"):c.index("if (i == 0) { rmdir(dir); return; }")]
        self.assertNotIn("mem_note", loop)
        w = src("watch.c")
        move = w[w.index("void watch_pull_move(int dy)"):]
        move = move[:move.index("\n}\n")]
        self.assertNotIn("mem_note", move)


if __name__ == "__main__":
    unittest.main()
