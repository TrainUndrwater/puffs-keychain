"""One line a talk about a drawing, numbers only; what reads it (tools/harness/gallery_talk.py); and the silent practice,
gallery_talk.c's own task run here from start to end: nothing asked of OpenAI, no mail, no sound, nothing kept."""
import contextlib
import ctypes
import io
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "tools" / "harness"))
import gallery_talk as gt  # noqa: E402

GT = (FW / "gallery_talk.c").read_text()
SRC = r'''
#include "gallery_talk_logic.h"
#include <stdio.h>
void sample(char *o, int which)
{
    gt_talk_t t = { .id = 12, .on = true, .moving = which == 1, .practice = which == 2, .msgs_ms = which == 1 ? -1 : 2140 };
    gt_count_t w[] = { GT_CHANGE, GT_CHANGE, GT_CHANGE, GT_LANDED, GT_WORDS, GT_JOINED, GT_AGAIN, GT_CHANGE, GT_MAIL, GT_SENT };
    for (int i = 0; i < 10; i++) gt_count(&t, w[i]);
    gt_line(o, 200, &t, gt_end_word("", 4), 4, 38, 23, 454, which == 1 ? 0 : 58);
}
void most(char *o) { gt_talk_t t = { .id = 4294967295u, .on = true, .moving = true, .practice = true, .msgs_ms = 999900 }; for (int i = 0; i < GT_N; i++) t.n[i] = 999; gt_line(o, 200, &t, "time-limit", 999, 999, 999, 9999, 999); }
const char *word(const char *w, unsigned t) { return gt_end_word(w, t); }
'''
PRACTICE = r'''
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include "gallery_talk_logic.h"
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
static int64_t T; static int64_t owner; static int64_t now_ms(void) { return T; }
static int touch_at, fail_at, no_open, no_sample, changes, showing; static bool busy, sim, open_, msgs; static int64_t busy_till, sim_till;
static void vTaskDelay(int ms) { T += ms; if (touch_at && T > touch_at) owner = T; if (busy && T > busy_till) { busy = false; } if (sim && T > sim_till) { sim = false; puts("sim over"); } }
static int64_t owner_last_ms(const char **w) { return owner; }
static void bsp_display_lock(int t) {} static void bsp_display_unlock(void) {}
static void use_log_keep(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); puts(""); va_end(a); }
static bool draw_busy(void) { return busy; } static bool talk_busy(void) { return false; } static bool live_busy(void) { return sim; }
static bool draw_test_change(void) { changes++; if (fail_at == changes) return false; busy = true; busy_till = T + 4000; showing = 1; printf("change\n"); return true; }
static bool cam_alert_showing(void) { return showing && T > busy_till - 1000; } static void cam_alert_close(void) { showing = 0; }
static uint32_t gallery_call_drawing(void) { return 1; }
static bool gallery_file(uint32_t id, bool gif, char *p, size_t n) { snprintf(p, n, "/etc/hosts"); return !gif; }
static bool nav_show(const char *w) { printf("show %s\n", w); if (!strcmp(w, "home")) open_ = msgs = false; return true; }
static bool draw_practice(bool on) { printf("sample %d\n", on); return !(on && no_sample); } static bool gallery_sample(bool on) { printf("only its own %d\n", on); return true; }
static bool nav_practice_rows(bool on) { printf("rows %d\n", on); return true; } static size_t heap_caps_get_largest_free_block(int c) { return 720 * 1024; }
static bool gallery_test_open_kind(bool m) { if (no_open) return false; open_ = true; printf("open %s\n", m ? "moving" : "still"); return true; }
static bool live_sim_start_for(int ms) { sim = true; sim_till = T + ms; puts("call"); return true; }
static void live_stop_by(const char *w) { sim = false; puts("hang up"); }
static void nav_talk_practice(bool on) { msgs = on; printf("bar %d\n", on); } static bool nav_chat_open(void) { return msgs; }
static void vTaskDeleteWithCaps(void *p) {}
static int xTaskCreateWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c) { f(a); return 1; }
static atomic_bool s_practice; static gt_talk_t s_t = { .on = true };
static void gallery_talk_count(gt_count_t w) { gt_count(&s_t, w); }
static void family_count(const char *w) { (void)w; }
@@CODE@@
int main(int c, char **v) { touch_at = atoi(v[1]); fail_at = atoi(v[2]); no_open = atoi(v[3]) == 1; no_sample = atoi(v[3]) == 2; bool ok = gallery_talk_practice(atoi(v[4])); printf("ok %d t %d mails %u sent %u busy %d\n", ok, (int)(T / 1000), s_t.n[GT_MAIL], s_t.n[GT_SENT], sim); return 0; }
'''


