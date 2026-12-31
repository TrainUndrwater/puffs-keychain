"""Version 3 faces (27 Dec): 8-bit indexed frames, half the card bytes of version 2 (the card was the face's
bottleneck: Pip's 164 KB frames took 37-65 ms to read). tools/sprites_to_sd.py --pal8 writes them: per band of 64
rows a palette of up to 256 RGB565 colours shared by every frame, then version 2's rows with a byte a pixel, then the
box table. The keychain looks each index up in its row's band palette (face_pal8.h, sprites.c). Made-up faces only:
a round trip through the writer and a Python model of the unpack, the keychain's C unpack on the same bytes, the
size against version 2, and the firmware's wiring."""
import ctypes
import io
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
SRC = (FW / "sprites.c").read_text()
TOOL = (ROOT / "tools" / "sprites_to_sd.py").read_text()
sys.path.insert(0, str(ROOT / "tools"))
import sprites_to_sd as t  # noqa: E402


def fn(head):
    i = SRC.index(head)
    return SRC[i:SRC.index("\n}\n", i) + 3]


def face(n=6, w=72, h=150, seed=5):
    """A made-up pal: a shaded blob on black (smooth gradients plus some noise, more colours than a palette holds),
    swaying a pixel or two a frame, with a dark row and black inside some spans."""
    rnd = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:h, 0:w]
    out = []
    for i in range(n):
        cx, cy = w / 2 + 2 * np.sin(i), h / 2 + np.cos(i)
        r = np.hypot((xx - cx) / (w * 0.42), (yy - cy) / (h * 0.45))
        img = np.zeros((h, w, 3), np.float32)
        img[..., 0] = 60 + 180 * yy / h
        img[..., 1] = 40 + 150 * xx / w
        img[..., 2] = 120 + 100 * np.sin(xx / 7 + yy / 11 + i / 3)
        img += rnd.normal(0, 6, img.shape)
        img[r > 1] = 0
        img[40, :] = 0                      # a dark row
        img[70:74, int(cx) - 2:int(cx) + 2] = 0   # black inside the span
        out.append(np.clip(img, 0, 255).astype(np.uint8))
    return out


def write_v3(frames, band_rows=64, loop_ms=1000):
    h, w, _ = frames[0].shape
    f = io.BytesIO()
    pals = t.write_pal8(f, lambda: iter(frames), w, h, len(frames), loop_ms, band_rows)
    return f.getvalue(), pals


