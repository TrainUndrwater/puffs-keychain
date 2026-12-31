"""A face after the aligned reads: 14.7 s for a 13.5 s loop, card 45-85 ms and unpack 17-44 ms back to back (26 Dec).
A reader task on core 0 reads the face file ahead into four separate 32 KB PSRAM blocks while the player unpacks
from them (unpack_ring, no stage copy). Here the ring's logic runs on the host with the reader stepped in place of
the task: bytes in order across block ends and loop wraps (a restart finds frame 0 already read), never more than
four blocks, a seek elsewhere starts again, a stale player stops the reader, a lend frees the blocks and the face
reads on from its place, and the pixels match the whole-frame unpacker. Plus the wiring in the player."""
import ctypes, os, pathlib, random, re, subprocess, tempfile, unittest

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
#include <stdlib.h>
#include <stddef.h>
#include <sys/types.h>
#define EXT_RAM_BSS_ATTR
#define BOUNCE_BYTES 8192
#define SEEK_SET 0
#define SEEK_CUR 1
#define MALLOC_CAP_SPIRAM 1
#define portMAX_DELAY 0
#define pdPASS 1
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
typedef void *SemaphoreHandle_t; typedef void *TaskHandle_t;
static int64_t g_now = 1000000;
static int64_t esp_timer_get_time(void) { return g_now; }
static int g_locked, g_hung;   /* one thread here: a plain mutex taken while held would never come back (g_hung) */
static int xSemaphoreTake(SemaphoreHandle_t m, int t) { (void)t; if (g_locked || m != (void *)1) g_hung++; g_locked++; return 1; }
static int xSemaphoreGive(SemaphoreHandle_t m) { (void)m; g_locked--; return 1; }
static int xSemaphoreTakeRecursive(SemaphoreHandle_t m, int t) { (void)t; if (m != (void *)3) g_hung++; g_locked++; return 1; }
static int xSemaphoreGiveRecursive(SemaphoreHandle_t m) { (void)m; g_locked--; return 1; }
static SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (void *)1; }
static SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) { return (void *)3; }
static TaskHandle_t xTaskGetCurrentTaskHandle(void) { return NULL; }
static void xTaskNotifyGive(TaskHandle_t t) { (void)t; }
static int g_allocs, g_room = -1;   /* how many more asks succeed; -1: all */
static void *heap_caps_malloc(size_t n, int caps) { (void)caps; if (!g_room) return NULL; if (g_room > 0) g_room--; g_allocs++; return malloc(n); }
static void heap_caps_free(void *p) { if (p) g_allocs--; free(p); }
static size_t g_free = 100 * 1024;   /* PSRAM free: little by default, so the ring keeps 4 blocks */
static size_t heap_caps_get_free_size(int caps) { (void)caps; return g_free; }
static size_t heap_caps_get_largest_free_block(int caps) { (void)caps; return g_free; }
static void *psram_top_alloc(size_t n) { if (g_room >= 0) return NULL; g_allocs++; return malloc(n); }   /* the ring as one piece (27 Dec) */
static int xTaskCreatePinnedToCoreWithCaps(void (*f)(void *), const char *n, int st, void *a, int pr, TaskHandle_t *h, int core, int caps)
    { (void)f; (void)n; (void)st; (void)a; (void)pr; (void)core; (void)caps; *h = (void *)2; return pdPASS; }
static volatile bool s_paused, s_close_req;
static volatile int s_rd_now; static volatile uint32_t s_rd_n, s_rd_max_ms, s_rd_kb;
static uint8_t g_bounce[BOUNCE_BYTES];
static uint8_t *bounce_ready(void) { return g_bounce; }
static const uint8_t *g_file; static size_t g_size; static off_t g_fp; static int g_bad;
static ssize_t read(int fd, void *dst, size_t n) { (void)fd;
    if ((g_fp %% 512) || (n %% 512) || n > BOUNCE_BYTES) g_bad++;
    size_t k = g_fp >= (off_t)g_size ? 0 : (g_size - g_fp < n ? g_size - g_fp : n);
    memcpy(dst, g_file + g_fp, k); g_fp += k; return (ssize_t)k; }
