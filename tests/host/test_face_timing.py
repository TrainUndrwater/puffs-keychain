"""The home face's timing and frame clock (27 Dec).
- One timing line per loop: read, unpack, box, draw and glass (avg/max ms), late frames and the longest gap.
- Exact pacing: frame k due k * loop_ms / frames after the loop's start (114 frames over 7600 ms took 7524).
- Each frame's changed box stored in the file by sprites_to_sd.py (a table after the frames, header still version 2),
  used by the keychain when the buffer on screen holds the frame before; older files play and compare as before."""
import ctypes, importlib.util, pathlib, random, struct, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
SRC = (FW / "sprites.c").read_text()
LOGIC = FW / "face_pace_logic.h"
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import sprites_to_sd  # noqa: E402


def fn(head):
    i = SRC.index(head)
    return SRC[i:SRC.index("\n}\n", i) + 3]


def player():
    i = SRC.index("static void player_task(void *arg)\n{")
    return SRC[i:SRC.index("\n}\n", i)]


def build(code, name):
    d = pathlib.Path(tempfile.mkdtemp())
    (d / f"{name}.c").write_text(code)
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", f"-I{FW}", "-o", str(d / f"{name}.so"), str(d / f"{name}.c")], check=True)
    return ctypes.CDLL(str(d / f"{name}.so"))


