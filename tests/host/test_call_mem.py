"""Who holds internal RAM as a call takes the most (30 Dec: 7 KB left, and no log could say why)."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"


class E(ctypes.Structure):
    _fields_ = [("p", ctypes.c_void_p), ("size", ctypes.c_uint), ("who", ctypes.c_char * 12)]


class CallMem(unittest.TestCase):
    def test_line(self):
        with tempfile.TemporaryDirectory() as d:
            subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", d + "/t.so", str(FW / "call_mem_line.c")], check=True)
            f = ctypes.CDLL(d + "/t.so").call_mem_line
            rows = [(1, 9216, b"nest"), (0, 50000, b"gone"), (2, 8192, b"live"), (3, 8704, b"live"), (4, 512, b"music")]
            e, out = (E * 5)(*rows), ctypes.create_string_buffer(96)
            self.assertEqual(f(e, 5, out, 96), 3)
            self.assertEqual(out.value, b"live 16.5K/2, nest 9.0K/1, music 0.5K/1")
            many = (E * 64)(*[(i + 1, 1024 * (i + 1), b"task-name%02d" % i) for i in range(64)])
            f(many, 64, out, 96)                     # what doesn't fit is left out, whole
            self.assertLess(len(out.value), 96)
            self.assertTrue(out.value.startswith(b"task-name63 64.0K/1, "))
            self.assertRegex(out.value.decode(), r"K/1$")

    def test_the_low(self):                          # 31 Dec: 16 KB, and nothing said whose
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / "l.c").write_text('#include "call_mem.h"\nbool low(size_t a, size_t b) { return call_mem_low(a, b); }\nbool say(size_t a, size_t b, size_t c, bool d) { return call_mem_say(a, b, c, d); }\n')
            subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror", "-I", str(FW), "-o", d + "/t.so", str(FW / "call_mem_line.c"), d + "/l.c"], check=True)
            so = ctypes.CDLL(d + "/t.so")
            so.low.argtypes, so.low.restype = [ctypes.c_size_t] * 2, ctypes.c_bool
            K = 1024
            self.assertEqual([so.low(*a) for a in ((24 * K, 0), (23 * K, 0), (22 * K + 1, 23 * K), (22 * K, 23 * K), (23 * K, 16 * K))], [True, True, False, True, False])
            self.assertEqual([so.low(*a) for a in ((48 * K, 0), (47 * K, 0))], [False, True])
            so.say.argtypes, so.say.restype = [ctypes.c_size_t] * 3 + [ctypes.c_bool], ctypes.c_bool
            self.assertTrue(so.say(23 * K, 30 * K, 30 * K, False))
            self.assertTrue(so.say(29 * K, 22 * K, 38 * K, False))    # the heaps' lowest summed: under what was ever free
            self.assertFalse(so.say(29 * K, 16 * K, 16 * K, False))   # an old one, from before
            self.assertFalse(so.say(29 * K, 26 * K, 38 * K, False))
            self.assertTrue(so.say(40 * K, 40 * K, 40 * K, True))
            self.assertFalse(so.say(0, 40 * K, 40 * K, True))
            rows = [(1, 4096, b"face_rd"), (0, 50000, b"gone"), (2, 8192, b"draw"), (3, 8192, b"sprites")]
            pc = ((ctypes.c_uint * 7) * 4)((0x42000001,), (), (0x40380000, 0x42012345, 0x42000002, 0x42000003, 0x42000004), ())
            e, out = (E * 4)(*rows), ctypes.create_string_buffer(84)
            so.call_mem_big.restype = ctypes.c_bool
            said = [out.value for k in range(4) if so.call_mem_big(e, pc, 4, k, out, 84)]
            self.assertEqual(said, [b"8.0K draw 40380000 42012345 42000002 42000003 42000004", b"8.0K sprites", b"4.0K face_rd 42000001"])
            self.assertTrue(so.call_mem_big(e, pc, 4, 0, out, 30))
            self.assertLess(len(out.value), 30)      # a short line: whole addresses only
            self.assertRegex(out.value, rb"^8\.0K draw( [0-9a-f]{8})+$")
        c, dr = (FW / "call_mem.c").read_text(), (FW / "draw.c").read_text()
        self.assertEqual((dr.count("call_mem_draw(true);"), dr.count("call_mem_draw(false);")), (2, 2))   # a drawing, and the practice's own
        p = dr[dr.index("bool draw_practice(bool on)\n{"):]
        self.assertLess(p.index("call_mem_draw(true);"), p.index("test_gif() &&"))
        g, t = (FW / "gallery.c").read_text(), (FW / "gallery_talk.c").read_text()
        w = g[g.index("static void worker(void *arg)\n{"):g.index("static void worker_start(void)")]
        self.assertLess(w.index("call_mem_watch(CALL_MEM_GALLERY, true);"), w.index("again:;"))
        self.assertLess(w.index("goto again;"), w.index("call_mem_watch(CALL_MEM_GALLERY, false);"))
        p = t[t.index("static void practice_task(void *arg)"):]
        self.assertLess(p.index("call_mem_watch(CALL_MEM_PRACTICE, true);"), p.index("draw_practice(true)"))
        self.assertLess(p.index("gallery_sample(false);"), p.index("call_mem_watch(CALL_MEM_PRACTICE, false);"))
        h = c[c.index("void IRAM_ATTR esp_heap_trace_alloc_hook"):]
        self.assertLess(h.index("if (!s_on "), h.index("callers(pc)"))
        self.assertLess(h.index("callers(pc)"), h.index("portENTER_CRITICAL"))   # never under the lock
        self.assertLess(h.index("heap_caps_get_free_size"), h.index("portENTER_CRITICAL"))
        for n in ("s_now[", "s_low[", "s_low_pc["):  # no internal RAM for the lists
            self.assertIn("EXT_RAM_BSS_ATTR", next(x for x in c.splitlines() if n in x and "static" in x))

    def test_the_hooks(self):                        # call_mem.c's own, over made-up heaps: a preparation, a talk in it, then a Gallery
        c = (FW / "call_mem.c").read_text()
        c = c[c.index("static portMUX_TYPE s_mux"):c.rindex("#else")]
        code = r"""
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "call_mem.h"
#define EXT_RAM_BSS_ATTR
#define IRAM_ATTR
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) (void)(m)
#define portEXIT_CRITICAL(m) (void)(m)
#define MALLOC_CAP_INTERNAL 0
#define taskSCHEDULER_NOT_STARTED 1
typedef struct { unsigned pc, sp, next_pc; } esp_backtrace_frame_t;
static void esp_backtrace_get_start(unsigned *a, unsigned *b, unsigned *c) { *a = *b = *c = 0; }
static bool esp_backtrace_get_next_frame(esp_backtrace_frame_t *f) { (void)f; return false; }
static unsigned esp_cpu_process_stack_pc(unsigned p) { return p; }
static size_t FREE = 54 << 10, SUM = 38 << 10; static int64_t T;
static size_t heap_caps_get_free_size(int c) { (void)c; return FREE; }
static size_t heap_caps_get_minimum_free_size(int c) { (void)c; return SUM; }
static bool esp_ptr_internal(const void *p) { (void)p; return true; }
static bool xPortInIsrContext(void) { return false; }
static int xTaskGetSchedulerState(void) { return 0; }
static const char *pcTaskGetName(void *t) { (void)t; return "draw"; }
static int64_t esp_timer_get_time(void) { return T += 1000; }
static void rec_begin(void) {} static void rec_end(void) {}
static void use_log(const char *f, ...) { va_list a; va_start(a, f); char l[300]; int n = vsnprintf(l, sizeof(l), f, a); va_end(a); puts(l); if (n > 111) puts("LONG"); }
#define use_log_keep use_log
#ifdef __linux__
size_t strlcpy(char *, const char *, size_t);
#endif
""" + c + r"""
static char A[9];
static void take(int i, int kb, int sum) { FREE -= (size_t)kb << 10; SUM = (size_t)sum << 10; esp_heap_trace_alloc_hook(A + i, (size_t)kb << 10, 0); }
static void give(int i, int kb) { FREE += (size_t)kb << 10; esp_heap_trace_free_hook(A + i); }
int main(void) {
    take(0, 8, 38); give(0, 8);                                      // nothing at work: not noted
    call_mem_watch(CALL_MEM_PRACTICE, true); call_mem_watch(CALL_MEM_DRAW, true);
    take(1, 8, 38); take(2, 16, 16); give(2, 16); call_mem_watch(CALL_MEM_DRAW, false); give(1, 8);
    puts("-"); SUM = FREE; call_mem_begin(); take(3, 40, 14); give(3, 40); SUM = 16 << 10; call_mem_end("callsim");
    puts("-"); call_mem_watch(CALL_MEM_PRACTICE, false);
    puts("-"); call_mem_watch(CALL_MEM_GALLERY, true); take(4, 20, 16); give(4, 20); call_mem_watch(CALL_MEM_GALLERY, false);   // an old low: silent
    puts("-"); call_mem_watch(CALL_MEM_GALLERY, true); take(4, 32, 16); give(4, 32); call_mem_watch(CALL_MEM_GALLERY, false);
    return 0; }
