"""after camera videos, drawings and alert pulls, PSRAM had no 283 KB piece for the face's read stage (largest
240 KB) and home had no face for 195 s. Frames are rows, so they now unpack through a 32 KB stage, refilled, kept for
good. Byte for byte the same as the old whole-frame reader on every face size, rows crossing the stage's edge, and a
short read leaves the back frame unshown (the loop shows a slot only when its frame read whole)."""
import ctypes, os, pathlib, random, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
SRC = (FW / "sprites.c").read_text()


def fn(head):
    i = SRC.index(head)
    return SRC[i:SRC.index("\n}\n", i) + 3]


HARNESS = r'''
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stddef.h>
#define STAGE_BYTES (32 * 1024)
static uint8_t *s_buf[2];
static uint16_t *s_span[2];
static uint8_t *s_stage;
static const uint8_t *g_src; static size_t g_len, g_pos, g_cut = (size_t)-1;
static size_t rd(int fd, void *dst, size_t n) { (void)fd; if (g_pos + n > g_cut) n = g_cut > g_pos ? g_cut - g_pos : 0;
    if (g_pos + n > g_len) n = g_len - g_pos; memcpy(dst, g_src + g_pos, n); g_pos += n; return n; }
%s
%s
void setup(uint8_t *b0, uint8_t *b1, uint16_t *s0, uint16_t *s1, uint8_t *stage) { s_buf[0]=b0; s_buf[1]=b1; s_span[0]=s0; s_span[1]=s1; s_stage=stage; }
int old_way(const uint8_t *p, size_t len, int slot, int w, int h) { return unpack_rows(p, len, slot, w, h); }
int new_way(const uint8_t *p, size_t len, int slot, int w, int h, size_t cut) { g_src=p; g_len=len; g_pos=0; g_cut=cut;
    return unpack_stream(rd, 0, (uint32_t)len, slot, w, h); }
'''


def frame(w, h, rnd, full_rows=False):
    out = bytearray()
    for y in range(h):
        if full_rows:
            x0, n = 0, w
        else:
            x0 = rnd.randrange(0, w)
            n = rnd.randrange(0, w - x0 + 1) if rnd.random() > 0.1 else 0
        out += x0.to_bytes(2, "little") + n.to_bytes(2, "little") + os.urandom(n * 2)
    return bytes(out)


class Stream(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        decl = "typedef size_t (*stage_read_t)(int fd, void *dst, size_t n);\n"
        c = HARNESS % (fn("static bool unpack_rows(const uint8_t *p, size_t len, int slot, uint16_t w, uint16_t h)\n{"),
                       decl + fn("static bool unpack_stream(stage_read_t rd, int fd, uint32_t len, int slot, uint16_t w, uint16_t h)\n{"))
        (d / "t.c").write_text(c)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))
        cls.L.new_way.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_size_t]
        cls.L.old_way.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int]

    def run_both(self, w, h, frames, cut=None):
        bufs = {}
        for way in ("old", "new"):
            b = [ctypes.create_string_buffer(w * h * 2) for _ in range(2)]
            sp = [(ctypes.c_uint16 * (h * 2))(*([0, w] * h)) for _ in range(2)]
            st = ctypes.create_string_buffer(32 * 1024)
            self.L.setup(b[0], b[1], sp[0], sp[1], st)
            oks = []
            for i, f in enumerate(frames):
                if way == "old":
                    oks.append(self.L.old_way(f, len(f), i & 1, w, h))
                else:
                    oks.append(self.L.new_way(f, len(f), i & 1, w, h, cut if cut is not None and i == len(frames) - 1 else len(f)))
            bufs[way] = ([bytes(x.raw) for x in b], [list(x) for x in sp], oks)
        return bufs

    def test_same_bytes_every_face_size(self):
        rnd = random.Random(7)
        for w, h in ((380, 380), (466, 466), (466, 300), (183, 198)):   # the faces, a full-screen one, a half one, big z
            frames = [frame(w, h, rnd) for _ in range(5)] + [frame(w, h, rnd, full_rows=True)]
            r = self.run_both(w, h, frames)
            self.assertEqual(r["old"][2], r["new"][2])
            self.assertTrue(all(r["new"][2]))
            self.assertEqual(r["old"][0], r["new"][0], (w, h))   # pixels, both buffers
            self.assertEqual(r["old"][1], r["new"][1], (w, h))   # row spans

    def test_rows_cross_the_stage_edge(self):
        # full 466 px rows are 936 bytes: 32768 isn't a multiple, so rows land across every refill
        f = frame(466, 466, random.Random(1), full_rows=True)
        self.assertGreater(len(f), 4 * 32 * 1024)
        r = self.run_both(466, 466, [f])
        self.assertEqual(r["old"][0], r["new"][0])

    def test_short_read_fails(self):
        rnd = random.Random(3)
        f = frame(380, 380, rnd, full_rows=True)
        for cut in (2, 40000, len(f) - 1):
            self.assertFalse(self.run_both(380, 380, [f], cut=cut)["new"][2][-1])


class Wired(unittest.TestCase):
    def test_no_whole_frame_block(self):
        self.assertIn("#define STAGE_BYTES (32 * 1024)", SRC)
        self.assertNotIn("src_read(fd, s_stage, len) == len", SRC)
        self.assertNotIn("read_all(gfd, s_stage, len) == len", SRC)
        self.assertIn("unpack_stream(src_read, fd, len, slot, s_w, s_h)", SRC)
        self.assertIn("unpack_stream(read_all_fn, gfd, len, slot, s_fw, s_fh)", SRC)
        self.assertNotIn("heap_caps_malloc((size_t)s_w * s_h * 2 + s_h * 4", SRC)
        sm = fn("static uint8_t *stage_make(void)\n{")
        self.assertIn("size_t n = STAGE_BYTES;", sm)
        self.assertIn("< 250000) return NULL;", sm)   # retried at most every 250 ms

    def test_player_keeps_it(self):
        i = SRC.index("s_talk_still_dir[0] = 0;   // read again after")
        self.assertNotIn("heap_caps_free(s_stage);", SRC[i:i + 300])

    def test_shown_only_whole(self):   # the back slot is shown only after its frame read whole
        i = SRC.index("unpack_stream(src_read, fd, len, slot, s_w, s_h)")
        tail = SRC[i:i + 6000]
        self.assertLess(tail.index("if (!ok) {"), tail.index("show_slot(slot, first);"))
