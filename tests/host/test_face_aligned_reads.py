"""A face played at 12.4 fps: "card read 77 ms a frame" (26 Dec). Packed frames end anywhere, so the stage's refills
started mid-sector: FatFs read each piece's last sector with a command of its own, and a bounce offset that isn't a
multiple of 4 sent the SD driver to a fresh internal DMA block per read. The home face now reads through
aligned_read: every read() starts on a sector and asks for whole sectors (at most the bounce buffer), the spare bytes
wait for the next call, and a seek starts a sector early. Byte for byte the same stream, also with no bounce buffer,
across seeks and at the file's end; and the face window's lines split read into card, unpack and draw."""
import ctypes, os, pathlib, random, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
SRC = (FW / "sprites.c").read_text()


def fn(head):
    i = SRC.index(head)
    return SRC[i:SRC.index("\n}\n", i) + 3]


def block(a, b):
    i = SRC.index(a)
    return SRC[i:SRC.index(b, i) + len(b)]


HARNESS = r'''
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stddef.h>
#include <sys/types.h>
#define EXT_RAM_BSS_ATTR
#define BOUNCE_BYTES 8192
#define SEEK_SET 0
#define SEEK_CUR 1
#define STAGE_BYTES (32 * 1024)
static uint8_t g_bounce[BOUNCE_BYTES];
static int g_have_bounce = 1;
static uint8_t *bounce_ready(void) { return g_have_bounce ? g_bounce : NULL; }
static const uint8_t *g_file; static size_t g_size; static off_t g_fp;
static int g_bad, g_calls; static long g_log[100000][2];
static ssize_t read(int fd, void *dst, size_t n) { (void)fd;
    if (g_calls < 100000) { g_log[g_calls][0] = (long)g_fp; g_log[g_calls][1] = (long)n; } g_calls++;
    if (g_have_bounce && ((g_fp %% 512) || (n %% 512) || n > BOUNCE_BYTES || dst != g_bounce)) g_bad++;
    size_t k = g_fp >= (off_t)g_size ? 0 : (g_size - g_fp < n ? g_size - g_fp : n);
    memcpy(dst, g_file + g_fp, k); g_fp += k; return (ssize_t)k; }
static off_t lseek(int fd, off_t o, int wh) { (void)fd; g_fp = wh == SEEK_CUR ? g_fp + o : o; return g_fp; }
%s
%s
%s
%s
static uint8_t *s_buf[2]; static uint16_t *s_span[2]; static uint8_t *s_stage;
%s
%s
void file(const uint8_t *p, size_t n, int bounce) { g_file = p; g_size = n; g_fp = 0; g_bad = 0; g_calls = 0; g_have_bounce = bounce; s_ar_fd = -1; }
void seek(long off) { aligned_seek(3, (off_t)off); }
size_t rd(uint8_t *dst, size_t n) { return aligned_read_inner(3, dst, n); }
int bad(void) { return g_bad; }
int calls(void) { return g_calls; }
void setup(uint8_t *b0, uint8_t *b1, uint16_t *s0, uint16_t *s1, uint8_t *st) { s_buf[0]=b0; s_buf[1]=b1; s_span[0]=s0; s_span[1]=s1; s_stage=st; }
static size_t rd_fn(int fd, void *dst, size_t n) { return aligned_read_inner(fd, dst, n); }
int frame_new(int slot, int w, int h) { uint32_t len = 0;
    return rd_fn(3, &len, 4) == 4 && unpack_stream(rd_fn, 3, len, slot, w, h); }
int frame_old(const uint8_t *p, size_t len, int slot, int w, int h) { return unpack_rows(p, len, slot, w, h); }
'''


def packed_frame(w, h, rnd):
    out = bytearray()
    for _ in range(h):
        x0 = rnd.randrange(0, w)
        n = rnd.randrange(0, w - x0 + 1) if rnd.random() > 0.1 else 0
        out += x0.to_bytes(2, "little") + n.to_bytes(2, "little") + os.urandom(n * 2)
    return bytes(out)


