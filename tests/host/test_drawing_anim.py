"""Animated drawings (owner OK'd "Build animated drawings on Puffs, as in this mockup?", 23 Dec 4:18 PM). An animated ask
is the same model asked for a looping GIF; the draw task makes each frame a JPEG for the camera player, frame 0 the
drawing's still. The GIF decoder (gif_logic.c) and the request (draw_logic.c) run here as compiled C, checked against
Pillow-made GIFs whose decoded frames were compared with Pillow's own, pixel for pixel; fox.gif (the real answer of
23 Dec 8:26 AM, build/gif-test) when it's there. The hooks are checked in the sources."""
import hashlib
import json
import pathlib
import re
import struct
import subprocess
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
FW = HERE.parents[1] / "firmware" / "main"
COMP = HERE.parents[1] / "companion"
FIX = HERE / "fixtures"
FOX = HERE.parents[1] / "build" / "gif-test" / "fox.gif"
read = lambda n: (FW / n).read_text()

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gif_logic.h"
static FILE *in, *out;
static int W, stop_at = -1;
static size_t rd(void *c, uint8_t *b, size_t n) { (void)c; return fread(b, 1, n, in); }
static bool fb(void *c, int f, int w, int h, int ms) { (void)c; (void)h; W = w; printf("frame %d %d\n", f, ms); return f != stop_at; }
static bool row(void *c, int f, int y, const uint8_t *p) { (void)c; (void)f; (void)y; fwrite(p, 3, W, out); return true; }
static bool fe(void *c, int f) { (void)c; (void)f; return true; }
int main(int argc, char **argv) {
    in = fopen(argv[1], "rb"); out = fopen(argv[2], "wb");
    static gif_t g; gif_io_t io = { .read = rd, .frame_begin = fb, .row = row, .frame_end = fe };
    uint16_t *cv = argc > 3 && !strcmp(argv[3], "canvas") ? malloc(GIF_MAX_SIDE * GIF_MAX_SIDE * 2) : NULL;
    if (argc > 4) stop_at = atoi(argv[4]);
    gif_err_t r = gif_decode(&g, &io, cv, GIF_MAX_FRAMES);
    printf("result %d %s frames %d %dx%d\n", r, gif_err_text(r), g.frames, g.w, g.h);
    return 0;
}
'''

LOGIC = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "draw_logic.h"
#include "gif_logic.h"
static bool sink(void *c, const uint8_t *p, size_t n) { (void)c; (void)p; (void)n; return true; }
static bool scan(const char *json, bool gif) {
    uint8_t buf[DRAW_OUT_BUF]; draw_scan_t s; draw_scan_init(&s, buf, sizeof(buf), sink, NULL);
    s.gif = gif;
    draw_scan_feed(&s, json, strlen(json));
    return draw_scan_done(&s);
}
int main(void) {
    char b[DRAW_ANIM_BODY_MAX];
    int n = draw_body_anim(b, sizeof(b), "a fox \"dancing\"");
    assert(n > 0 && (size_t)n == strlen(b));
    puts(b);
    assert(draw_body_anim(b, sizeof(b), "") < 0 && draw_body_anim(b, 60, "a cat") < 0);
    static char big[1000]; memset(big, 'x', 999);
    assert(draw_body_anim(b, sizeof(b), big) > 0);   /* the longest subject still fits */
    /* the answer: a GIF accepted only when asked for, a JPEG only when not */
    assert(scan(%(gif)s, true) && !scan(%(gif)s, false));
    assert(scan(%(jpg)s, false) && !scan(%(jpg)s, true));
    uint8_t buf[DRAW_OUT_BUF]; draw_scan_t s; draw_scan_init(&s, buf, sizeof(buf), sink, NULL);
    assert(!s.gif);   /* init: a JPEG, as before */
    s.gif = true; draw_scan_feed(&s, %(jpg)s, strlen(%(jpg)s)); assert(!draw_scan_done(&s));
    assert(!strcmp(draw_magic(&s), "JPEG") && !strcmp(draw_scan_why(&s, false), ", a JPEG, not the GIF asked for"));
    draw_scan_init(&s, buf, sizeof(buf), sink, NULL); draw_scan_feed(&s, %(gif)s, strlen(%(gif)s));
    assert(!strcmp(draw_magic(&s), "GIF"));
    /* asking for motion */
    const char *yes[] = { "a dancing fox", "Animate a cat", "make it animated", "a GIF of a dog", "a waving penguin",
                          "a spinning top", "an animation of rain", "a fox that moves", "Dance, little robot" };
    const char *no[] = { "a fox", "a cat on a mat", "a dancer's shoes", "giraffe", "a moving van", "the gift of snow",
                         "animal crossing", "a spinner", NULL };
    for (size_t i = 0; i < sizeof(yes) / sizeof(yes[0]); i++) if (!draw_anim_intent(yes[i])) { printf("missed %%s\n", yes[i]); return 1; }
    for (size_t i = 0; no[i]; i++) if (draw_anim_intent(no[i])) { printf("wrongly %%s\n", no[i]); return 1; }
    assert(!draw_anim_intent(NULL));
    assert(gif_magic((const uint8_t *)"GIF89a", 6) && gif_magic((const uint8_t *)"GIF87a", 6) && !gif_magic((const uint8_t *)"GIF90a", 6));
    puts(DRAW_TOOL_JSON);
    puts("ok");
    return 0;
}
'''


