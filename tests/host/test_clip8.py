"""29 Dec. The log of four
drawings that morning: 7.6-9.7 s making frames once the whole GIF was here, then 1.0-3.4 fps where the drawing moves at
5, each frame a JPEG unpacked again every time round. Now the frames are made while the GIF comes in, and kept a byte a
pixel (NN.idx, clip8_logic.h). The frame maker, the card files, the player's reader and the download's glue run here as
compiled C on a made-up card; the JPEG encoder is a stand-in."""
import base64
import json
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from test_drawing_anim import lzw_raw   # noqa: E402

FW = HERE.parents[1] / "firmware" / "main"
FIX = HERE / "fixtures"
read = lambda n: (FW / n).read_text()
SIDE = 464
PAL = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (250, 250, 250)]

STUBS = {
    "esp_heap_caps.h": """#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_DMA 4
static inline void *heap_caps_malloc(size_t n, int c) { if ((c & 2) && getenv("NOINT")) abort(); return malloc(n); }
#define heap_caps_calloc(a, n, c) calloc(a, n)
#define heap_caps_aligned_alloc(a, n, c) aligned_alloc(a, ((n) + (a) - 1) / (a) * (a))
#define heap_caps_free(p) free(p)
#define heap_caps_get_free_size(c) ((size_t)200000)
#define heap_caps_get_largest_free_block(c) ((size_t)100000)
""",
    "esp_timer.h": "#pragma once\n#include <stdint.h>\nstatic inline int64_t esp_timer_get_time(void) { static int64_t t; return t += 7; }\n",
    "esp_log.h": "#pragma once\n#define ESP_LOGI(t, ...) ((void)(t))\n#define ESP_LOGW(t, ...) ((void)(t))\n",
    "freertos/FreeRTOS.h": "#pragma once\n", "freertos/task.h": "#pragma once\n#define vTaskDelay(n) ((void)0)\n",
    "sdkconfig.h": "#pragma once\n",
    # the stand-in encoder: FF D8, the picture's rows summed, FF D9
    "esp_jpeg_enc.h": """#pragma once
#include <stdint.h>
#include <string.h>
typedef int jpeg_error_t;
typedef struct { int width, height, src_type, subsampling, quality; } jpeg_enc_config_t;
typedef struct { int w, h, y; uint32_t sum; } *jpeg_enc_handle_t;
#define DEFAULT_JPEG_ENC_CONFIG() { 0 }
#define JPEG_PIXEL_FORMAT_RGB888 0
#define JPEG_SUBSAMPLE_420 0
#define JPEG_ERR_OK 0
extern int g_encoders;
static inline int jpeg_enc_open(jpeg_enc_config_t *c, jpeg_enc_handle_t *h) { *h = calloc(1, sizeof(**h)); (*h)->w = c->width; (*h)->h = c->height; g_encoders++; return 0; }
static inline int jpeg_enc_get_block_size(jpeg_enc_handle_t h) { return h->w * 3 * 16; }
static inline int jpeg_enc_process_with_block(jpeg_enc_handle_t h, uint8_t *b, int n, uint8_t *out, int cap, int *got) {
    (void)cap;
    for (int i = 0; i < n && h->y < h->h; i++) { h->sum += b[i] * (uint32_t)(i % 251 + 1); if (i % (h->w * 3) == h->w * 3 - 1) h->y++; }
    if (h->y < h->h) return 1;
    out[0] = 0xFF; out[1] = 0xD8; memcpy(out + 2, &h->sum, 4); out[6] = 0xFF; out[7] = 0xD9; *got = 8; return 0; }
static inline int jpeg_enc_close(jpeg_enc_handle_t h) { free(h); return 0; }
""",
}

MAKER = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "clip8.h"
#include "clip8_logic.h"
#include "draw_anim.h"
int g_encoders;
#include "live.h"
int live_mem_state(void) { return getenv("CALL") ? LIVE_LISTENING : LIVE_OFF; }
static FILE *in; static long cut; static int piece = 1, firsts;
static size_t rd(void *c, uint8_t *b, size_t n) {   /* the download: odd pieces, cut after `cut` bytes */
    (void)c; if ((size_t)piece < n) n = piece; piece = piece * 7 % 509 + 1;
    if (cut >= 0 && (long)n > cut - ftell(in)) n = cut - ftell(in);
    return n ? fread(b, 1, n, in) : 0; }