LOGIC_DRIVER = r'''
#include "face_pace_logic.h"
#include <string.h>
uint32_t due(uint32_t k, uint32_t loop, uint32_t n) { return face_due_ms(k, loop, n); }
/* the player's clock: each frame takes work_ms to read and show, then waits for the next one's due time
   (behind: a tick passes and it counts from now), as in player_task. Returns when frame n is due to start. */
uint32_t loop_end(uint32_t loop, uint32_t n, uint32_t work_ms, int exact, uint32_t *longest)
{
    uint32_t now = 0, t0 = 0, iter = 0; *longest = 0;
    uint32_t last = 0;
    for (uint32_t k = 0; k < n; k++) {
        iter = now;
        now += work_ms;                      /* read, unpack, show */
        if (k && now - last > *longest) *longest = now - last;
        last = now;
        if (exact) {
            uint32_t due_t = t0 + face_due_ms(k + 1, loop, n);
            if ((int32_t)(due_t - now) > 0) now = due_t;
            else { now += 1; t0 = now - face_due_ms(k + 1, loop, n); }
        } else {                             /* before: whole-ms periods from each frame's start */
            uint32_t due_t = iter + loop / n;
            if ((int32_t)(due_t - now) > 0) now = due_t; else now += 1;
        }
    }
    return now;
}
int line(char *out, int size, int late, int gap) {
    face_tstat_t t[FT_N]; memset(t, 0, sizeof t);
    face_tstat_add(&t[FT_READ], 3100); face_tstat_add(&t[FT_READ], 12000);
    face_tstat_add(&t[FT_UNPACK], 9000);
    face_tstat_add(&t[FT_BOX], 400);
    face_tstat_add(&t[FT_DRAW], 11200); face_tstat_add(&t[FT_DRAW], 18000);
    face_tstat_add(&t[FT_GLASS], 9800);
    return face_timing_line(out, size, t, late, gap);
}
int line_big(char *out, int size, uint32_t avg_us, uint32_t max_us, int late, int gap) {
    face_tstat_t t[FT_N];
    for (int i = 0; i < FT_N; i++) { t[i].n = 1; t[i].sum_us = avg_us; t[i].max_us = max_us; }
    return face_timing_line(out, size, t, late, gap);
}
int usable(int n, int fr, int other) { return face_box_usable(n, fr, other); }
int boxes_ok(const face_box_t *b, int n, int w, int h) { return face_boxes_ok(b, n, w, h); }
'''


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.L = build(LOGIC_DRIVER, "pace")
        cls.L.loop_end.argtypes = [ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_int, ctypes.POINTER(ctypes.c_uint32)]
        cls.L.loop_end.restype = ctypes.c_uint32
        cls.L.due.restype = ctypes.c_uint32
        cls.L.line_big.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_int, ctypes.c_int]

    def end(self, loop, n, work, exact):
        g = ctypes.c_uint32()
        return self.L.loop_end(loop, n, work, exact, ctypes.byref(g)), g.value

    def test_114_frames_over_7600_ms_end_at_7600(self):
        self.assertEqual(self.end(7600, 114, 5, 0)[0], 7524)   # the old whole-ms period
        self.assertEqual(self.end(7600, 114, 5, 1)[0], 7600)
        self.assertEqual(self.L.due(114, 7600, 114), 7600)
        self.assertEqual(self.L.due(1, 7600, 114), 66)
        self.assertEqual(self.L.due(3, 7600, 114), 200)       # 66, 133, 200: the 2/3 ms spread out
        for n, loop in ((180, 12000), (60, 2600), (75, 15000), (7, 1000)):
            self.assertEqual(self.end(loop, n, 9, 1)[0], loop)

    def test_behind_plays_slower_never_bursts(self):
        end, longest = self.end(7600, 114, 80, 1)   # every frame slower than its 66.7 ms
        self.assertEqual(end, 114 * 81)            # a tick each, counted from now: no catch-up
        self.assertEqual(longest, 81)

    def test_line_has_every_field(self):
        b = ctypes.create_string_buffer(112)
        self.L.line(b, 112, 2, 141)
        s = b.value.decode()
        self.assertEqual(s, "pal: ms avg/max read 7.6/12 unpack 9.0/9 box 0.4/0 draw 14.6/18 glass 9.8/10; 2 late, gap 141")
        self.L.line_big(b, 112, 99900, 999000, 114, 9999)   # a bad loop: 99.9 ms average, 999 ms longest everywhere
        self.assertLess(len(b.value), 112, b.value)        # use_log's line stays whole
        self.assertIn(b"; 114 late, gap 9999", b.value)
        self.L.line_big(b, 112, 9999900, 99999000, 9999, 99999)   # past that it is cut, never overrun
        self.assertEqual(len(b.value), 111)

    def test_box_usable_only_after_the_frame_before(self):
        self.assertTrue(self.L.usable(114, 5, 4))
        self.assertTrue(self.L.usable(114, 0, 113))   # the loop's wrap
        self.assertFalse(self.L.usable(114, 5, 3))    # a skipped frame
        self.assertFalse(self.L.usable(114, 5, -1))   # a still, a fade, an overlay, another file
        self.assertFalse(self.L.usable(114, -1, 4))
        self.assertFalse(self.L.usable(0, 5, 4))      # no table
        self.assertFalse(self.L.usable(114, 114, 113))

    def test_bad_table_refused(self):
        Box = ctypes.c_int16 * 4
        good = (Box * 2)(Box(0, 0, 0, 0), Box(10, 20, 30, 40))
        self.assertTrue(self.L.boxes_ok(good, 2, 466, 466))
        self.assertFalse(self.L.boxes_ok(good, 2, 20, 466))   # past the frame's edge
        bad = (Box * 1)(Box(30, 0, 10, 5))
        self.assertFalse(self.L.boxes_ok(bad, 1, 466, 466))