def answer(b: bytes) -> str:
    import base64
    return json.dumps({"data": [{"b64_json": base64.b64encode(b).decode()}], "output_format": "x"})


def c_str(s: str) -> str:
    return json.dumps(s)


def lzw_raw(pixels, m=2):
    """A GIF image's data with no compression: a clear before every two codes, so the code size never grows."""
    clear, eoi, size = 1 << m, (1 << m) + 1, m + 1
    codes = []
    for i, p in enumerate(pixels):
        if i % 2 == 0:
            codes.append(clear)
        codes.append(p)
    codes.append(eoi)
    acc = bits = 0
    out = bytearray()
    for c in codes:
        acc |= c << bits
        bits += size
        while bits >= 8:
            out.append(acc & 0xFF)
            acc >>= 8
            bits -= 8
    if bits:
        out.append(acc & 0xFF)
    blocks = bytearray([m])
    for i in range(0, len(out), 255):
        blocks += bytes([len(out[i:i + 255])]) + out[i:i + 255]
    return bytes(blocks + b"\x00")


PAL = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)]


def interlaced_gif(w=8, h=10):
    """One interlaced frame: row y is colour y % 4. Rows are stored in the four passes' order."""
    order = list(range(0, h, 8)) + list(range(4, h, 8)) + list(range(2, h, 4)) + list(range(1, h, 2))
    pixels = [y % 4 for y in order for _ in range(w)]
    g = b"GIF89a" + struct.pack("<HHBBB", w, h, 0x81, 0, 0) + bytes(c for rgb in PAL for c in rgb)
    g += b"\x21\xF9\x04\x00\x0A\x00\x00\x00"   # 100 ms, no transparency
    g += b"\x2C" + struct.pack("<HHHHB", 0, 0, w, h, 0x40) + lzw_raw(pixels) + b"\x3B"
    return g


