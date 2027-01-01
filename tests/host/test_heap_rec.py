"""31 Dec: PSRAM's largest free piece shrank talk after talk, and a made-up replay turned on 16 bytes of layout. The real order of
takes and frees goes in the log (heap_rec.c) and comes back as a list (tools/heap_rec_read.py): here a made-up talk through both."""
import importlib.util
import pathlib
import random
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
spec = importlib.util.spec_from_file_location("heap_rec_read", ROOT / "tools" / "heap_rec_read.py")
read = importlib.util.module_from_spec(spec)
spec.loader.exec_module(read)

# stdin: "op ms addr size" lines (a take, f free, h hole, m mark, w who, . fold); stdout: the log's lines
C = r'''
#include "heap_rec.h"
#include <stdio.h>
#include <string.h>
static hr_t r;
int main(void) {
    char op = 0, l[176]; unsigned ms, at, size;
    _Static_assert(sizeof(hr_t) <= 32 * 1024, "32 KB");
    hr_init(&r); hr_from(&r, 0x3C761234);
    int t = hr_task(&r, &r, "lvgl");
    while (scanf(" %c %u %x %u", &op, &ms, &at, &size) == 4) {
        if (op == 'a') hr_alloc(&r, ms, at, size, t);
        if (op == 'c') { uint32_t pc[HR_PC] = { size, 0x40380000, 0x423FFFFE }; hr_from_code(&r, at, pc); }
        if (op == 'q') { int k = hr_code(&r, at, l, sizeof(l)); printf("code %d%s\n", k, l); }
        if (op == 'f') hr_free(&r, ms, at, size);
        if (op == 'h') hr_hole(&r, ms, at, size);
        if (op == 'm') hr_mark(&r, ms, (int)size);
        if (op == 'w') { const char *w = hr_who(&r, at); printf("who %s\n", w ? w : "-"); }
        if (op == '.' || op == 'm') { int n, h = hr_swap(&r, &n); hr_fold(&r, h, n); }
    }
    int n = hr_lines(&r);
    printf("x hr 1 heap 3c761234 to 3cc00000, base %x, own 3cb00000+%u, 9000 ms, talk over at 5000, %d lines\n", (unsigned)r.base, (unsigned)sizeof(r), n);
    printf("x hr 2 big %d, again %u, lost %u takes %u frees from %u ms; small %d of %d00 ms, lost %u\n", r.n, r.again, r.lost_a, r.lost_f,
           (unsigned)r.lost_ms, r.sum_n, r.step, r.lost_sum);
    for (int i = 0; i < n; i++) { hr_line(&r, i, l, sizeof(l)); printf("2026-12-31 14:12:00 +12345s %s\n", l); }
    return 0;
}
'''
B = 0x3C760000