"""
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / "h.c").write_text(code)
            subprocess.run(["cc", "-Wall", "-Werror", "-Wno-unused-function", "-I", str(FW), "-o", d + "/h", d + "/h.c", str(FW / "call_mem_line.c")], check=True)
            got = subprocess.run([d + "/h"], capture_output=True, text=True, check=True).stdout
        self.assertNotIn("LONG", got)
        prep, talk, rest, old, gal = [x.split("\n") for x in got.split("-\n")]
        talk = prep and talk
        self.assertEqual(prep, [""])
        self.assertRegex(talk[0], r"^practice: internal RAM down to 30 KB at \d+ ms, heaps' own lows 16 together, 54 as it began$")
        self.assertEqual(talk[1], "practice: held then: draw 24.0K/2")
        self.assertTrue(any(re.match(r"callsim: internal RAM down to 14 KB", x) for x in talk), talk)
        self.assertEqual(rest, ["practice: internal RAM never under 48 KB at a take", ""])
        self.assertEqual(old, [""])
        self.assertRegex(gal[0], r"^gallery: internal RAM down to 22 KB")

    def test_wired(self):
        t = (FW / "live.c").read_text()
        self.assertEqual((t.count("call_mem_begin();"), t.count("call_mem_end(")), (2, 2))
        self.assertIn("CONFIG_HEAP_USE_HOOKS=y", (FW.parent / "sdkconfig.defaults").read_text())


if __name__ == "__main__":
    unittest.main()