class Decoder(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = pathlib.Path(cls.tmp.name)
        (t / "h.c").write_text(HARNESS)
        cls.exe = t / "h"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", f"-I{FW}", str(t / "h.c"), str(FW / "gif_logic.c"),
                        "-o", str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_gif(self, src, *args):
        out = pathlib.Path(self.tmp.name) / "out.rgb"
        p = subprocess.run([str(self.exe), str(src), str(out), *args], capture_output=True, text=True, check=True).stdout
        return p, out.read_bytes()

    def test_openai_style_streams_with_no_canvas(self):
        # full frames, disposal 2, a palette per frame: row by row, nothing held (what OpenAI sends)
        log, raw = self.run_gif(FIX / "anim-full.gif")
        self.assertIn("result 0 ok frames 4 64x64", log)
        self.assertEqual(log.count("frame "), 4)
        self.assertIn("frame 0 200", log)
        self.assertEqual(hashlib.sha256(raw).hexdigest(), "742d3623f2549438a23755278c4be2e47a93bed551c3ae4befffb9c7745a4de2")
        _, raw2 = self.run_gif(FIX / "anim-full.gif", "canvas")
        self.assertEqual(hashlib.sha256(raw2).hexdigest(), "2b9fb3fb598a76aea43b5696fb1d47047ff155d784e9298417b431f0acbb730e")

    def test_partial_frames_need_a_canvas(self):
        log, _ = self.run_gif(FIX / "anim-delta.gif")
        self.assertIn("needs a canvas frames 1", log)   # frame 0 streamed, frame 1 is a cut-out over it
        log, raw = self.run_gif(FIX / "anim-delta.gif", "canvas")
        self.assertIn("result 0 ok frames 3 40x36", log)
        self.assertIn("frame 1 150", log)
        self.assertIn("frame 2 100", log)   # 0 ms is shown as 100, as browsers do
        self.assertEqual(hashlib.sha256(raw).hexdigest(), "52cf7550c26ac751ad0fea9776617673ec8888ba06e63bdb48f636fc81667b95")

    def test_interlaced_rows_land_in_place(self):
        g = pathlib.Path(self.tmp.name) / "il.gif"
        g.write_bytes(interlaced_gif())
        log, _ = self.run_gif(g)
        self.assertIn("needs a canvas", log)   # interlaced: not in order, so not streamed
        log, raw = self.run_gif(g, "canvas")
        self.assertIn("result 0 ok frames 1 8x10", log)
        q = lambda c: tuple(v * 255 // m for v, m in zip(((c[0] >> 3), (c[1] >> 2), (c[2] >> 3)), (31, 63, 31)))
        for y in range(10):
            self.assertEqual(tuple(raw[y * 24:y * 24 + 3]), q(PAL[y % 4]), f"row {y}")

    def test_stops_when_asked_and_on_bad_input(self):
        log, _ = self.run_gif(FIX / "anim-full.gif", "none", "2")
        self.assertIn("stopped frames 2", log)
        bad = pathlib.Path(self.tmp.name) / "bad.gif"
        bad.write_bytes(b"PNG not a gif")
        self.assertIn("result -1 not a GIF", self.run_gif(bad)[0])
        bad.write_bytes(b"GIF89a" + struct.pack("<HHBBB", 5000, 10, 0, 0, 0))
        self.assertIn("too big", self.run_gif(bad)[0])
        cut = pathlib.Path(self.tmp.name) / "cut.gif"
        cut.write_bytes((FIX / "anim-full.gif").read_bytes()[:400])
        self.assertIn("cut short", self.run_gif(cut)[0])

    def test_against_pillow(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow not here (companion/.venv-faces has it)")
        for name in ("anim-full.gif", "anim-delta.gif"):
            _, raw = self.run_gif(FIX / name, "canvas")
            im = Image.open(FIX / name)
            W, H = im.size
            q = lambda c: tuple(v * 255 // m for v, m in zip(((c[0] >> 3), (c[1] >> 2), (c[2] >> 3)), (31, 63, 31)))
            for i in range(im.n_frames):
                im.seek(i)
                fr = im.convert("RGBA").tobytes()
                for k in range(0, W * H, 97):
                    r, g, b, a = fr[4 * k:4 * k + 4]
                    want = q((0, 0, 0) if a == 0 else (r, g, b))
                    self.assertEqual(tuple(raw[(i * W * H + k) * 3:(i * W * H + k) * 3 + 3]), want, f"{name} frame {i} px {k}")

    def test_fox_the_real_answer(self):
        if not FOX.exists():
            self.skipTest("build/gif-test/fox.gif isn't here")
        log, raw = self.run_gif(FOX)
        self.assertIn("result 0 ok frames 9 464x464", log)
        self.assertEqual([int(m) for m in re.findall(r"frame \d+ (\d+)", log)], [200] * 9)
        self.assertEqual(len(raw), 9 * 464 * 464 * 3)


class Request(unittest.TestCase):
    def test_body_answer_words_tool(self):
        gif = (FIX / "anim-full.gif").read_bytes()
        jpg = bytes([0xFF, 0xD8]) + bytes(range(200)) + bytes([0xFF, 0xD9])
        with tempfile.TemporaryDirectory() as t:
            src = pathlib.Path(t) / "l.c"
            src.write_text(LOGIC % {"gif": c_str(answer(gif)), "jpg": c_str(answer(jpg))})
            exe = pathlib.Path(t) / "l"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-I{FW}", str(src), str(FW / "draw_logic.c"), str(FW / "gif_logic.c"),
                            "-o", str(exe)], check=True)
            lines = subprocess.run([str(exe)], capture_output=True, text=True, check=True).stdout.splitlines()
        self.assertEqual(lines[-1], "ok")
        body = json.loads(lines[0])
        # the body tried by hand on 23 Dec (build/gif-test/make_gif.py): 9 frames, 200 ms, 464 px, nothing else
        self.assertEqual(set(body), {"model", "prompt", "size", "quality", "output_format", "frame_count", "frame_duration_ms"})
        self.assertEqual((body["model"], body["size"], body["quality"], body["output_format"], body["frame_count"], body["frame_duration_ms"]),
                         ("gpt-image-2.6-flare", "464x464", "low", "gif", 9, 200))
        self.assertTrue(body["prompt"].startswith("Simple, bright children's-book illustration, one clear subject: a fox \"dancing\". "))
        self.assertTrue(body["prompt"].endswith("The camera and background stay completely still. It starts and ends in the same "
                                                "pose, so the motion loops smoothly."))
        tool = json.loads(lines[-2])
        props = tool["parameters"]["properties"]
        self.assertEqual(props["animated"]["type"], "boolean")
        self.assertEqual(sorted(tool["parameters"]["required"]), ["animated", "change", "subject"])   # strict: every property required


class ShownAtFrameZero(unittest.TestCase):
    """24 Dec (after-christmas, drawing speed): the fox's nine frames took 84 s on 23 Dec before anything showed. Frame
    0 on the card: the drawing is shown at once, as its still; the rest are made behind it (the player showing it lets
    the face's frames go, so the converting has core 1), and it moves once they're all there."""
    def test_first_hook(self):
        a = read("draw_anim.c")
        e = a[a.index("static bool end(void *cv, int frame)"):]
        e = e[:e.index("\n}\n")]
        self.assertLess(e.index("c->r->frames = frame + 1;"), e.index("c->first(c->arg);"))   # after it's on the card
        self.assertIn("if (frame == 0) {", e)
        self.assertIn("return ok || s_first_r != -2;", read("draw.c"))   # shown already: never turned into a failure
        self.assertIn("out->ms = (int)((esp_timer_get_time() - c->t0) / 1000) - out->first_cb_ms;", a)

    def test_yields_every_20_ms_not_every_block(self):
        a = read("draw_anim.c")
        self.assertIn("#define YIELD_EVERY_US 20000", a)
        self.assertIn("if (t2 - c->last_yield >= YIELD_EVERY_US) {", a)
        self.assertIn("if (!(y & 15)) { low_mark(c); breathe(c); }", a)   # (a frame with no JPEG to make too)

    def test_shown_then_moves(self):
        d = read("draw.c")
        f = d[d.index("static void anim_first(void *arg)\n"):]
        self.assertLess(f.index("reveal_now(seq);"), f.index("shown(seq, s_first_r);"))   # its bubble too, not after the last frame
        self.assertIn("if (s_first_r == -2) { reveal_now(seq); shown(seq, s_first_r); }", d)   # once
        self.assertIn("cam_alert_anim_late(id, clip);", d)
        self.assertIn("frame 0 shown at %d ms", d)
        c = read("cam_alert.c")
        self.assertIn("bool late = s_late_for[0] && !strcmp(s_late_for, s_id) && s_still_only && !s_clip_id[0];", c)
        self.assertIn("if (late && !camplay_playing(s_img)) { s_clip_wait = true;", c)

class Hooks(unittest.TestCase):
    def test_draw_task_makes_frames_and_falls_back(self):
        d = read("draw.c")
        self.assertIn("draw_body_anim(s_body, sizeof(s_body), subject)", d)
        self.assertIn("d->sc.gif = anim;", d)
        self.assertIn("bool anim = d && d->anim && storage_ready();", d)   # frames need the SD card
        self.assertIn("draw_anim_stream(gif_in, d, ANIM_DIR, still, &s_anim, anim_first, (void *)(uintptr_t)seq)", d)
        self.assertIn("draw_anim_convert(ANIM_GIF, ANIM_DIR, still, &a, s_first_r == -2 ? anim_first : NULL, (void *)(uintptr_t)seq)", d)
        self.assertIn("unlink(ANIM_GIF);", d)   # the GIF goes
        self.assertIn('", its GIF didn\'t convert"', d)   # not even frame 0: a failure, never a blank card
        self.assertIn('STORAGE_ROOT "/puffs/gallery/a%08u"', d)   # frames live with the drawing
        self.assertIn("gallery_mark_anim(gid);", d)
        self.assertIn("cam_alert_set_anim(id, gid ? clip : NULL);", d)
        self.assertIn(".anim = animated || draw_anim_intent(s)", d)
        self.assertIn("of its frames made in %d ms", d)   # the first real one's numbers: convert time, PSRAM low
        a = read("draw_anim.c")
        self.assertIn("(frame != 0 || write_file(c->still, c->out, c->outn))", a)   # frame 0 is the drawing's still
        # 23 Dec: the fox's 9 frames took 84 s: the GIF is read 32 KB at a time, and the log says where the time went
        self.assertIn("setvbuf(c.in, vbuf, _IOFBF, READ_BUF);", a)
        self.assertIn("#define READ_BUF (32 * 1024)", a)
        self.assertIn('"drawing frames: %s %d ms, JPEG encode %d ms, card write %d ms, yields %d ms', (FW / "draw.c").read_text())
        self.assertIn("vTaskDelay(1);", a)   # yields a block at a time
        self.assertIn('"%lld %d %d %d\\n"', a)   # done: when, frames, ms a frame, a byte-a-pixel frame's side
        self.assertIn("JPEG_PIXEL_FORMAT_RGB888", a)
        self.assertIn("if (e == GIF_NEEDS_CANVAS) {", a)
        self.assertNotIn("lv_gif", a + d)
        cm = read("CMakeLists.txt")
        self.assertIn('"draw_anim.c" "gif_logic.c"', cm)

    def test_player_plays_from_the_card_at_its_own_pace(self):
        c = read("camplay.c")
        self.assertIn('snprintf(p, n, STORAGE_ROOT "/puffs/%s/a%s/%s", gallery_folder(strtoul(id + 1, NULL, 10)), id + 1, leaf);', c)
        self.assertIn("s.due = t0 + s.gap;", c)
        self.assertIn('fscanf(f, "%lld %d %d %d", &t, &n, &gap, &side)', c)
        self.assertIn("else if (camplay_gallery_clip(id)) got = -1;", c)   # never asks the Mac for a drawing's frame
        prune = c[c.index("void camplay_cache_prune(void)"):]
        prune = prune[:prune.index("\n}\n")]
        self.assertIn("opendir(CAMDIR)", prune)
        self.assertNotIn("gallery", prune)   # the 48 h prune never touches a drawing's frames
        a = read("cam_alert.c")
        self.assertIn("s_clip_wait = !s_still_only || s_clip_id[0];", a)
        self.assertIn("camplay_start(s_img, clip, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);", a)
        self.assertIn("if (!s_still_only) camplay_set_ring(s_ring);", a)

    def test_badges_and_gallery_loop(self):
        c = read("camplay.c")
        self.assertIn("lv_label_set_text(l, LV_SYMBOL_PLAY);", c)
        self.assertIn("#define CAMPLAY_ANIM_BADGE_RGB 0xAF52DE", read("camplay.h"))
        self.assertIn("#define GALLERY_ANIM_BADGE 30", read("gallery_logic.h"))
        g = read("gallery.c")
        self.assertIn("if (item_anim(s_tile_id[i])) camplay_anim_badge(t, GALLERY_ANIM_BADGE, 8);", g)
        self.assertIn('GDIR "/a%08u/done"', g)
        self.assertIn('camplay_start(s_vimg, clip, CAMPLAY_FULL, &s_fdsc, 0);', g)
        self.assertIn("anim_stop();   // (a swipe to the next", g)
        self.assertIn("!s_playing)", g)   # no neighbours decoded while it plays
        n = read("nav.c")
        self.assertIn("void nav_chat_drawing_anim(const char *id)", n)
        self.assertIn('"drawgif:"', n)
        self.assertIn("if (d.anim && d.gid) nav_chat_drawing_anim(id);", read("draw.c"))

    def test_animated_flag_from_every_path(self):
        self.assertIn('draw_start_change(cJSON_GetStringValue(cJSON_GetObjectItem(args, "subject")), cJSON_IsTrue(cJSON_GetObjectItem(args, "animated")),',
                      read("live.c"))
        self.assertIn('draw_start_anim(dr, cJSON_IsTrue(cJSON_GetObjectItem(r, "animated")))', read("talk.c"))

    def test_screen_test_uses_the_sample_never_openai(self):
        s = read("sync.c")
        self.assertIn('"watching", "notes", "drawtest" }', s)
        self.assertIn('draw_test_gif("a dancing fox")', s)
        d = read("draw.c")
        self.assertIn("if (test) { o = anim && test_gif() ? DRAW_OK : DRAW_FAIL;", d)
        self.assertIn('"/draw/test?part=%d"', d)
        b = (COMP / "puffs_bridge.py").read_text()
        self.assertIn('"/place/map", "/draw/test",', b)
        self.assertIn('"drawtest")', (COMP / "puffs_shot.py").read_text())


if __name__ == "__main__":
    unittest.main()