class HeapRec(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = tempfile.TemporaryDirectory()
        p = pathlib.Path(cls.d.name)
        (p / "t.c").write_text(C)
        cls.exe = str(p / "t")
        subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-I", str(FW), "-o", cls.exe, str(p / "t.c"),
                        str(FW / "heap_rec.c")], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.d.cleanup()

    def run_(self, ev):
        text = "".join("%s %d %x %d\n" % e for e in ev)
        return subprocess.run([self.exe], input=text, capture_output=True, text=True, check=True).stdout.splitlines()

    def test_order_comes_back(self):
        a, b = B + 0x12340, B + 0x7FFFF0
        ev = [("h", 0, a, 896 * 1024), ("m", 0, 0, 1), ("a", 5, a, 32768), ("a", 130, B + 0x20010, 52), ("a", 140, B + 0x20050, 100),
              ("f", 180, B + 0x20010, 52), ("w", 0, B + 0x20050, 0), ("w", 0, B + 0x20010, 0), ("a", 250, b, 8192), ("f", 260, a, 32768),
              ("f", 270, B + 0x500, 9216), ("m", 5000, 0, 2), ("m", 9000, 0, 3), ("h", 9000, a, 192 * 1024)]
        out = self.run_(ev)
        self.assertEqual([x for x in out if x.startswith("who")], ["who lvgl", "who -"])
        t, = read.talks(out)
        self.assertEqual((t["missing"], t["base"]), ([], B))
        self.assertEqual(read.replay(t), [
            (0, "hole", 0x12340, 896 * 1024), (0, "start", 0, 0), (5, "alloc", 0x12340, 32768), (100, "small", 0x20000, 100, 2, 1, 100),
            (250, "alloc", 0x7FFFF0, 8192), (260, "free", 0x12340, 32768), (270, "free", 0x500, 9216), (5000, "end", 0, 0),
            (9000, "last", 0, 0), (9000, "endhole", 0x12340, 192 * 1024)])

    def test_the_same_piece_each_frame_is_kept_once(self):
        ev = [("m", 0, 0, 1)]
        for i in range(1000):
            ev += [("a", 10 * i, B + 0x4000, 8192), ("f", 10 * i + 5, B + 0x4000, 8192)]
        t, = read.talks(self.run_(ev))
        self.assertEqual((t["n"], t["lost"][:2]), (4, (0, 0)))
        got = [e[1] for e in read.replay(t)[1:]]
        self.assertEqual(got, ["alloc", "free"] * 1000)

    def test_a_full_one_says_what_it_dropped_and_keeps_room_for_after(self):
        rnd = random.Random(1)
        ev, net = [("m", 0, 0, 1)], 0
        for i in range(60000):   # 60 s: many small ones over 40 regions, more big ones than fit
            size = rnd.choice([-1, 1]) * rnd.randrange(16, 2000, 4)
            net += size
            ev.append(("a" if size > 0 else "f", i, B + rnd.randrange(40) * 65536 + rnd.randrange(0, 65000, 4), abs(size)))
            if i % 100 == 0:
                ev.append(("a", i, B + i * 64, 8192))
            if i % 2000 == 0:
                ev.append((".", 0, 0, 0))
        ev += [("m", 60000, 0, 2), ("a", 61000, B + 64, 9000), ("m", 85000, 0, 3), ("h", 85000, B + 128, 70000)]
        out = self.run_(ev)
        self.assertLessEqual(len(out), 58)
        self.assertLess(max(map(len, out)), 199)   # batlog drops one of 200 and more at its buffer's end
        t, = read.talks(out)
        got = read.replay(t)
        self.assertEqual(t["missing"], [])
        kept = sum(e[1] == "alloc" for e in got)
        self.assertEqual(kept + t["lost"][0], 601)
        self.assertGreater(t["lost"][0], 0)
        self.assertEqual([e[0] for e in got if e[1] == "lost"], [t["lost"][2]])
        self.assertIn((61000, "alloc", 64, 9000), got)
        self.assertEqual(got[-1], (85000, "endhole", 128, 70000))
        if not t["lost_small"]:
            self.assertEqual(sum(e[3] for e in got if e[1] == "small"), net)

    def test_who_asked(self):
        a, b, g = B + 0x100, B + 0x7FFFF0, B + 0x2000
        q = lambda p: ("q", 0, p, 0)   # noqa: E731
        ev = [("a", 1, a, 52), ("c", 1, a, 0x42012346), ("a", 1, b, 12800), ("c", 1, b, 0x42000002), q(a), q(b), q(g), ("c", 1, g, 0x42000002), q(g),
              ("f", 2, a, 52), q(a), ("a", 3, a, 60), q(a), ("f", 4, b, 12800), q(b)]
        self.assertEqual([x for x in self.run_(ev) if x.startswith("code")], ["code 2 42012346 423ffffe", "code 2 42000002 423ffffe", "code 0", "code 0",
                                                                             "code 0", "code 0", "code 0"])   # (IRAM's left out; one freed or not said: none)

    def test_the_two_worst_places_are_named(self):
        c = (FW / "call_mem.c").read_text()
        code = c[c.index("// Small blocks that stand"):c.index("static void rec_stop(void)")]
        head = r"""
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "heap_rec.h"
#define MALLOC_CAP_SPIRAM 0
typedef struct { intptr_t start, end; } walker_heap_into_t;
typedef struct { void *ptr; size_t size; bool used; } walker_block_info_t;
static uint32_t mem[1 << 20];   // 4 MB
#define portENTER_CRITICAL(m) (void)0
#define portEXIT_CRITICAL(m) (void)0
static struct { void *p; uint32_t pc[HR_PC]; } s_stood[4];
#define STOOD(x) (&s_stood[(x) == (uintptr_t)mem + (uintptr_t)B[1].at ? 1 : 0])
static int s_near_n; static char s_stand[2][168];
static struct { int at, size; bool used; } B[] = { { 0, 300 << 10, 0 }, { 0, 144, 1 }, { 0, 80, 0 }, { 0, 100, 1 }, { 0, 500 << 10, 0 }, { 0, 200 << 10, 1 },
    { 0, 900 << 10, 0 }, { 0, 12800, 1 }, { 0, 200 << 10, 0 }, { 0, 48, 1 }, { 0, 40 << 10, 0 } };
#define N (int)(sizeof(B) / sizeof(B[0]))
static bool mem_in_program(unsigned w) { (void)w; return false; }
static void heap_caps_walk(int caps, bool (*cb)(walker_heap_into_t, walker_block_info_t, void *), void *u) {
    (void)caps; walker_heap_into_t h = { 0, 0 };
    for (int i = 0; i < N; i++) if (!cb(h, (walker_block_info_t){ (char *)mem + B[i].at, (size_t)B[i].size, B[i].used }, u)) return; }
"""
        main = r"""
int main(void) {
    static hr_t r; char l[176]; hr_init(&r); r.base = (uintptr_t)mem;
    for (int i = 1; i < N; i++) B[i].at = B[i - 1].at + B[i - 1].size + 16;
    uint32_t pc[HR_PC] = { 0x42010000, 0x42020000, 0x42030000 };
    hr_alloc(&r, 5, r.base + (uintptr_t)B[7].at, 12800, hr_task(&r, &r, "palprep")); hr_from_code(&r, r.base + (uintptr_t)B[7].at, pc);
    s_stood[1].p = (char *)mem + B[1].at; s_stood[1].pc[0] = 0x420abcde;   // taken before the talk, and noted
    stand_lines(&r);
    for (int i = 0; i < s_near_n; i++) { near_line(&r, i, l, sizeof(l)); puts(l); }
    return 0; }
"""
        with tempfile.TemporaryDirectory() as d:
            p = pathlib.Path(d)
            (p / "n.c").write_text(head + ("#ifdef __linux__\nsize_t strlcpy(char *, const char *, size_t);\n#endif\n") + code + main)
            subprocess.run(["cc", "-Wall", "-Wno-format", "-Werror", "-fsanitize=address,undefined", "-I", str(FW), "-o", d + "/n", str(p / "n.c"), str(FW / "heap_rec.c")], check=True)
            out = subprocess.run([d + "/n"], capture_output=True, text=True, check=True).stdout.splitlines()
        import re
        self.assertEqual([re.sub(r" at [0-9a-f]+", "", x) for x in out], [
            "hr n0 300|500 KB apart: 144 B, -: from before 420abcde", "hr n1 300|500 KB apart: 100 B, -: from before",
            "hr n2 900|200 KB apart: 12800 B, palprep: 42010000 42020000 42030000"])
        t = read.talks(["x hr 1 heap 3c761234 to 3cc00000, base 3c760000, own 3cb00000+9, 9000 ms, talk over at 5000, 0 lines"] + out)[0]
        self.assertEqual(len(t["near"]), 3)

    def test_wired(self):
        c, main, mk = ((FW / n).read_text() for n in ("call_mem.c", "main.c", "CMakeLists.txt"))
        for f in ("malloc", "aligned_alloc_offs", "realloc", "free"):
            self.assertIn("IRAM_ATTR __wrap_multi_heap_%s(" % f, c)
            self.assertIn("--wrap=multi_heap_%s\"" % f, mk)
        self.assertIn('"heap_rec.c"', mk)
        self.assertIn("call_mem_poll(batlog);", main)
        self.assertEqual(c.count("s_span = 0;"), 0)     # what stands is noted outside talks too
        self.assertIn("if (!s_rec) return;", c)
        self.assertLess(main.index("call_mem_boot(true);"), main.index("call_mem_boot(false);"))
        b = c[c.index("rec_note(void *p, bool free)\n"):c.index("#define SEEN(p)")]
        self.assertNotIn("use_log", b)
        self.assertNotIn("alloc(MALLOC", b)


    def test_the_large_heap_is_the_one_noted(self):
        c = (pathlib.Path(__file__).resolve().parents[2] / "firmware/main/call_mem.c").read_text()
        for cb in ("static bool holes_cb(", "static bool span_cb("):
            f = c[c.index(cb):]
            self.assertLess(f.index("heap.end - heap.start < CALL_REC_HEAP"), f.index("heap.start;"), cb)


if __name__ == "__main__":
    unittest.main()