# The player's file side: boxes_load and stored_box from sprites.c, on the host
PLAYER_HARNESS = r'''
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <sys/types.h>
#include "face_pace_logic.h"
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 1
#define SEEK_SET 0
#define SEEK_END 2
typedef struct { int32_t x1, y1, x2, y2; } lv_area_t;
typedef struct __attribute__((packed)) { char magic[4]; uint8_t version, format; uint16_t w, h, frames, loop_ms; } sprite_hdr_t;
static void *heap_caps_malloc(size_t n, int caps) { (void)caps; return malloc(n); }
static void heap_caps_free(void *p) { free(p); }
static size_t heap_caps_get_largest_free_block(int caps) { (void)caps; return 100 * 1024; }
static void *psram_top_alloc(size_t n) { return malloc(n); }   /* the ring as one piece (27 Dec) */
static const uint8_t *g_file; static size_t g_size; static off_t g_fp;
static ssize_t read(int fd, void *dst, size_t n) { (void)fd; size_t k = g_fp >= (off_t)g_size ? 0 : (g_size - g_fp < n ? g_size - g_fp : n);
    memcpy(dst, g_file + g_fp, k); g_fp += k; return (ssize_t)k; }
static off_t lseek(int fd, off_t o, int wh) { (void)fd; g_fp = wh == SEEK_END ? (off_t)g_size + o : o; return g_fp; }
static uint8_t *s_buf[2];
static face_box_t s_clean[2];
%s
void file(const uint8_t *p, size_t n) { g_file = p; g_size = n; }
long load(const sprite_hdr_t *h) { return (long)boxes_load(3, h); }
int have(void) { return s_boxes != NULL; }
int nboxes(void) { return s_boxes_n; }
void tag(int slot, int fr) { s_fr_tag[slot] = fr + 1; }
void clean(int slot, int x0, int y0, int x1, int y1) { s_clean[slot] = (face_box_t){ x0, y0, x1, y1 }; }
void bufs(int same) { static uint8_t a, b; s_buf[0] = &a; s_buf[1] = same ? &a : &b; }
int box(int slot, int32_t *out) { lv_area_t a = {0}; int r = stored_box(slot, &a); out[0] = a.x1; out[1] = a.y1; out[2] = a.x2; out[3] = a.y2; return r; }
'''


def section(a, b):
    i = SRC.index(a)
    return SRC[i:SRC.index(b, i)]


def frames_file(boxes, n=5, w=40, h=30, table=True):
    hdr = b"PSPR" + struct.pack("<BBHHHH", 2, 0, w, h, n, 1000)
    body = b"".join(struct.pack("<I", 4 * h) + b"\0" * (4 * h) for _ in range(n))
    return hdr, hdr + body + (sprites_to_sd.box_table(boxes) if table else b""), len(hdr) + len(body)