static const char *dir;
static void first(void *a) {   /* frame 0 is whole on the card before anyone is told */
    char p[200]; (void)a; firsts++;
    snprintf(p, sizeof p, "%s/00.idx", dir); FILE *f = fopen(p, "rb");
    if (f) { fseek(f, 0, SEEK_END); printf("first idx %ld\n", ftell(f)); fclose(f); } else puts("first jpg");
    snprintf(p, sizeof p, "%s.still", dir); assert(access(p, R_OK) == 0); }
static bool stop(void *a) { return a != NULL; }
int main(int c, char **v) {   /* stream|file gif dir [cut] */
    char still[200]; draw_anim_t a; dir = v[3]; cut = c > 4 ? atol(v[4]) : -1; snprintf(still, sizeof still, "%s.still", dir);
    bool ok;
    if (!strcmp(v[1], "stream")) { in = fopen(v[2], "rb"); ok = draw_anim_stream(rd, NULL, dir, still, &a, first, NULL); fclose(in); }
    else ok = draw_anim_convert(v[2], dir, still, &a, first, NULL);
    printf("ok %d frames %d gap %d canvas %d firsts %d encoders %d why %s\n", ok, a.frames, a.gap_ms, a.canvas, firsts, g_encoders, a.why);
    static uint16_t px[464 * 464]; char p[200]; int r = 0, d = 0;
    for (int i = 0; ok && i < a.frames; i++) {
        snprintf(p, sizeof p, "%s/%02d.idx", dir, i);
        if (access(p, R_OK)) break;
        assert(clip8_read(p, px, 464, stop, NULL, &r, &d));
        snprintf(p, sizeof p, "%s.%d.565", dir, i); FILE *f = fopen(p, "wb"); fwrite(px, 2, 464 * 464, f); fclose(f);
        snprintf(p, sizeof p, "%s/%02d.idx", dir, i);
        assert(clip8_read(p, px, 352, NULL, NULL, &r, &d));
        snprintf(p, sizeof p, "%s.%d.352", dir, i); f = fopen(p, "wb"); fwrite(px, 2, 352 * 352, f); fclose(f);
        snprintf(p, sizeof p, "%s/%02d.idx", dir, i);
        assert(!clip8_read(p, px, 464, stop, "x", &r, &d));   /* stopped: gives up */
        if (i == 0) { assert(truncate(p, 100000) == 0 && !clip8_read(p, px, 464, NULL, NULL, &r, &d)); }   /* cut short: refused */
    }
    snprintf(p, sizeof p, "%s/none.idx", dir); assert(!clip8_read(p, px, 464, NULL, NULL, &r, &d));
    clip8_read_free();
    if (c > 5) draw_anim_remove(dir);
    return 0;
}
'''


def big_gif(frames=3, side=SIDE, ti=None):
    """frames full pictures of side px, a palette each: frame f is diagonal bands moving by f."""
    out = b"GIF89a" + side.to_bytes(2, "little") * 2 + bytes([0x81, 0, 0]) + bytes(12)
    want = []
    for f in range(frames):
        pal = [tuple((v + 8 * f) % 256 for v in c) for c in PAL]
        row = [((x // 9) + f) % 4 for x in range(side + 40)]
        px = [row[x + y % 36] for y in range(side) for x in range(side)]
        out += bytes([0x21, 0xF9, 4, 8 | (1 if ti is not None else 0), 20, 0, ti or 0, 0])
        out += b"\x2C" + bytes(4) + side.to_bytes(2, "little") * 2 + bytes([0x81]) + bytes(v for c in pal for v in c) + lzw_raw(px)
        if ti is not None:
            pal[ti] = (0, 0, 0)
        p565 = [((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3) for r, g, b in pal]
        want.append(b"".join(p565[i].to_bytes(2, "little") for i in px))
    return out + b"\x3B", want


class Maker(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.t = pathlib.Path(cls.tmp.name)
        for n, s in STUBS.items():
            (cls.t / n).parent.mkdir(exist_ok=True)
            (cls.t / n).write_text(s)
        (cls.t / "m.c").write_text(MAKER)
        subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-format-truncation", "-O2", "-fsanitize=address,undefined", f"-I{cls.t}", f"-I{FW}",
                        str(cls.t / "m.c"), *[str(FW / n) for n in ("draw_anim.c", "clip8.c", "clip8_logic.c", "gif_logic.c", "iram_logic.c", "calm_call_logic.c")],
                        "-o", str(cls.t / "m")], check=True)
        cls.gif, cls.want = big_gif(ti=2)
        (cls.t / "big.gif").write_bytes(cls.gif)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def go(self, how, gif, name, *more):
        d = self.t / name
        p = subprocess.run([str(self.t / "m"), how, str(gif), str(d), *map(str, more)], capture_output=True, text=True)
        self.assertEqual(p.returncode, 0, p.stderr)
        return p.stdout, d

    def done(self, d):
        return (d / "done").read_text().split()[1:]

    def test_made_while_it_comes_in(self):
        log, d = self.go("stream", self.t / "big.gif", "s")
        self.assertIn("first idx 215808", log)
        self.assertIn("ok 1 frames 3 gap 200 canvas 0 firsts 1 encoders 1", log)   # one JPEG a drawing: its still
        self.assertEqual(self.done(d), ["3", "200", "464"])
        for i in range(3):   # the player's picture is the GIF's own, pixel for pixel; transparent is black
            self.assertTrue((self.t / f"s.{i}.565").read_bytes() == self.want[i], f"frame {i}")
        self.assertEqual(sorted(p.name for p in d.iterdir()), ["00.idx", "01.idx", "02.idx", "done"])

    def test_in_a_call_too(self):   # half the card buffer
        p = subprocess.run([str(self.t / "m"), "stream", str(self.t / "big.gif"), str(self.t / "k")], capture_output=True, text=True, env={"CALL": "1"})
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertTrue((self.t / "k.2.565").read_bytes() == self.want[2])

    def test_making_holds_no_internal_ram(self):   # 31 Dec: held beside the card driver's own buffer, 16 KB at once
        p = subprocess.run([str(self.t / "m"), "stream", str(self.t / "big.gif"), str(self.t / "n")], capture_output=True, text=True, env={"NOINT": "1"})
        self.assertNotEqual(p.returncode, 0)   # (the player's, reading, does: the stop is there and works)
        self.assertEqual((self.t / "n" / "done").read_text().split()[1:], ["3", "200", "464"])   # every frame was made before it

    def test_the_352_px_picture(self):
        self.go("stream", self.t / "big.gif", "h")
        import array
        big, small = array.array("H", self.want[1]), array.array("H", (self.t / "h.1.352").read_bytes())
        q = lambda v: (v >> 11 << 3, (v >> 5 & 63) << 2, (v & 31) << 3)
        for y in range(0, 352, 7):   # each pixel lies between the four it came from
            for x in range(0, 352, 5):
                fx, fy = (x + .5) * 464 / 352 - .5, (y + .5) * 464 / 352 - .5
                xs, ys = {max(0, int(fx)), min(463, int(fx) + 1)}, {max(0, int(fy)), min(463, int(fy) + 1)}
                near = [q(big[b * 464 + a]) for a in xs for b in ys]
                for k, v in enumerate(q(small[y * 352 + x])):
                    self.assertTrue(min(n[k] for n in near) - 16 <= v <= max(n[k] for n in near) + 8, (x, y, k))

    def test_cut_off_keeps_what_came(self):
        log, d = self.go("stream", self.t / "big.gif", "c", int(len(self.gif) * .75))
        self.assertIn("ok 1 frames 2", log)
        self.assertIn("why cut short", log)
        self.assertEqual(self.done(d), ["2", "200", "464"])
        log, d = self.go("stream", self.t / "big.gif", "c0", 5000)   # not even one: nothing left behind
        self.assertIn("ok 0 frames 0", log)
        self.assertIn("firsts 0", log)
        self.assertFalse(d.exists())

    def test_from_its_file_and_other_kinds(self):
        log, d = self.go("file", self.t / "big.gif", "f")   # the screen test's
        self.assertIn("ok 1 frames 3", log)
        self.assertTrue((self.t / "f.2.565").read_bytes() == self.want[2])
        log, d = self.go("file", FIX / "anim-full.gif", "j")   # not 464 px: JPEGs, as before
        self.assertIn("ok 1 frames 4", log)
        self.assertIn("encoders 4", log)
        self.assertEqual(self.done(d)[2], "0")
        self.assertTrue((d / "03.jpg").exists())
        log, d = self.go("stream", FIX / "anim-delta.gif", "p")   # frames over frames: can't be done as it comes
        self.assertIn("canvas 1 firsts 1", log)
        log, d = self.go("file", FIX / "anim-delta.gif", "q")   # with a canvas: every frame, still told once
        self.assertIn("ok 1 frames 3 gap", log)
        self.assertIn("firsts 1", log)
        self.assertEqual(self.done(d)[2], "0")

    def test_removed_whole(self):
        _, d = self.go("stream", self.t / "big.gif", "r", -1, "remove")
        self.assertFalse(d.exists())


GLUE = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "draw_logic.h"
#include <stdatomic.h>
static atomic_int s_dl_rx;   // draw.c: what the bar goes by
#define CHUNK 2048
#define vTaskDelay(n) (waits++)
#define pdMS_TO_TICKS(n) (n)
typedef FILE *esp_http_client_handle_t;
static int waits, busy, jobs, total; static bool gone;
static char s_chunk[CHUNK + 1];
static int esp_http_client_read(FILE *f, char *b, int n) { static int k = 1; k = k * 13 % 2039 + 1; if (k < n) n = k; return (int)fread(b, 1, n, f); }
static bool live_busy(void) { return busy; }
static bool cancelled(uint32_t s) { (void)s; return gone; }
typedef struct { FILE *f; } sink_t;
static bool sink_write(void *c, const uint8_t *p, size_t n) { return fwrite(p, 1, n, ((sink_t *)c)->f) == n; }
#pragma GCC diagnostic ignored "-Wunused-function"
@@
static void while_it_comes(void) { jobs++; }
int main(int c, char **v) {   /* answer.json copy ask-size call(0/1) */
    static uint8_t out[DRAW_OUT_BUF], b[8192]; dl_t d = { 0 }; int ask = atoi(v[3]); busy = atoi(v[4]); (void)c;
    d.c = fopen(v[1], "rb"); d.sk.f = fopen(v[2], "wb"); d.clen = -1; d.call = busy;
    draw_scan_init(&d.sc, out, sizeof out, dl_sink, &d); d.sc.gif = true; d.gif = malloc(GIF_PEND);
    FILE *g = fopen(v[5], "wb"); size_t n;
    while ((n = gif_in(&d, b, ask))) { fwrite(b, 1, n, g); total += n; if (total > 20000) s_first_r = 1; }
    assert(gif_in(&d, b, ask) == 0);
    while (dl_more(&d)) {}
    printf("whole %d total %d jobs %d waits %d\n", draw_scan_done(&d.sc), total, jobs > 0, waits > 0);
    free(d.gif); fclose(g); fclose(d.sk.f); return 0;
}
'''


