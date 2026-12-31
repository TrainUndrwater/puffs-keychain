"""A drawing in a call (owner, 22 Dec 12:24 PM, -80 dBm): the sound stuttered while a picture came in, and refining it
("make it hazier, like a Glimmer Glass filter") went nowhere. The voice comes first now (the draw task below every
sound task, its answer read in paced pieces during a call), and a newer ask replaces the one being drawn."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731


def body(src, head):
    i = src.index(head)
    return src[i:src.index("\n}\n", i) + 3]


def define(name):
    return int(re.search(rf"#define {name}\s+(\d+)", read("draw_logic.h")).group(1))


class Paced(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "t.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-o", str(so), str(FW / "draw_logic.c"), "-lm"],
                       check=True)
        cls.c = ctypes.CDLL(str(so))
        cls.c.draw_read_chunk.argtypes = [ctypes.c_bool, ctypes.c_int]
        cls.c.draw_read_gap_ms.argtypes = [ctypes.c_bool]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_the_read_is_paced_in_a_call(self):
        self.assertEqual((self.c.draw_read_chunk(True, 2048), self.c.draw_read_gap_ms(True)), (1024, 25))
        self.assertEqual((self.c.draw_read_chunk(False, 2048), self.c.draw_read_gap_ms(False)), (2048, 0))   # full speed otherwise
        self.assertEqual(self.c.draw_read_chunk(True, 512), 512)
        self.assertLessEqual(1024 * 1000 / 25, 41 * 1024)   # about 40 KB/s at most: 200 KB in ~5 s, the picture took ~30 s anyway
        ask = body(read("draw.c"), "static bool dl_more(dl_t *d)")   # every piece of a drawing comes through here
        self.assertIn("esp_http_client_read(d->c, s_chunk, draw_read_chunk(d->call, CHUNK))", ask)
        self.assertIn("if (d->call && (d->call = live_busy())) vTaskDelay(pdMS_TO_TICKS(draw_read_gap_ms(true)));", ask)

    def test_draw_task_below_the_sound(self):
        prio = define("DRAW_TASK_PRIO")
        rtc, au, lv = read("live_rtc.c"), read("audio.c"), read("live.c")
        sound = [int(re.search(rf'"{n}", [^,]+, NULL, (\d+)', src).group(1))
                 for n, src in (("livertc", rtc), ("livemic", rtc), ("livespk", lv), ("capture", au))]
        self.assertLess(prio, min(sound))
        self.assertLess(prio, int(re.search(r'"livetools", \d+, NULL, (\d+)', read("live_tools.c")).group(1)))
        self.assertEqual(define("DRAW_TASK_CORE"), 1)   # off core 0 (Wi-Fi, LVGL)
        dc = read("draw.c")
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(draw_task, "draw", DRAW_STACK, NULL, DRAW_TASK_PRIO, NULL, DRAW_TASK_CORE, MALLOC_CAP_SPIRAM)', dc)
        self.assertNotIn("xTaskCreateWithCaps(draw_task", dc)


class Refine(unittest.TestCase):
    def setUp(self):
        self.dc = read("draw.c")

    def test_a_newer_ask_replaces_the_one_being_drawn(self):
        st = body(self.dc, "bool draw_start(const char *subject)")
        self.assertNotIn("|| draw_busy()) return false;", st)   # no longer refused while one is drawn
        self.assertIn("return begin(s, animated || draw_anim_intent(s), test, added, cur != 0, 0, \"\");", st)
        st = body(self.dc, "// The drawing begins, in place of one waiting")
        self.assertIn("uint32_t waiting = atomic_exchange(&s_job_draw, 0), asking = atomic_load(&s_now);", st)
        self.assertIn("if (waiting) replaced(waiting);", st)
        self.assertIn("atomic_store(&s_cancel, asking);", st)
        self.assertIn("shutdown(fd, SHUT_RDWR);", st)            # the old one's wait ends at once
        self.assertLess(st.index("atomic_store(&s_cancel, asking);"), st.index("event(seq, DE_START, DRAW_OK);"))   # then the new one

    def test_the_old_one_leaves_no_card(self):
        one = body(self.dc, "static void draw_one(uint32_t seq)")
        self.assertIn("for (int attempt = 0; attempt < 2 && !cancelled(seq); attempt++) {", one)   # no retry for it
        cut = one.index("if (cancelled(seq)) {")
        self.assertLess(cut, one.index("event(seq, o == DRAW_REFUSED ? DE_REFUSED : DE_FAIL, o);"))   # not even a failed card
        self.assertLess(cut, one.index("anim_frames(seq, said)"))   # frame 0 shown from in there (reveal_now)
        self.assertLess(cut, one.index("if (s_first_r == -2) { reveal_now(seq); shown(seq, s_first_r); }"))
        self.assertIn("d->k = cancelled(d->seq) ? 0 :", body(self.dc, "static bool dl_more(dl_t *d)"))   # nor a frame 0 from the rest of it
        rp = body(self.dc, "static void replaced(uint32_t seq)")
        self.assertIn("if (d && !d->card) *d = (drawing_t){ 0 };", rp)
        self.assertIn('use_log("drawing %u: replaced by a newer ask", (unsigned)seq);', rp)
        self.assertLess(len("drawing 4294967295: replaced by a newer ask"), 112)
        ask = body(self.dc, "static int ask(")
        self.assertIn("d->k = cancelled(d->seq) ? 0 : esp_http_client_read(", body(self.dc, "static bool dl_more(dl_t *d)"))
        self.assertLess(ask.index("sock_set(-1);\n    if (s_tail != c) esp_http_client_cleanup(c);"), len(ask))   # never shut after it's closed
        self.assertIn("if (!held) s_sock = fd;", body(self.dc, "static void sock_set(int fd)"))

    def test_both_tools_say_the_newest_wins(self):
        self.assertIn("every earlier change kept, the newest change first", read("draw_logic.h"))
        tools = (FW.parents[1] / "companion" / "puffs_tools.py").read_text()
        self.assertIn("every earlier change kept, the newest change first", tools)
        self.assertIn('if (draw && *draw) draw_start_change(draw, cJSON_IsTrue(cJSON_GetObjectItem(j, "animated")), cJSON_GetStringValue(cJSON_GetObjectItem(j, "change")));', read("live.c"))   # the Mac's draw goes through draw_start too


if __name__ == "__main__":
    unittest.main()