class PlayerSide(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parts = [
            section("static face_box_t *s_boxes;", "static void spans_full(int slot)"),
            fn("static int stored_box(int slot, lv_area_t *box)\n{"),
            fn("static off_t boxes_load(int fd, const sprite_hdr_t *h)\n{"),
        ]
        cls.L = build(PLAYER_HARNESS % "\n".join(parts), "player")
        cls.L.file.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        cls.L.load.argtypes = [ctypes.c_char_p]
        cls.L.load.restype = ctypes.c_long

    def setUp(self):
        self.L.bufs(0)
        for s in (0, 1):
            self.L.clean(s, 0, 0, 0, 0)

    def load(self, data, hdr):
        self.keep = data
        self.L.file(data, len(data))
        return self.L.load(hdr)

    def box(self, slot):
        out = (ctypes.c_int32 * 4)()
        r = self.L.box(slot, out)
        return r, tuple(out)

    def test_table_read_and_frames_end(self):
        boxes = [(0, 0, 40, 30), (2, 3, 10, 12), (0, 0, 0, 0), (5, 5, 6, 6), (1, 1, 39, 29)]
        hdr, data, end = frames_file(boxes)
        self.assertEqual(self.load(data, hdr), end)   # the read-ahead stops where the frames end
        self.assertEqual(self.L.nboxes(), 5)
        self.L.tag(1, 1); self.L.tag(0, 0)
        self.assertEqual(self.box(1), (1, (2, 3, 9, 11)))   # inclusive ends for LVGL
        self.L.tag(0, 2); self.L.tag(1, 1)
        self.assertEqual(self.box(0)[0], 0)                 # nothing changed: nothing redrawn
        self.L.tag(1, 0); self.L.tag(0, 4)
        self.assertEqual(self.box(1), (1, (0, 0, 39, 29)))  # frame 0 after the last (the wrap)

    def test_cleaned_rows_join_the_box(self):
        hdr, data, _ = frames_file([(2, 3, 10, 12)] * 5)
        self.load(data, hdr)
        self.L.tag(0, 0); self.L.tag(1, 1)
        self.L.clean(0, 4, 20, 30, 28)   # the frame on screen had its bottom rows faded here
        self.assertEqual(self.box(1), (1, (2, 3, 29, 27)))

    def test_not_used_unless_the_screen_holds_the_frame_before(self):
        hdr, data, _ = frames_file([(2, 3, 10, 12)] * 5)
        self.load(data, hdr)
        self.L.tag(0, 1); self.L.tag(1, 3)
        self.assertEqual(self.box(1)[0], -1)
        self.L.tag(0, -1)                   # a still / fade / overlay in the buffer on screen
        self.assertEqual(self.box(1)[0], -1)
        self.L.bufs(1)                      # one buffer for both (frames_rebuild's last resort)
        self.L.tag(0, 2)
        self.assertEqual(self.box(1)[0], -1)

    def test_old_files_have_no_table(self):
        hdr, data, _ = frames_file([(0, 0, 0, 0)] * 5, table=False)
        self.assertEqual(self.load(data, hdr), 0)
        self.assertFalse(self.L.have())
        self.L.tag(0, 0); self.L.tag(1, 1)
        self.assertEqual(self.box(1)[0], -1)   # compared as before

    def test_wrong_count_or_bad_box_refused(self):
        hdr, data, _ = frames_file([(0, 0, 0, 0)] * 4)   # a table for 4 frames in a 5-frame file
        self.assertEqual(self.load(data, hdr), 0)
        hdr, data, _ = frames_file([(0, 0, 50, 10)] * 5)  # wider than the frame
        self.assertEqual(self.load(data, hdr), 0)
        self.assertFalse(self.L.have())


class Converter(unittest.TestCase):
    def frames(self, n=6, w=48, h=40, seed=3):
        import numpy as np
        rnd = np.random.default_rng(seed)
        base = rnd.integers(0, 65535, (h, w), dtype=np.uint16)
        out = []
        for i in range(n):
            f = base.copy()
            if i % 3:   # some frames change a patch, one changes nothing
                y, x = 3 * i, 5 * i
                f[y:y + 4, x:x + 7] ^= 0x1234
            out.append(f)
        return out

    def test_boxes_match_a_brute_force_compare(self):
        import numpy as np
        fr = self.frames()
        boxes = sprites_to_sd.change_boxes(iter(fr))
        for i, b in enumerate(boxes):
            d = fr[i] != fr[i - 1]
            if not d.any():
                self.assertEqual(b, (0, 0, 0, 0))
                continue
            ys, xs = np.nonzero(d)
            self.assertEqual(b, (xs.min(), ys.min(), xs.max() + 1, ys.max() + 1))

    def test_round_trip_and_older_readers(self):
        fr = self.frames()
        h, w = fr[0].shape
        body = b"".join(f.astype("<u2").tobytes() for f in fr)
        data = b"PSPR" + struct.pack("<BBHHHH", 1, 0, w, h, len(fr), 1000) + body + sprites_to_sd.box_table(sprites_to_sd.change_boxes(fr))
        self.assertEqual(sprites_to_sd.read_boxes(data), sprites_to_sd.change_boxes(fr))
        self.assertIsNone(sprites_to_sd.read_boxes(data[:14] + body))   # an older file
        self.assertEqual(len(data) - 14 - len(body), 8 * len(fr) + 8)
        # tools that walk the frames by count stop before the table (pals_to_h264.frames)
        spec = importlib.util.spec_from_file_location("p2h", ROOT / "tools" / "pals_to_h264.py")
        try:
            p2h = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(p2h)
        except ImportError:
            self.skipTest("pals_to_h264 needs its own packages")
        got = list(p2h.frames(data))
        self.assertEqual(len(got), len(fr))
        self.assertTrue(all((a == b).all() for a, b in zip(got, fr)))

    def test_dimmed_copy_keeps_the_table(self):
        fr = self.frames(n=3)
        h, w = fr[0].shape
        table = sprites_to_sd.box_table(sprites_to_sd.change_boxes(fr))
        rows = b"".join(struct.pack("<HH", 0, w) + f[y].astype("<u2").tobytes() for f in fr[:1] for y in range(h))
        packed = b"".join(struct.pack("<I", len(rows)) + rows for _ in fr)
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "idle.bin").write_bytes(b"PSPR" + struct.pack("<BBHHHH", 2, 0, w, h, len(fr), 1000) + packed + table)
        out = sprites_to_sd._copy_state(d, "idle", "sleep", dim=0.45).read_bytes()
        self.assertEqual(sprites_to_sd.read_boxes(out), sprites_to_sd.change_boxes(fr))
        self.assertEqual(len(out), (d / "idle.bin").stat().st_size)

    def test_convert_writes_it_after_the_frames(self):
        src = (ROOT / "tools" / "sprites_to_sd.py").read_text()
        self.assertIn("f.write(box_table(change_boxes(cells())))", src)
        self.assertIn("2 if pack else 1, 0, size, size - top, n, loop_ms))", src)   # still version 2 (or 1 raw)
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("needs Pillow (companion/.venv-faces)")
        sheet = Image.new("RGB", (288 * 4, 288))
        for i in range(4):
            sheet.paste((200, 50 + 40 * i, 90), (i * 288 + 100, 120, i * 288 + 140 + 10 * i, 170))
        d = pathlib.Path(tempfile.mkdtemp())
        sp = d / "t-sprites.png"
        sheet.save(sp)
        sprites_to_sd.convert(sp, d, "t", None, keep_fades=True)
        data = (d / "puffs/sprites/t/idle.bin").read_bytes()
        self.assertEqual(data[4], 2)
        boxes = sprites_to_sd.read_boxes(data)
        self.assertEqual(len(boxes), 4)
        self.assertEqual(boxes[1], (100, 120, 150, 170))


