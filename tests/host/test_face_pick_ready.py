"""27 Dec: a face picked in Faces showed its first frame 218-868 ms after the pick (finn 868, ollie 840, juniper 831).
In front of it: the player measured the new face's head from its middle frame on the card (~100-200 ms), Voice chat's
bake measured the art's box and read a whole still on the LVGL task (holding the glass, ~250-450 ms of card), then the
profile read, the length walk to start=N and the first card read. Now: while a face plays in Faces its start frame is
read into PSRAM a piece per preview frame (at most 192 KB, 256 KB of PSRAM left), a pick shows it from there and
streams on from the frame after; the head comes from the frame about to show; the art's box from the preview's middle
frame; the bake's still waits until the face has shown. Presence checks plus the two new routines compiled with
made-up frames."""
import ctypes
import re
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


def fn(src, sig):
    a = src.index(sig)
    return src[a:src.index("\n}\n", a) + 3]


class Presence(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.s = (FW / "sprites.c").read_text()

    def test_preview_reads_the_start_frame(self):
        s = self.s
        self.assertIn("pick_step(gfd, g_pal, &g_h, g_frame + 1);", s)
        ps = fn(s, "static void pick_step(")
        self.assertIn("voicechat_face_start(pal, gh->frames)", ps)
        self.assertIn("frame_at(gfd, gh, start, 0)", ps)
        self.assertIn("free_b < len + PICK_FLOOR", ps)   # the picker's pictures keep their room
        self.assertIn("lseek(gfd, back, SEEK_SET)", ps)  # the preview's place put back after each piece
        self.assertIn("!strcmp(pal, s_pal)) return;", ps)  # not for the face already on home
        cap = int(re.search(r"#define PICK_MAX\s+\((\d+) \* 1024\)", s).group(1))
        self.assertLessEqual(cap, 200)
        self.assertEqual(int(re.search(r"#define PICK_PIECE\s+\((\d+) \* 1024\)", s).group(1)), 32)

    def test_room_goes_back(self):
        s = self.s
        self.assertIn("esp_timer_get_time() - s_pick.stopped_us > PICK_KEEP_US)\n            pick_free();", s)
        self.assertIn("else if (pal[0] && strcmp(pal, s_pick.pal)) pick_free();", s)   # another face in Faces
        rel = s[s.index("if ((s_rel_req || wd_release) && !s_rel_gone) {"):]
        self.assertLess(rel.index("pick_free();"), rel.index("frames_release();"))      # the camera player
        close = s[s.index("idle_cache_drop();   // the pal is being replaced"):]
        self.assertLess(close.index("pick_free();"), close.index("s_closed = true;"))  # files renamed

    def test_pick_shows_it_from_memory(self):
        s = self.s
        self.assertIn("pick_use = face_pending && cur == SPR_IDLE && !vid && !sleep_dim && pick_ready(s_pal, &h)", s)
        self.assertIn("if (pick_use) start_at = 0;", s)   # no profile read, no walk
        loop0 = s[s.index("if (frame == 0 || frame == h.frames) {"):]
        loop0 = loop0[:loop0.index("int64_t r0 = esp_timer_get_time();")]
        self.assertIn("at = s_pick.at + (off_t)s_pick.len;", loop0)   # the read-ahead from the frame after
        self.assertIn("frame = s_pick.start;", loop0)
        rd = s[s.index("if (pick_use) {   // (frame is s_pick.start"):]
        rd = rd[:rd.index("} else {")]
        self.assertIn("unpack8_rows(s_pick.buf, s_pick.len, slot, s_w, s_h, s_p8, s_p8_rows)", rd)
        self.assertIn("unpack_rows(s_pick.buf, s_pick.len, slot, s_w, s_h)", rd)
        self.assertIn("pick_free();", rd)

    def test_first_frame_line_keeps_the_measure(self):
        s = self.s
        self.assertIn('use_log("pal: %s first frame shown %d ms after it was chosen (%dx%d; home face %d of %d seen; %s)"', s)
        self.assertIn('pick_shown ? "Faces" : "card"', s)
        line = "pal: %s first frame shown %d ms after it was chosen (%dx%d; home face %d of %d seen; %s)"
        worst = line.replace("%s", "x" * 15, 1).replace("%d", "9999", 1).replace("%dx%d", "466x466") \
            .replace("%d of %d", "2 of 2").replace("%s", "Faces")
        self.assertLess(len(worst), 112)

    def test_head_from_the_frame_it_shows(self):
        s = self.s
        lt = fn(s, "static void load_talk_stills(void)")
        self.assertIn("if (strcmp(s_head_dir, s_dir) && !s_face_new) {", lt)   # never the card's middle frame at a pick
        self.assertIn("if (ok && face_pending && strcmp(s_head_dir, s_dir) && head_from((const uint16_t *)s_buf[slot], s_w, s_h)) {", s)

    def test_box_kept_from_the_preview(self):
        s = self.s
        self.assertIn("if (ok && g_frame == vc_still_frame(g_h.frames)) meas_keep(g_pal, slot, s_fw, s_fh);", s)
        m = fn(s, "static bool measure(const char *pal, int *w, int *h, int box[4], uint32_t *tint)\n{")
        self.assertLess(m.index("s_meas_kept.pal, pal"), m.index("open(path, O_RDONLY)"))

    def test_bake_waits_for_the_face(self):
        vc = (FW / "voicechat.c").read_text()
        b = fn(vc, "static void bake(int64_t now)")
        self.assertLess(b.index("sprites_face_settling()) return;"), b.index("sprites_load_still(pal, &w, &h)"))
        self.assertLess(b.index("sprites_measure(pal, &w, &h, box)"), b.index("sprites_face_settling()"))   # placed first
        self.assertIn("bool sprites_face_settling(void);", (FW / "sprites.h").read_text())
        self.assertIn("s_face_new && now - s_face_new_at < 3000000", self.s)   # a face that can't show doesn't hold it forever


HARNESS = r"""
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "face_pal8.h"
void vc_box_row(const uint16_t *px, int x0, int n, int *bx0, int *bx1);
static void bsp_display_lock(int t) { (void)t; }
static void bsp_display_unlock(void) {}
#define EXT_RAM_BSS_ATTR
uint8_t *s_buf[2];
uint16_t *s_span[2];
"""


class Compiled(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        s = (FW / "sprites.c").read_text()
        a = s.index("static EXT_RAM_BSS_ATTR struct { char pal[24]; int w, h, box[4]; } s_meas_kept;")
        keep = s[a:s.index("\n}\n", s.index("static void meas_keep(", a)) + 3]
        code = HARNESS + fn(s, "static bool unpack_rows(const uint8_t *p, size_t len, int slot, uint16_t w, uint16_t h)\n{") + \
            fn(s, "static bool unpack8_rows(") + keep + r"""
int t_unpack(int v3, const uint8_t *p, size_t len, uint8_t *buf, uint16_t *span, int w, int h, const uint16_t *pal, int rows)
{ s_buf[0] = buf; s_span[0] = span; return v3 ? unpack8_rows(p, len, 0, w, h, pal, rows) : unpack_rows(p, len, 0, w, h); }
int t_keep(uint8_t *buf, uint16_t *span, int w, int h, int *out)
{ s_buf[0] = buf; s_span[0] = span; meas_keep("pip", 0, w, h); if (strcmp(s_meas_kept.pal, "pip")) return 0;
  memcpy(out, s_meas_kept.box, sizeof(s_meas_kept.box)); return 1; }
"""
        cls.tmp = tempfile.TemporaryDirectory()
        c = Path(cls.tmp.name) / "pick.c"
        c.write_text(code)
        so = Path(cls.tmp.name) / "pick.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Werror", "-Wno-unused-function", "-Wno-unused-variable", f"-I{FW}", "-o", str(so),
                        str(c), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(so))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    W, H = 12, 8

    def frame(self):
        """per row (x0, colours): a bust in the middle, an empty row 0"""
        rows = []
        for y in range(self.H):
            if y == 0:
                rows.append((0, []))
            else:
                rows.append((3, [0x1000 * (y % 4) + 0x07E0 + x for x in range(5)]))
        return rows

    def run_unpack(self, v3, data, rows_per_band=4):
        W, H = self.W, self.H
        buf = (ctypes.c_uint8 * (W * H * 2))(*([0x55] * (W * H * 2)))   # an old picture: cleared outside the spans
        span = (ctypes.c_uint16 * (H * 2))(*([0, W] * H))
        pal = (ctypes.c_uint16 * (2 * 256))()
        for i in range(2 * 256):
            pal[i] = i * 3 + 1
        ok = self.lib.t_unpack(v3, data, len(data), buf, span, W, H, pal, rows_per_band)
        return ok, bytes(buf), list(span), pal

    def test_v2_and_v3_from_memory(self):
        rows = self.frame()
        v2 = b"".join(struct.pack("<HH", x0, len(px)) + struct.pack(f"<{len(px)}H", *px) for x0, px in rows)
        ok, buf, span, _ = self.run_unpack(0, v2)
        self.assertTrue(ok)
        idx = [(x0, [i & 255 for i in range(len(px))]) for x0, px in rows]
        v3 = b"".join(struct.pack("<HH", x0, len(ix)) + bytes(ix) for x0, ix in idx)
        ok3, buf3, span3, pal = self.run_unpack(1, v3)
        self.assertTrue(ok3)
        W = self.W
        for y, (x0, ix) in enumerate(idx):
            px = struct.unpack_from(f"<{W}H", buf3, y * W * 2)
            want = [0] * W
            for i, k in enumerate(ix):
                want[x0 + i] = pal[(y // 4) * 256 + k]
            self.assertEqual(list(px), want, f"row {y}")   # old picture cleared, band palettes looked up
            self.assertEqual(span3[2 * y:2 * y + 2], [x0, x0 + len(ix)] if ix else [0, 0])
        self.assertEqual(span, span3)
        self.assertFalse(self.run_unpack(1, v3 + b"\0")[0])     # a frame that isn't exactly its bytes
        self.assertFalse(self.run_unpack(1, v3[:-1])[0])

    def test_box_as_sprites_measure(self):
        W, H = self.W, self.H
        px = [0] * (W * H)
        span = [0] * (2 * H)
        lit = {2: (4, 9), 3: (2, 6), 4: (5, 11), 6: (1, 3)}   # y: lit x range [a, b)
        for y, (a, b) in lit.items():
            span[2 * y], span[2 * y + 1] = a - 1 if a else a, b
            for x in range(a, b):
                px[y * W + x] = 0xFFFF
        buf = (ctypes.c_uint8 * (W * H * 2)).from_buffer_copy(struct.pack(f"<{W * H}H", *px))
        sp = (ctypes.c_uint16 * (2 * H))(*span)
        out = (ctypes.c_int * 4)()
        self.assertEqual(self.lib.t_keep(buf, sp, W, H, out), 1)
        # sprites_measure: even rows only, even x only, lit pixels
        xs = [x for y in range(0, H, 2) for x in range(0, W, 2) if px[y * W + x]]
        ys = [y for y in range(0, H, 2) if any(px[y * W + x] for x in range(0, W, 2))]
        self.assertEqual(list(out), [min(xs), min(ys), max(xs), max(ys)])
        dark = (ctypes.c_uint8 * (W * H * 2))()
        self.assertEqual(self.lib.t_keep(dark, (ctypes.c_uint16 * (2 * H))(), W, H, out), 0)   # nothing lit: not kept


if __name__ == "__main__":
    unittest.main()