def unpack_v3(data):
    """The keychain's unpack, modelled: (header, frames as h x w RGB565 arrays)."""
    magic, ver, fmt, w, h, n, loop_ms = struct.unpack_from("<4sBBHHHH", data, 0)
    assert (magic, ver, fmt) == (b"PSPR", 3, 1)
    band_rows, bands = struct.unpack_from("<HB", data, 14)
    o, pals = 17, []
    for _ in range(bands):
        k = struct.unpack_from("<H", data, o)[0]
        pals.append(np.frombuffer(data, "<u2", k, o + 2))
        o += 2 + 2 * k
    frames, spans = [], []
    for _ in range(n):
        size = struct.unpack_from("<I", data, o)[0]
        o += 4
        end, fr = o + size, np.zeros((h, w), np.uint16)
        spans.append([])
        for y in range(h):
            x0, cnt = struct.unpack_from("<HH", data, o)
            spans[-1].append((x0, x0 + cnt) if cnt else (0, 0))
            o += 4
            fr[y, x0:x0 + cnt] = pals[y // band_rows][np.frombuffer(data, np.uint8, cnt, o)]
            o += cnt
        assert o == end
        frames.append(fr)
    unpack_v3.spans = spans
    return (w, h, n, loop_ms, band_rows, bands), frames, o


def quantized(frames, pals, band_rows=64):
    """What the writer meant the keychain to show (packed8's own picture)."""
    return [t.packed8(f, pals, band_rows)[1] for f in frames]


class Writer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.frames = face()
        cls.data, cls.pals = write_v3(cls.frames)

    def test_round_trip_exact(self):
        (w, h, n, loop_ms, band_rows, bands), got, end = unpack_v3(self.data)
        self.assertEqual((w, h, n, loop_ms, band_rows, bands), (72, 150, 6, 1000, 64, 3))
        want = quantized(self.frames, self.pals)
        for a, b in zip(got, want):
            self.assertTrue((a == b).all())
        # black stays black, the lit spans are version 2's exactly, and the picture is close to the source
        for src, fr, sp in zip(self.frames, got, unpack_v3.spans):
            v = t.to565(src)
            self.assertTrue((fr[v == 0] == 0).all())
            self.assertEqual(sp, t.lit_spans(v))   # version 2's rows exactly (the same trimming)
            err = np.abs(t.dec565(fr).astype(int) - t.dec565(v).astype(int))[v != 0].mean()
            self.assertLess(err, 6)

    def test_palettes(self):
        for p in self.pals:
            self.assertEqual(int(p[0]), 0)            # black first
            self.assertLessEqual(len(p), 256)
            self.assertEqual(len(set(p.tolist())), len(p))
        self.assertGreater(min(len(p) for p in self.pals), 200)   # a noisy face fills its palettes

    def test_box_table_present_and_of_the_shown_frames(self):
        boxes = t.read_boxes(self.data)
        self.assertIsNotNone(boxes)
        _, got, end = unpack_v3(self.data)
        self.assertEqual(len(self.data) - end, 8 * len(got) + 8)    # the table right after the frames
        self.assertEqual(boxes, t.change_boxes(got))

    def test_about_half_of_version_2(self):
        v2 = 0
        for f in self.frames:
            v = t.to565(f)
            v2 += 4 + sum(4 + 2 * (b - a) for a, b in t.lit_spans(v))
        v2 += 14 + 8 * len(self.frames) + 8
        self.assertLessEqual(len(self.data), 0.55 * v2, (len(self.data), v2))

    def test_bands_limit_and_size(self):
        with self.assertRaises(SystemExit):
            t.pal8_block([np.zeros(1, np.uint16)] * 9)
        self.assertEqual(t.pal8_bands(380), [(0, 64), (64, 128), (128, 192), (192, 256), (256, 320), (320, 380)])

    def test_dimmed_copy_dims_the_palettes_only(self):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "idle.bin").write_bytes(self.data)
        out = t._copy_state(d, "idle", "sleep", dim=0.45).read_bytes()
        self.assertEqual(len(out), len(self.data))
        _, a, _ = unpack_v3(self.data)
        _, b, _ = unpack_v3(out)
        r = lambda v: (v >> 11) & 31
        self.assertTrue((r(b[0]) == (r(a[0]) * 0.45).astype(np.uint16)).all())
        self.assertEqual(t.read_boxes(out), t.read_boxes(self.data))

    def test_face_start_reads_version_3(self):
        import face_start
        p = pathlib.Path(tempfile.mkdtemp()) / "idle.bin"
        p.write_bytes(self.data)
        (_, gen) = face_start.frames(p)[0], face_start.frames(p)[1]
        _, want, _ = unpack_v3(self.data)
        for a, b in zip(gen, want):
            self.assertTrue((a == b).all())

    def test_cli_and_default(self):
        self.assertIn('fmt.add_argument("--pal8", action="store_true"', TOOL)
        self.assertIn('fmt.add_argument("--v2", action="store_true"', TOOL)   # the old name still works
        self.assertIn("pal8: bool = False", TOOL)                              # version 2 stays the default
        self.assertIn('struct.pack("<BBHHHH", 3, 1, w, h, n, loop_ms)', TOOL)
        self.assertIn("2 if pack else 1, 0, size, size - top, n, loop_ms))", TOOL)
        self.assertIn('f.write(b"PSPR" + struct.pack("<BBHHHH", 1, 0, PREVIEW, PREVIEW, 1, 1000))', TOOL)   # preview stays v1
        import contextlib
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):   # one format at a time
            t.main(["none.png", "/nonexistent", "--v2", "--pal8"])

    def test_convert_with_pillow(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("needs Pillow (companion/.venv-faces)")
        sheet = Image.new("RGB", (288 * 4, 288))
        for i, f in enumerate(face(n=4, w=288, h=288)):
            sheet.paste(Image.fromarray(f), (i * 288, 0))
        d = pathlib.Path(tempfile.mkdtemp())
        sp = d / "t-sprites.png"
        sheet.save(sp)
        t.convert(sp, d, "v2", None, keep_fades=True)
        t.convert(sp, d, "v3", None, keep_fades=True, pal8=True)
        v2 = (d / "puffs/sprites/v2/idle.bin").read_bytes()
        v3 = (d / "puffs/sprites/v3/idle.bin").read_bytes()
        self.assertEqual(v2[4:6], b"\x02\x00")
        self.assertEqual(v3[4:6], b"\x03\x01")
        self.assertLessEqual(len(v3), 0.55 * len(v2))
        self.assertEqual(len(t.read_boxes(v3)), 4)
        self.assertEqual((d / "puffs/sprites/v3/preview.bin").read_bytes()[4], 1)


# The keychain's side, compiled on the host: face_pal8.h and unpack8_stream / unpack8_ring from sprites.c
HARNESS = r'''
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stddef.h>
#include <fcntl.h>
#include "face_pal8.h"
#define STAGE_BYTES (32 * 1024)
static uint8_t *s_buf[2];
static uint16_t *s_span[2];
static uint8_t *s_stage;
static const uint8_t *g_src; static size_t g_len, g_pos;
static size_t rd(int fd, void *dst, size_t n) { (void)fd; if (g_pos + n > g_len) n = g_len - g_pos; memcpy(dst, g_src + g_pos, n); g_pos += n; return n; }
static const uint8_t *ra_take(size_t n) { if (g_pos + n > g_len) return NULL; const uint8_t *r = g_src + g_pos; g_pos += n; return r; }
typedef size_t (*stage_read_t)(int fd, void *dst, size_t n);
%s
%s
static uint16_t g_pal[P8_BANDS_MAX * 256]; static uint16_t g_rows; static uint8_t g_bands;
long load_pal(const char *path) { int fd = open(path, O_RDONLY); if (fd < 0) return -1; lseek(fd, 14, SEEK_SET);
    uint16_t h; { uint8_t hb[2]; pread(fd, hb, 2, 8); h = hb[0] | hb[1] << 8; }
    long r = p8_head(fd, h, &g_rows, &g_bands) ? (long)p8_tables(fd, g_bands, g_pal) : -2; close(fd); return r; }
int rows(void) { return g_rows; }
void dim(void) { p8_dim(g_pal, g_bands * 256); }
void setup(uint8_t *b0, uint8_t *b1, uint16_t *s0, uint16_t *s1, uint8_t *stage) { s_buf[0]=b0; s_buf[1]=b1; s_span[0]=s0; s_span[1]=s1; s_stage=stage; }
int stream(const uint8_t *p, size_t len, int slot, int w, int h) { g_src=p; g_len=len; g_pos=0; return unpack8_stream(rd, 0, (uint32_t)len, slot, w, h, g_pal, g_rows); }
int ring(const uint8_t *p, size_t len, int slot, int w, int h) { g_src=p; g_len=len; g_pos=0; return unpack8_ring((uint32_t)len, slot, w, h, g_pal, g_rows); }
int whole(const uint8_t *p, size_t len, uint16_t *px, int w, int h) { return p8_unpack_rows(p, len, px, w, h, g_pal, g_rows); }
void row(uint16_t *dst, const uint8_t *idx, unsigned n) { p8_row(dst, idx, n, g_pal); }
'''


class Keychain(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        c = HARNESS % (fn("static bool unpack8_stream(stage_read_t rd, int fd, uint32_t len, int slot, uint16_t w, uint16_t h, const uint16_t *pal,"),
                       fn("static bool unpack8_ring(uint32_t len, int slot, uint16_t w, uint16_t h, const uint16_t *pal, uint16_t band_rows)\n{"))
        (d / "p8.c").write_text(c)
        subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-Wall", "-Werror", "-Wno-unused-function", f"-I{FW}", "-o",
                        str(d / "p8.so"), str(d / "p8.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "p8.so"))
        for f in ("stream", "ring"):
            getattr(cls.L, f).argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int]
        cls.L.whole.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
        cls.L.load_pal.argtypes = [ctypes.c_char_p]
        cls.L.load_pal.restype = ctypes.c_long
        cls.L.row.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint]
        cls.frames = face(n=5, w=96, h=200, seed=9)   # 4 bands, the last 8 rows
        cls.data, cls.pals = write_v3(cls.frames)
        cls.path = d / "idle.bin"
        cls.path.write_bytes(cls.data)
        cls.want = unpack_v3(cls.data)[1]

    def setUp(self):
        self.assertEqual(self.L.load_pal(str(self.path).encode()), sum(2 + 2 * len(p) for p in self.pals))
        self.assertEqual(self.L.rows(), 64)

    def frame_bytes(self):
        o = 17 + sum(2 + 2 * len(p) for p in self.pals)
        for _ in range(len(self.frames)):
            size = struct.unpack_from("<I", self.data, o)[0]
            yield self.data[o + 4:o + 4 + size]
            o += 4 + size

    def run_way(self, way):
        h, w, _ = self.frames[0].shape
        b = [ctypes.create_string_buffer(w * h * 2) for _ in range(2)]
        sp = [(ctypes.c_uint16 * (h * 2))(*([0, w] * h)) for _ in range(2)]
        st = ctypes.create_string_buffer(32 * 1024)
        self.L.setup(b[0], b[1], sp[0], sp[1], st)
        for i, fb in enumerate(self.frame_bytes()):
            self.assertTrue(getattr(self.L, way)(fb, len(fb), i & 1, w, h))
            got = np.frombuffer(b[i & 1].raw, "<u2").reshape(h, w)
            self.assertTrue((got == self.want[i]).all(), (way, i))   # the old frame's pixels outside the span cleared too

    def test_stream_and_ring_equal_the_model(self):
        self.run_way("stream")
        self.run_way("ring")

    def test_whole_frame_and_short_rows(self):
        h, w, _ = self.frames[0].shape
        px = (ctypes.c_uint16 * (w * h))()
        fb = next(self.frame_bytes())
        self.assertTrue(self.L.whole(fb, len(fb), px, w, h))
        self.assertTrue((np.frombuffer(bytes(px), "<u2").reshape(h, w) == self.want[0]).all())
        self.assertFalse(self.L.whole(fb[:-1], len(fb) - 1, px, w, h))

    def test_row_any_alignment_and_length(self):
        for off in range(4):
            for n in (0, 1, 3, 4, 5, 9, 31):
                idx = bytes((7 * k + off) & 255 for k in range(off + n))
                out = (ctypes.c_uint16 * (n + 1))()
                self.L.row(out, idx[off:], n)
                band0 = np.zeros(256, np.uint16)
                band0[:len(self.pals[0])] = self.pals[0]
                self.assertEqual(list(out)[:n], [int(band0[i]) for i in idx[off:off + n]])

    def test_bad_blocks_refused(self):
        bad = bytearray(self.data)
        bad[14:16] = struct.pack("<H", 32)          # bands no longer cover the rows
        p = pathlib.Path(tempfile.mkdtemp()) / "bad.bin"
        p.write_bytes(bytes(bad))
        self.assertEqual(self.L.load_pal(str(p).encode()), -2)
        p.write_bytes(self.data[:30])                # cut short in the first palette
        self.assertEqual(self.L.load_pal(str(p).encode()), 0)

    def test_dim_is_sleeps_45_percent(self):
        self.L.dim()
        h, w, _ = self.frames[0].shape
        px = (ctypes.c_uint16 * (w * h))()
        fb = next(self.frame_bytes())
        self.assertTrue(self.L.whole(fb, len(fb), px, w, h))
        got = np.frombuffer(bytes(px), "<u2").reshape(h, w).astype(np.uint32)
        v = self.want[0].astype(np.uint32)
        want = ((((v >> 11) & 31) * 115 >> 8) << 11) | ((((v >> 5) & 63) * 115 >> 8) << 5) | ((v & 31) * 115 >> 8)
        self.assertTrue((got == want).all())


class Wired(unittest.TestCase):
    def test_headers_take_version_3(self):
        self.assertIn("((h->version == 1 || h->version == 2) && h->format == 0) || (h->version == 3 && h->format == 1)", SRC)
        self.assertIn("hdr_kind_ok(h)", fn("static bool read_hdr(const char *pal, sprite_hdr_t *h)\n{"))
        self.assertIn("!hdr_kind_ok(h) ||", fn("static FILE *open_file_wh(const char *name, sprite_hdr_t *h, int w, int hh)\n{"))
        self.assertIn("!hdr_kind_ok(&g_h) ||", SRC)                  # the switcher's middle pal
        self.assertIn("hdr_kind_ok(&hd) && hd.version >= 2", SRC)     # sprites_measure
        self.assertIn("(h.version == 3 && h.format == 1)", (FW / "voicechat_pal.c").read_text())

    def test_palettes_load_with_the_file(self):
        p = SRC[SRC.index("static void player_task(void *arg)"):]
        i = p.index("s_ra_end = boxes_load(fileno(f), &h);")
        self.assertLess(i, p.index("if (!pal8_load(fileno(f), &h, sleep_dim))"))
        pl = fn("static bool pal8_load(int fd, const sprite_hdr_t *h, bool dim)\n{")
        self.assertIn("if (h->version != 3) return true;", pl)
        self.assertIn("if (dim) p8_dim(s_p8, bytes / 2);", pl)
        self.assertIn("bytes <= PAL8_IRAM_MAX && iram_room(", pl)
        self.assertIn("MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT", pl)
        self.assertIn("if (!s_p8) s_p8 = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);", pl)
        self.assertIn("#define PAL8_IRAM_MAX   3072", SRC)
        self.assertIn("pal8_free();", fn("static void frames_release(void)\n{"))

    def test_frames_start_after_the_palettes(self):
        self.assertIn("off_t o = sizeof(*h) + s_p8_len;", fn("static off_t frame_at(int fd, const sprite_hdr_t *h, int n, size_t frame_bytes)\n{"))
        self.assertIn("if (h->version == 1) return o + (off_t)n * (off_t)frame_bytes;", SRC)
        self.assertIn("off_t at = sizeof(h) + s_p8_len;", SRC)
        self.assertIn("src_seek(fd, at, sizeof(h) + s_p8_len, !vid && !s_from_mem && h.frames > 1);", SRC)
        self.assertIn("lseek(gfd, sizeof(g_h) + s_p8_len, SEEK_SET);", SRC)

    def test_player_unpacks_version_3_and_dims_its_palette(self):
        p = SRC[SRC.index("static void player_task(void *arg)"):]
        self.assertIn("} else if (h.version == 2 || h.version == 3) {", p)
        self.assertIn("unpack8_ring(len, slot, s_w, s_h, s_p8, s_p8_rows)", p)
        self.assertIn("unpack8_stream(src_read, fd, len, slot, s_w, s_h, s_p8, s_p8_rows)", p)
        self.assertIn("if (ok && sleep_dim && !p8) dim_spans(slot, s_w, s_h);", p)
        self.assertIn("unpack8_stream(read_all_fn, gfd, len, slot, s_fw, s_fh, s_p8, s_p8_rows)", p)   # the switcher
        st = fn("static uint8_t *load_still_into(const char *path, int *w, int *h, bool player, uint8_t *into, size_t cap)\n{")   # (27 Dec: load_still_file calls it)
        self.assertIn("p8_tables(fd, p8_bands, (uint16_t *)stage) > 0", st)
        self.assertIn("heap_caps_free(stage);", st)


if __name__ == "__main__":
    unittest.main()