class Wired(unittest.TestCase):
    def test_read_hdr_still_takes_versions_1_and_2(self):   # (and 3, 27 Dec: test_face_pal8.py)
        self.assertIn("hdr_kind_ok(h)", fn("static bool read_hdr(const char *pal, sprite_hdr_t *h)\n{"))
        self.assertIn("((h->version == 1 || h->version == 2) && h->format == 0)", fn("static bool hdr_kind_ok(const sprite_hdr_t *h)\n{"))
        self.assertIn("!hdr_kind_ok(h) ||", SRC)   # open_file_wh

    def test_box_from_the_file_first(self):
        s = fn("static void show_slot(int slot, bool all)")
        self.assertIn("int got = stored_box(slot, &box);", s)
        self.assertIn("if (got < 0) got = changed_box(slot, &box);", s)
        p = player()
        self.assertIn("s_ra_end = boxes_load(fileno(f), &h);", p)
        self.assertIn("if (ok && !vid) s_fr_tag[slot] = frame + 1;", p)
        self.assertIn("s_fr_tag[slot] = 0;   // a blend", p)
        self.assertIn("s_fr_tag[slot & 1] = 0;", fn("static void spans_full(int slot)"))   # overlays, stills, the switcher

    def test_read_ahead_stops_at_the_frames_end(self):
        r = fn("static bool ra_fill_once(void)")
        self.assertIn("if (s_ra_end && s_ar_pos >= s_ra_end) aligned_seek(s_ra_fd, s_ra_loop);", r)
        self.assertIn("size_t n = aligned_read(s_ra_fd, s_ra[i], want);", r)

    def test_exact_pacing_in_the_player(self):
        p = player()
        self.assertNotIn("pdMS_TO_TICKS(h.loop_ms / h.frames)", p)
        self.assertIn("TickType_t due = pace_t0 + pdMS_TO_TICKS(face_due_ms(frame, h.loop_ms, h.frames))", p)
        self.assertIn("pace_t0 = t0;", p)

    def test_timing_line_per_loop(self):
        p = player()
        self.assertIn("face_timing_line(line, sizeof(line), s_ft, s_ft_late, s_ft_gap_ms);", p)
        self.assertIn('use_log("%s", line);', p)
        for k in ("FT_READ], s_card_us", "FT_UNPACK], read_us - s_card_us"):
            self.assertIn(k, p)
        self.assertIn("face_tstat_add(&s_ft[FT_BOX]", fn("static void show_slot(int slot, bool all)"))
        cb = fn("static void face_refr_cb(lv_event_t *e)")
        self.assertIn("face_tstat_add(&s_ft[FT_DRAW]", cb)
        self.assertIn("face_tstat_add(&s_ft[FT_GLASS]", cb)
        self.assertIn("lv_display_add_event_cb(lv_display_get_default(), face_refr_cb, LV_EVENT_ALL, NULL)", SRC)
        fw = (FW / "flushwatch.c").read_text()
        self.assertIn("if ((int32_t)(s_done_seq - s_mark_seq) >= 0 && !s_mark_done) s_mark_done = esp_timer_get_time();", fw)