class Aligned(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        state = block("#define AR_SECTOR 512", "static int64_t s_card_us;")
        c = HARNESS % (state, fn("static void aligned_seek(int fd, off_t off)\n{"),
                       fn("static size_t aligned_read_inner(int fd, uint8_t *dst, size_t n)\n{"),
                       "typedef size_t (*stage_read_t)(int fd, void *dst, size_t n);\n",
                       fn("static bool unpack_rows(const uint8_t *p, size_t len, int slot, uint16_t w, uint16_t h)\n{"),
                       fn("static bool unpack_stream(stage_read_t rd, int fd, uint32_t len, int slot, uint16_t w, uint16_t h)\n{"))
        (d / "t.c").write_text(c)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        L = cls.L = ctypes.CDLL(str(d / "t.so"))
        L.file.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int]
        L.seek.argtypes = [ctypes.c_long]
        L.rd.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        L.rd.restype = ctypes.c_size_t
        L.frame_old.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int]

    def stream(self, data, bounce, seed):
        """random seeks and request sizes; every byte checked against the file"""
        buf = ctypes.create_string_buffer(70000)
        self.L.file(data, len(data), bounce)
        rnd = random.Random(seed)
        pos = 14
        self.L.seek(pos)
        for _ in range(400):
            if rnd.random() < 0.03:
                pos = rnd.choice([14, 0, rnd.randrange(len(data))])
                self.L.seek(pos)
            n = rnd.choice([4, 1, 2, 511, 512, 513, 8191, 8192, 8193, rnd.randrange(1, 65000)])
            got = self.L.rd(buf, n)
            want = data[pos:pos + n]
            self.assertEqual(got, len(want))
            self.assertEqual(buf.raw[:got], want)
            pos += got

    def test_same_bytes_whole_sectors(self):
        data = os.urandom(3 * 1024 * 1024 + 777)   # ends mid-sector
        for seed in range(4):
            self.stream(data, 1, seed)
            self.assertEqual(self.L.bad(), 0, "a read() off a sector, not whole sectors, or over the bounce buffer")

    def test_same_bytes_without_bounce(self):   # lean (Wi-Fi) or no room: straight in, still the same stream
        data = os.urandom(512 * 1024 + 3)
        for seed in range(3):
            self.stream(data, 0, seed)

    def test_fewer_reads_than_before(self):
        # a loop like that face: 380 x 380, ~136 KB frames; one read() per 8 KB piece, none for odd tails
        rnd = random.Random(5)
        w = h = 380
        frames = [packed_frame(w, h, rnd) for _ in range(6)]
        data = b"PSPR" + bytes(10) + b"".join(len(f).to_bytes(4, "little") + f for f in frames)
        self.L.file(data, len(data), 1)
        b = [ctypes.create_string_buffer(w * h * 2) for _ in range(4)]
        sp = [(ctypes.c_uint16 * (h * 2))(*([0, w] * h)) for _ in range(4)]
        st = ctypes.create_string_buffer(32 * 1024)
        self.L.setup(b[0], b[1], sp[0], sp[1], st)
        self.L.seek(14)
        for i in range(len(frames)):
            self.assertTrue(self.L.frame_new(i & 1, w, h))
        self.assertEqual(self.L.bad(), 0)
        self.assertLessEqual(self.L.calls(), len(data) // 8192 + 2 * len(frames) * 5 + 2)
        # and the pixels match the whole-frame unpacker
        self.L.setup(b[2], b[3], sp[2], sp[3], st)
        for i, f in enumerate(frames):
            self.assertTrue(self.L.frame_old(f, len(f), i & 1, w, h))
        self.assertEqual(b[0].raw, b[2].raw)
        self.assertEqual(b[1].raw, b[3].raw)


class Wired(unittest.TestCase):
    def test_home_face_reads_aligned(self):
        sr = fn("static size_t src_read(int fd, void *dst, size_t n)\n{")
        self.assertIn("if (!s_from_mem) return s_ra_on ? ra_read(dst, n) : aligned_read(fd, dst, n);", sr)   # (or the read-ahead's)
        self.assertIn("aligned_seek(fd, off);", fn("static void src_seek(int fd, off_t off, off_t loop, bool ahead)\n{"))
        self.assertNotIn("lseek(fd, sizeof(h), SEEK_SET);", SRC)
        self.assertIn("static EXT_RAM_BSS_ATTR uint8_t s_aw[AR_SECTOR];", SRC)   # the spare bytes: PSRAM, not internal

    def test_bounce_rules_kept(self):
        b = fn("static uint8_t *bounce_ready(void)")
        self.assertIn("if (s_lean) return NULL;", b)
        self.assertIn("BOUNCE_BYTES, IRAM_BOUNCE_FLOOR))", b)

    def test_split_timing_in_face_window(self):
        self.assertIn('read %d ms" " (card %d, unpack %d, draw %d, ahead %u KB)"', SRC)
        self.assertIn('restart read %d ms (frame 0, %s)" ": card %d ms, unpack %d ms"', SRC)
        i = SRC.index("s_card_us = 0;   // the frame's card time")
        self.assertLess(i, SRC.index("unpack_stream(src_read, fd, len, slot, s_w, s_h)"))
        self.assertLess(SRC.index("int64_t d0 = esp_timer_get_time();"), SRC.index("show_slot(slot, first);"))


if __name__ == "__main__":
    unittest.main()