static off_t lseek(int fd, off_t o, int wh) { (void)fd; g_fp = wh == SEEK_CUR ? g_fp + o : o; return g_fp; }
static bool ra_fill_once(void);
static int g_max_held;
static uint32_t ulTaskNotifyTake(int c, int t) { (void)c; g_now += t * 1000; ra_fill_once(); return 0; }   /* the reader runs while the player waits */
static uint8_t *s_buf[2]; static uint16_t *s_span[2];
%s
'''

DRIVER = r'''
void file(const uint8_t *p, size_t n) { g_file = p; g_size = n; g_fp = 0; g_bad = 0; s_ar_fd = -1; }
void seek(long off, long loop, int ahead) { src_seek(3, (off_t)off, (off_t)loop, ahead); }
size_t rd(uint8_t *dst, size_t n) { return s_ra_on ? ra_read(dst, n) : aligned_read(3, dst, n); }
int fill(void) { int r = ra_fill_once(); int held = (int)(s_ra_tail - s_ra_head); if (held > g_max_held) g_max_held = held; return r; }
int max_held(void) { return g_max_held; }
int on(void) { return s_ra_on; }
unsigned ahead(void) { return ra_ahead_kb(); }
int bad(void) { return g_bad; }
int allocs(void) { return g_allocs; }
void psram_free_kb(long kb) { g_free = (size_t)kb * 1024; }
int ring_n(void) { return s_ra_n; }
int blocks(void) { int n = 0; for (int i = 0; i < RA_BLOCKS; i++) n += s_ra[i] != NULL; return n; }
void tick(long ms) { g_now += ms * 1000; }
void set_lend(int v) { s_lend = v; }
void drop(void) { ra_free(); }
void detach(void) { ra_detach(3); }
int locked(void) { return g_locked; }
int hung(void) { return g_hung; }
void room(int n) { g_room = n; }
void setup(uint8_t *b0, uint8_t *b1, uint16_t *s0, uint16_t *s1) { s_buf[0]=b0; s_buf[1]=b1; s_span[0]=s0; s_span[1]=s1; }
int frame_ring(int slot, int w, int h) { uint32_t len = 0; return rd((uint8_t *)&len, 4) == 4 && unpack_ring(len, slot, w, h); }
int frame_old(const uint8_t *p, size_t len, int slot, int w, int h) { return unpack_rows(p, len, slot, w, h); }
'''


def packed_frame(w, h, rnd):
    out = bytearray()
    for _ in range(h):
        x0 = rnd.randrange(0, w)
        n = rnd.randrange(0, w - x0 + 1) if rnd.random() > 0.1 else 0
        out += x0.to_bytes(2, "little") + n.to_bytes(2, "little") + os.urandom(n * 2)
    return bytes(out)


class Ring(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        parts = [
            block("static SemaphoreHandle_t s_card_mu;", "static void card_unlock(void) { if (s_card_mu) xSemaphoreGiveRecursive(s_card_mu); }"),
            block("#define AR_SECTOR 512", "static int64_t s_card_us;"),
            fn("static void aligned_seek(int fd, off_t off)\n{"),
            fn("static size_t aligned_read_inner(int fd, uint8_t *dst, size_t n)\n{"),
            fn("static size_t aligned_read(int fd, void *dst, size_t n)"),
            block("#define RA_BLOCKS 6", "static unsigned ra_ahead_kb(void)") + fn("static unsigned ra_ahead_kb(void)")[len("static unsigned ra_ahead_kb(void)"):],
            fn("static bool unpack_rows(const uint8_t *p, size_t len, int slot, uint16_t w, uint16_t h)\n{"),
            fn("static bool unpack_ring(uint32_t len, int slot, uint16_t w, uint16_t h)\n{"),
        ]
        c = HARNESS % "\n".join(parts) + DRIVER
        (d / "t.c").write_text(c)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        L = cls.L = ctypes.CDLL(str(d / "t.so"))
        L.file.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        L.seek.argtypes = [ctypes.c_long, ctypes.c_long, ctypes.c_int]
        L.rd.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        L.rd.restype = ctypes.c_size_t
        L.tick.argtypes = [ctypes.c_long]
        L.ahead.restype = ctypes.c_uint
        L.frame_old.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int]

    def setUp(self):
        self.L.drop()
        self.L.set_lend(0)
        self.L.room(-1)

    def tearDown(self):
        self.assertEqual((self.L.hung(), self.L.locked()), (0, 0))   # never taken while held as a plain lock, always given back

    def test_no_room_for_the_ring(self):
        """31 Dec: PSRAM's largest piece at 61 KB, the fourth block didn't fit: the player hung in its own lock, home lost
        its face and every later drawing found no room. Now the face reads on straight from the card."""
        _, data = self.frames_file()
        for fit in range(4):
            self.L.file(data, len(data))
            held = self.L.allocs()
            self.L.room(fit)
            self.L.seek(14, 14, 1)
            self.assertEqual((self.L.hung(), self.L.locked(), self.L.on(), self.L.blocks()), (0, 0, 0, 0), fit)
            self.assertEqual(self.L.allocs(), held, fit)   # what did fit went back
            out = ctypes.create_string_buffer(5000)
            self.assertEqual(self.L.rd(out, 5000), 5000)
            self.assertEqual(out.raw, data[14:5014])

    def frames_file(self, n=5, w=380, h=380, seed=5):
        rnd = random.Random(seed)
        frames = [packed_frame(w, h, rnd) for _ in range(n)]
        data = b"PSPR" + bytes(10) + b"".join(len(f).to_bytes(4, "little") + f for f in frames)
        return frames, data

    def read_frames(self, data, frames, loops):
        buf = ctypes.create_string_buffer(400000)
        self.L.file(data, len(data))
        self.L.seek(14, 14, 1)
        for loop in range(loops):
            if loop:
                self.L.seek(14, 14, 1)   # the loop's restart: the ring is already there
                self.assertGreater(self.L.ahead(), 0, "frame 0 should be read ahead across the wrap")
            for f in frames:
                for _ in range(2):
                    self.L.fill()   # the reader gets a little ahead between frames
                self.assertEqual(self.L.rd(buf, 4), 4)
                self.assertEqual(int.from_bytes(buf.raw[:4], "little"), len(f))
                self.assertEqual(self.L.rd(buf, len(f)), len(f))
                self.assertEqual(buf.raw[:len(f)], f)

    def test_order_and_wrap(self):
        frames, data = self.frames_file()
        self.read_frames(data, frames, loops=3)
        self.assertTrue(self.L.on())
        self.assertEqual(self.L.bad(), 0, "the reader's reads are whole sectors")
        self.assertLessEqual(self.L.max_held(), 4)
        self.assertEqual(self.L.blocks(), 4)
        self.assertEqual(self.L.locked(), 0)

    def test_never_more_than_four_blocks(self):
        frames, data = self.frames_file()
        self.L.file(data, len(data))
        self.L.seek(14, 14, 1)
        for _ in range(20):
            self.L.fill()
        self.assertLessEqual(self.L.max_held(), 4)
        self.assertEqual(self.L.ahead(), 128)

    def test_six_blocks_only_with_psram_to_spare(self):
        frames, data = self.frames_file()
        self.L.file(data, len(data))
        self.L.psram_free_kb(2000)   # room: 6 blocks, 192 KB ahead
        try:
            self.L.seek(14, 14, 1)
            for _ in range(30):
                self.L.fill()
            self.assertEqual(self.L.blocks(), 6)
            self.assertEqual(self.L.ahead(), 192)
        finally:
            self.L.psram_free_kb(100)

    def test_seek_elsewhere_resets(self):
        _, data = self.frames_file()
        self.L.file(data, len(data))
        self.L.seek(14, 14, 1)
        for _ in range(4):
            self.L.fill()
        self.L.seek(100003, 14, 1)
        self.assertEqual(self.L.ahead(), 0)
        buf = ctypes.create_string_buffer(5000)
        self.assertEqual(self.L.rd(buf, 5000), 5000)
        self.assertEqual(buf.raw, data[100003:105003])

    def test_stale_player_stops_the_reader(self):   # a hold, a call, a clip: no frames taken, no reads
        _, data = self.frames_file()
        self.L.file(data, len(data))
        self.L.seek(14, 14, 1)
        self.L.tick(1000)
        self.assertEqual(self.L.fill(), 0)
        self.assertEqual(self.L.ahead(), 0)

    def test_lend_frees_and_the_face_reads_on(self):
        frames, data = self.frames_file()
        buf = ctypes.create_string_buffer(400000)
        self.L.file(data, len(data))
        self.L.seek(14, 14, 1)
        self.L.fill()
        self.assertEqual(self.L.rd(buf, 4 + len(frames[0])), 4 + len(frames[0]))
        self.L.detach()
        self.L.drop()   # the Pals picker / a lend
        self.assertEqual(self.L.blocks(), 0)
        self.assertEqual(self.L.allocs(), 0)
        self.assertFalse(self.L.on())
        n = 4 + len(frames[1])
        self.assertEqual(self.L.rd(buf, n), n)   # straight aligned reads, from the player's place
        self.assertEqual(buf.raw[:n], data[18 + len(frames[0]):18 + len(frames[0]) + n])
        self.L.set_lend(1)
        self.L.seek(14, 14, 1)   # lent: a restart doesn't take the blocks again
        self.assertEqual(self.L.blocks(), 0)
        self.assertFalse(self.L.on())

    def test_pixels_match_the_whole_frame_unpacker(self):
        w = h = 380
        frames, data = self.frames_file(n=4, w=w, h=h, seed=9)
        b = [ctypes.create_string_buffer(w * h * 2) for _ in range(4)]
        sp = [(ctypes.c_uint16 * (h * 2))(*([0, w] * h)) for _ in range(4)]
        self.L.file(data, len(data))
        self.L.setup(b[0], b[1], sp[0], sp[1])
        self.L.seek(14, 14, 1)
        for loop in range(2):
            if loop:
                self.L.seek(14, 14, 1)
            for i in range(len(frames)):
                self.L.fill()
                self.assertTrue(self.L.frame_ring(i & 1, w, h))
        self.L.setup(b[2], b[3], sp[2], sp[3])
        for loop in range(2):
            for i, f in enumerate(frames):
                self.assertTrue(self.L.frame_old(f, len(f), i & 1, w, h))
        self.assertEqual(b[0].raw, b[2].raw)
        self.assertEqual(b[1].raw, b[3].raw)


class Wired(unittest.TestCase):
    def player(self):
        i = SRC.index("static void player_task(void *arg)\n{")
        return SRC[i:SRC.index("\n}\n", i)]

    def test_reader_task_psram_core0(self):
        self.assertIn('xTaskCreatePinnedToCoreWithCaps(ra_task, "face_rd", 4096, NULL, 3, &s_ra_task, 0, MALLOC_CAP_SPIRAM)', SRC)
        self.assertIn("#define RA_BLOCKS 6", SRC)
        self.assertIn("#define RA_MIN 4", SRC)
        self.assertIn("#define RA_SPARE_KB 400", SRC)
        self.assertIn("#define RA_BLOCK (32 * 1024)", SRC)
        self.assertIn("heap_caps_malloc(RA_BLOCK, MALLOC_CAP_SPIRAM)", SRC)   # separate blocks, PSRAM

    def test_ring_stops_before_every_close(self):
        p = self.player()
        for m in re.finditer(r"fclose\(f\)", p):
            self.assertIn("ra_stop();", p[max(0, m.start() - 120):m.start()], p[m.start() - 120:m.start() + 20])

    def test_freed_when_lent_or_resized(self):
        self.assertIn("ra_free();", fn("static void frames_release(void)\n{"))
        self.assertIn("ra_free();", fn("static bool resize_buffers(int nw, int nh)\n{"))
        self.assertIn("if ((s_lend || s_ra_drop) && s_ra[0]) {", SRC)
        self.assertIn("if (ahead && !s_lend && !s_ra_drop && (s_ra[0] || ra_make())) {", SRC)

    def test_bounce_freed_only_under_the_lock(self):
        for m in re.finditer(r"heap_caps_free\(bounce\);", SRC):
            self.assertIn("card_lock();", SRC[m.start() - 200:m.start()])
        rb = fn("static size_t read_all_b(int fd, uint8_t *dst, size_t n, bool use_bounce)\n{")
        self.assertIn("if (use_bounce) card_lock();", rb)

    def test_player_uses_it(self):
        self.assertIn("src_seek(fd, at, sizeof(h) + s_p8_len, !vid && !s_from_mem && h.frames > 1);", SRC)   # at: the header's end, or a pick's start=N (27 Dec)
        self.assertIn("(s_ra_on && !s_from_mem ? unpack_ring(len, slot, s_w, s_h) : unpack_stream(src_read, fd, len, slot, s_w, s_h))", SRC)
        self.assertIn("return s_ra_on ? ra_read(dst, n) : aligned_read(fd, dst, n);", fn("static size_t src_read(int fd, void *dst, size_t n)\n{"))
        self.assertIn('draw %d, ahead %u KB)"', SRC)


if __name__ == "__main__":
    unittest.main()