class RingEnd(unittest.TestCase):
    """The read-ahead with a box table after the frames: never hands the table out, and still has frame 0
    read when the loop wraps."""
    @classmethod
    def setUpClass(cls):
        import test_face_read_ahead as ra
        T = ra.Ring
        T.setUpClass.__func__(T)   # builds its library; ours adds a setter for s_ra_end
        d = pathlib.Path(tempfile.mkdtemp())
        src = pathlib.Path(T.L._name).with_suffix(".c").read_text() + "\nvoid set_end(long e) { s_ra_end = (off_t)e; }\n"
        (d / "r.c").write_text(src)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", "-o", str(d / "r.so"), str(d / "r.c")], check=True)
        L = cls.L = ctypes.CDLL(str(d / "r.so"))
        L.file.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        L.seek.argtypes = [ctypes.c_long, ctypes.c_long, ctypes.c_int]
        L.rd.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
        L.rd.restype = ctypes.c_size_t
        L.ahead.restype = ctypes.c_uint
        L.set_end.argtypes = [ctypes.c_long]
        cls.ra = ra

    def test_wraps_before_the_table(self):   # (were the table handed out, frame 0's length would be wrong)
        rnd = random.Random(5)   # (the read-ahead test's file: the reader a block ahead at the wrap)
        frames = [self.ra.packed_frame(380, 380, rnd) for _ in range(5)]
        body = b"".join(len(f).to_bytes(4, "little") + f for f in frames)
        data = b"PSPR" + bytes(10) + body + sprites_to_sd.box_table([(0, 0, 0, 0)] * 5)
        self.keep = data
        L = self.L
        L.drop()
        L.file(data, len(data))
        L.set_end(14 + len(body))
        L.seek(14, 14, 1)
        buf = ctypes.create_string_buffer(400000)
        for loop in range(3):
            if loop:
                L.seek(14, 14, 1)
                self.assertGreater(L.ahead(), 0, "frame 0 read ahead across the wrap")
            for f in frames:
                L.fill(); L.fill(); L.fill()
                self.assertEqual(L.rd(buf, 4), 4)
                self.assertEqual(int.from_bytes(buf.raw[:4], "little"), len(f))
                self.assertEqual(L.rd(buf, len(f)), len(f))
                self.assertEqual(buf.raw[:len(f)], f)
        L.set_end(0)
        L.drop()


if __name__ == "__main__":
    unittest.main()


class CardBus(unittest.TestCase):
    """27 Dec: Pip read ~2.5 MB/s (20 MHz 1-bit speed), so the card's real bus reaches battery.log at mount."""
    def test_bus_logged_both_ways(self):
        b = (FW / "board.c").read_text()
        i = b.index("esp_err_t __wrap_esp_vfs_fat_sdmmc_mount(")
        body = b[i:b.index("\n}\n", i)]
        self.assertIn('use_log("card: bus %d kHz, %d-bit", (*card)->real_freq_khz, 1 << (*card)->log_bus_width);', body)
        self.assertIn('use_log("card: bus %d kHz, %d-bit (40 MHz failed: %s)"', body)
        self.assertIn('use_log("card: mount failed at 40 MHz', body)
        self.assertIn('#include "use_log.h"', b)