class Glue(unittest.TestCase):
    """draw.c's own download code, cut out of it: the bytes the frame maker gets are the file's, to the last one."""
    def test_every_byte_both_ways(self):
        s = read("draw.c")
        part = s[s.index("static int s_first_r = -2;"):s.index("static void anim_first(void *arg);")]
        gif = (FIX / "anim-full.gif").read_bytes()
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            (t / "esp_heap_caps.h").write_text(STUBS["esp_heap_caps.h"])
            (t / "g.c").write_text(GLUE.replace("@@", part))
            subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined", f"-I{t}", f"-I{FW}", str(t / "g.c"),
                            str(FW / "draw_logic.c"), "-o", str(t / "g")], check=True)
            for size in (1, 5000, 8192, 8193, 30011):   # ends on, before and after the 4 KB pieces
                body = gif[:-1] + bytes(range(256)) * 120
                body = b"GIF89a" + body[6:size + 6] + b"\x3B"
                full = json.dumps({"created": 1, "data": [{"b64_json": base64.b64encode(body).decode()}], "output_format": "gif"})
                (t / "a.json").write_text(full)
                for ask, call in ((512, 0), (7, 1), (8192, 0)):
                    p = subprocess.run([str(t / "g"), str(t / "a.json"), str(t / "file"), str(ask), str(call), str(t / "got")], capture_output=True, text=True)
                    self.assertEqual(p.returncode, 0, p.stderr)
                    self.assertIn(f"whole 1 total {len(body)}", p.stdout)
                    self.assertEqual((t / "file").read_bytes(), body)
                    self.assertEqual((t / "got").read_bytes(), body)
                    self.assertIn(f"waits {call}", p.stdout)   # paced in a call only
                    if size > 25000:
                        self.assertIn("jobs 1", p.stdout)   # shown already: a tap is answered while the rest comes
                (t / "a.json").write_text(full[:len(full) // 2])   # cut off: what came, then the end
                p = subprocess.run([str(t / "g"), str(t / "a.json"), str(t / "file"), "512", "0", str(t / "got")], capture_output=True, text=True)
                self.assertIn("whole 0", p.stdout)
                self.assertTrue(body.startswith((t / "got").read_bytes()))


class Wired(unittest.TestCase):
    D, C = read("draw.c"), read("camplay.c")

    def test_shown_once_never_paid_twice(self):
        self.assertIn("if (!*got && s_first_r != -2 && !cancelled(seq)) { *got = true;", self.D)   # cut after it was shown: kept
        f = self.D[self.D.index("static void anim_first(void *arg)\n"):]
        f = f[:f.index("\n}\n")]
        self.assertLess(f.index("atomic_store(&s_now, 0);"), f.index("if (cancelled(seq)) return;"))
        self.assertLess(f.index("if (cancelled(seq)) return;"), f.index("reveal_now(seq);"))
        self.assertIn("took = (int)(s_first_at - d->t0);", self.D)   # the estimate: from the ask to the first picture
        self.assertIn('"drawing time: OpenAI %.1f s, download %.1f s%s; its stack left %u of %d"', self.D)

    def test_player(self):
        st = self.C[self.C.index("void camplay_start("):]
        st = st[:st.index("\n}\n")]
        self.assertLess(st.index("clip_gap(id, &frames, &idx)"), st.index("s.on = true;"))   # known before the player may start
        self.assertIn("s.n = s.idx ? frames : 0;", st)
        self.assertIn("int n = idx ? 0 : player_read(id, i, gen);", self.C)   # no JPEG buffer, no decoder
        self.assertIn("if (!s.idx) s.n = i;", self.C)
        self.assertIn("pf_free(); clip8_read_free(); }", self.C)   # its buffers go with the clip
        self.assertIn("if (talk) clip8_read_free();", self.C)      # held still for a talk: its card buffer is the talk's
        k = read("clip8.c")   # a talk that begins part way gets the 8 KB back at the next frame it reads
        self.assertIn("*cap == BUF_BYTES && !calm_iram_take_ok(calm_call_live(live_mem_state()))", k)
        self.assertEqual(k.count("buf_fit(&"), 1)
        self.assertIn("*idx = got == 4 && n > 0 && side == CLIP8_SIDE;", self.C)   # older drawings: their JPEGs, as before
        self.assertIsNotNone(re.search(r"#define CAM_ALERT_PX\s+464\b", read("cam_alert_logic.h")))   # the frames' own size

    def test_internal_ram(self):
        c = read("clip8.c")
        self.assertIn("IRAM_BOUNCE_FLOOR", c)
        self.assertIn("!calm_connecting(st) && iram_room(", c)   # never while a call connects, never under the floor


if __name__ == "__main__":
    unittest.main()