class Line(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.mkdtemp()
        Path(cls.d, "s.c").write_text(SRC)
        subprocess.run(["cc", "-shared", "-fPIC", f"-I{FW}", f"{cls.d}/s.c", str(FW / "gallery_talk_logic.c"), "-o", f"{cls.d}/s.so"], check=True)
        cls.L = ctypes.CDLL(f"{cls.d}/s.so")
        cls.L.word.restype = ctypes.c_char_p

    def get(self, f, *a):
        b = ctypes.create_string_buffer(200)
        getattr(self.L, f)(b, *a)
        return b.value.decode()

    def test_what_puffs_writes_is_what_the_harness_reads(self):
        self.assertEqual(self.get("sample", 0), "gtalk 12 still: hung-up t4 c3/1/1/0+1 e1/1/0/0 int 38/23 ps 454 bar 58 msgs 2.1")
        t = gt.talks("2026-12-29 18:00:00 +10s " + self.get("sample", 0) + "\n" + self.get("sample", 1) + "\n" + self.get("sample", 2))
        self.assertEqual(len(t), 3)
        self.assertEqual((t[0]["asked"], t[0]["made"], t[0]["words"], t[0]["joined"], t[0]["sent"], t[0]["int_kb"], t[0]["fps"], t[0]["msgs_s"]),
                         (3, 1, 1, 1, 1, 38, 58, 2.1))
        self.assertEqual((t[1]["kind"], t[1]["fps"], t[1]["msgs_s"], t[2]["practice"]), ("moving", None, None, True))

    def test_it_fits_whatever_the_numbers(self):
        self.assertLess(len(self.get("most")), 160)              # gallery_talk.c's buffer
        self.assertEqual(len(gt.talks(self.get("most"))), 1)

    def test_how_it_ended(self):
        w = lambda s, t=1: self.L.word(s.encode(), t).decode()
        self.assertEqual((w("", 0), w("", 2)), ("no-words", "hung-up"))
        self.assertEqual(w("The connection to OpenAI dropped."), "dropped")
        self.assertEqual(w("Not enough memory for a call right now."), "no-memory")
        self.assertEqual(w("That was ten minutes, so I ended the call."), "time-limit")
        self.assertEqual(w("Couldn't get the call ready. Try again."), "error")

    def test_no_words_in_it(self):
        self.assertNotIn("name", (FW / "gallery_talk_logic.c").read_text().split("int gt_line(")[1])


class Reader(unittest.TestCase):
    GOOD = "gtalk 1 {k} practice: practice t0 c5/5/0/0+0 e1/1/0/0 int 31/20 ps 420 bar 57 msgs 2.0"

    def run_(self, text, mac=""):
        with tempfile.TemporaryDirectory() as d:
            Path(d, "b").write_text(text)
            Path(d, "m").write_text(mac)
            o = io.StringIO()
            with contextlib.redirect_stdout(o):
                rc = gt.main([f"{d}/b", "--mac", f"{d}/m"])
        return rc, o.getvalue()

    def test_a_good_practice_passes_and_a_bad_one_says_why(self):
        good = "\n".join(self.GOOD.format(k=k) for k in ("still", "moving") * 3) + "\n" + "\n".join(f"gtalk round {i + 1} {k}: ps block 720 to 712" for i, k in enumerate(("still", "moving") * 3))
        self.assertEqual(self.run_(good)[0], 0)
        self.assertIn("practice: passed, PSRAM piece 720 KB before, 712 KB after; 6 of 6", self.run_(good)[1])
        for a, b, why in (("int 31/20", "int 31/11", "11 KB in one piece"), ("c5/5", "c5/4", "4 of 5"), ("e1/1", "e1/0", "0 of 1 email"), ("bar 57", "bar 12", "12 fps"), ("to 712", "to 432", "720>432 KB")):
            rc, o = self.run_(good[::-1].replace(a[::-1], b[::-1], 1)[::-1])
            self.assertEqual(rc, 1)
            self.assertIn(why, o)
        self.assertIn("5 of 6", self.run_("\n".join(good.splitlines()[:5]))[1])

    def test_real_talks(self):
        rc, o = self.run_("gtalk 9 still: dropped t2 c3/1/1/0+0 e0/0/0/0 int 30/20 ps 400 bar 55 msgs 2.2\n", "gtalk mac: c3 e1/0/1/0\n")
        self.assertEqual(rc, 1)
        for x in ("ended by itself: dropped", "1 change(s) drawn from words", "1 change(s) had not landed", "3 change(s) passed on", "1 drafted"):
            self.assertIn(x, o)
        self.assertEqual(self.run_("nothing here\n"), (0, "0 talk(s) about a drawing\n"))


class Practice(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.mkdtemp()
        i = GT.index("#define GT_CHANGES 5")
        Path(cls.d, "p.c").write_text(PRACTICE.replace("@@CODE@@", GT[i:]))
        subprocess.run(["cc", "-w", f"-I{FW}", "-include", "stdarg.h", f"{cls.d}/p.c", str(FW / "gallery_talk_logic.c"), "-o", f"{cls.d}/p"], check=True)

    def go(self, touch=0, fail=0, no_open=0, rounds=3):
        return subprocess.run([f"{self.d}/p", *map(str, (touch, fail, no_open, rounds))], check=True, capture_output=True, text=True, timeout=20).stdout

    def test_three_rounds_of_each(self):
        o = self.go()
        self.assertEqual(re.findall(r"open (\w+)", o), ["still", "moving"] * 3)
        self.assertEqual((o.count("change\n"), o.count("call\n"), o.count("hang up\n"), o.count("bar 0")), (30, 6, 6, 6))
        self.assertIn("gtalk practice: 6 of 6 rounds whole", o)
        self.assertRegex(o, r"ok 1 t \d+ mails 6 sent 6 busy 0")
        self.assertEqual(o.count("ps block 720 to 720"), 6)
        self.assertEqual(re.findall(r"(?:sample|only its own|rows) \d", o), ["sample 1", "only its own 1"] + ["rows 1", "rows 0"] * 6 + ["sample 0", "only its own 0"])
        self.assertNotIn("sim over", o)                       # the call's memory was held for the whole round

    def test_the_owner_ends_it(self):
        o = self.go(touch=20000)
        self.assertIn("stopped: the owner is here", o)
        self.assertEqual(o.count("open "), 1)
        self.assertIn("hang up", o)
        self.assertRegex(o, r"hang up\nbar 0\nrows 0\nshow home\n")        # its rows out at once: what comes next is the owner's
        self.assertRegex(o, r"sample 0\nonly its own 0\n")

    def test_what_goes_wrong_is_said(self):
        self.assertIn("a change didn't land", self.go(fail=3))
        self.assertIn("no drawing to open", self.go(no_open=1))
        o = self.go(no_open=2)
        self.assertIn("no sample drawing", o)
        self.assertNotIn("open ", o)                           # never a real one instead
        self.assertIn("ok 0", self.go(rounds=9))
        o = self.go(rounds=0)        # only the samples, for a look; no call
        self.assertIn("gtalk practice: 0 of 0 rounds whole", o)
        self.assertNotIn("stopped", o)

    def test_it_asks_nobody(self):
        p = GT[GT.index("#define GT_CHANGES 5"):]
        for bad in ("http", "mailcal", "openai", "audio_", "haptic", "draw_start", "gallery_add", "sync_"):
            self.assertNotIn(bad, p.lower())
        self.assertIn('if (!strncmp(what, "gtalk ", 6)) return gallery_talk_practice(', (FW / "nav.c").read_text())


if __name__ == "__main__":
    unittest.main()
