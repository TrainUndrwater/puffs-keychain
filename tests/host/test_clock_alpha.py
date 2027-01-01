"""Home's clock is kept as its alpha and one grey a row (31 Dec); it was an RGB565A8 picture whose colour plane held the same
grey all along each row, 101 KB of PSRAM. The clock's functions as they were (OLD) and as they are are drawn by the real LVGL
in the same scenes, and every pixel must be the same."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host
import test_sleep_fade as sf

OLD = "ed8f3fcd"
HEADS = ("static bool clock_mem(void)", "static bool clock_bake(void)", "static void clock_plain(", "static void clock_draw_cb(",
         "void vcface_clock(hp_clock_t *c")
MAIN = r"""
static lv_display_t *D;
static void say(const char *what)   // the glass now, in one word and one picture
{
    plain[0] = plain[1] = 0;
    lv_obj_invalidate(s_scr); lv_refr_now(D);
    int n = 0; for (int i = 0; i < 466 * 466; i++) n += glass[i] != 0;
    fprintf(stderr, "%s %d %d %d %s\n", what, n, plain[0], plain[1], s_ctext);
    fwrite(glass, 2, 466 * 466, stdout);
}
static void at_time(int m) { minute = m; s_shown_min = -1; lv_timer_ready(s_clock_t); ms += 20; lv_timer_handler(); }
int main(int c, char **v)
{
    static uint8_t buf[466 * 50 * 2]; static uint16_t disc[466 * 466];
    static const int when[] = { 71, 58, -112, -49, 284 };   // 1:11, 12:58, 10:08, 11:11, 4:44: narrow after wide, wide after narrow
    setenv("TZ", "UTC", 1); tzset();
    lv_init(); lv_tick_set_cb(tick);
    D = lv_display_create(466, 466);
    lv_display_set_color_format(D, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(D, flush);
    lv_display_set_buffers(D, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_add_event_cb(D, round2, LV_EVENT_INVALIDATE_AREA, NULL);
    s_scr = lv_screen_active();
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(0x203040), 0); lv_obj_set_style_bg_opa(s_scr, 255, 0);
    s_sprite = lv_image_create(s_scr); lv_obj_add_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 2; i++) { px[i] = calloc(464 * 464, 2); fr[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = W, .h = H, .stride = W * 2 }, .data_size = W * H * 2, .data = (void *)px[i] }; }
    vcface_tick(0, false);
    int box[4]; uint32_t pal;
    paint(0); still_look(px[0], W, H, box, &pal); vcface_place("x", W, H, box, NULL); vcface_bake(px[0], W, H);
    frame();
    for (int k = 0; k < 5; k++) {
        at_time(when[k]);
        say("home");
        s_dim = 13; say("dimmed"); s_dim = 0;
        lv_obj_set_pos(s_face, -37, 21); say("moved");
        lv_obj_set_pos(s_face, 33, -90); say("off the top"); lv_obj_set_pos(s_face, 0, 0);
        lv_obj_set_style_opa_layered(s_face, 140, 0); say("see-through"); lv_obj_set_style_opa_layered(s_face, 255, 0);
        lv_obj_set_style_opa(s_face, 90, 0); say("its own opacity"); lv_obj_set_style_opa(s_face, 255, 0);
        lv_obj_set_style_transform_pivot_x(s_face, 233, 0); lv_obj_set_style_transform_pivot_y(s_face, 233, 0);
        lv_obj_set_style_transform_scale(s_face, 187, 0); say("scaled"); lv_obj_set_style_transform_scale(s_face, 256, 0);
        lv_obj_set_style_transform_rotation(s_face, 140, 0); say("turned"); lv_obj_set_style_transform_rotation(s_face, 0, 0);
        lv_obj_set_style_bg_opa(s_face, 0, 0); lv_obj_set_style_opa_layered(s_face, 140, 0); say("see-through, no ground");
        lv_obj_set_style_bg_opa(s_face, 255, 0); lv_obj_set_style_opa_layered(s_face, 255, 0);
        vcf_look_t home, l; vcface_look_now(&home);
        for (int z = 256; z >= 120; z -= 68) {   // the picker's disc
            hp_clock_t hc; hp_face_t f = { .px = px[0], .w = W, .h = H, .cx = home.cx, .y0 = home.y0, .scale = home.scale, .top = home.top, .dx = home.dx };
            vcface_clock(&hc, &home);
            memset(disc, 0, sizeof(disc)); hp_draw(disc, 466, 0, 0, (hp_rect_t){ 0, 0, 465, 465 }, &f, &hc, 233, 233, z, 0, false);
            memcpy(glass, disc, sizeof(disc)); fprintf(stderr, "disc %d 0 0 %s\n", z, s_ctext); fwrite(glass, 2, 466 * 466, stdout);
        }
        vcface_drawing_look(&l, "d"); vcface_set_look(&l); at_time(when[k]); say("drawing");
        lv_obj_set_pos(s_face, 50, 9); say("drawing moved"); lv_obj_set_pos(s_face, 0, 0);
        lv_obj_set_style_bg_opa(s_face, 0, 0); lv_obj_set_style_opa_layered(s_face, 170, 0); say("drawing see-through");
        lv_obj_set_style_bg_opa(s_face, 255, 0); lv_obj_set_style_opa_layered(s_face, 255, 0);
        vcface_set_look(&home); at_time(when[k]);
    }
    lv_obj_t *cover = lv_obj_create(s_scr); lv_obj_remove_style_all(cover); lv_obj_set_size(cover, 466, 466);
    lv_obj_set_style_bg_color(cover, lv_color_black(), 0); lv_obj_set_style_bg_opa(cover, 255, 0);
    vcface_rest(cover);
    for (int k = 0; k < 10; k++) { at_time(when[k % 5]); say("rest"); if (k > 7) { lv_obj_set_style_opa_layered(cover, 77, 0); say("rest see-through"); lv_obj_set_style_opa_layered(cover, 255, 0); } }
    for (int m = 60; m < 780; m++) { minute = m; s_shown_min = -1; clock_cb(s_clock_t); if (!s_cbuf) { fprintf(stderr, "none %d\n", m); return 1; } }
    fprintf(stderr, "bytes %d\n", got);
}
"""


def program(face):
    s = sf.scene(sf.AV, face)
    s = s[:s.index("static int lit_free(void)")].replace("#define heap_caps_malloc(n, c) malloc(n)",
                                                          "static int got, plain[2];\n#define heap_caps_malloc(n, c) memset(malloc(got = (int)(n)), 0xA5, n)")
    s, k = re.subn(r"(static void clock_plain\(lv_layer_t \*layer, const lv_area_t \*at\).*\n\{)",
                   r"\1 plain[layer->color_format == LV_COLOR_FORMAT_ARGB8888]++;", s)
    assert k == 1
    return s + MAIN


def old_face():
    was = subprocess.run(["git", "show", f"{OLD}:firmware/main/voicechat_face.c"], cwd=lvgl_host.ROOT, capture_output=True, text=True, check=True).stdout
    f = sf.FACE.replace("static uint8_t *s_cbuf, *s_cmem;\n", "static uint8_t *s_cbuf, *s_cmem, *s_ca;\n")
    for h in HEADS:
        f = f.replace(lvgl_host.func(f, h), lvgl_host.func(was, h))
    return f


def frames(face):
    a, inc = lvgl_host.lib()
    with tempfile.TemporaryDirectory() as t:
        (Path(t) / "t.c").write_text(program(face))
        subprocess.run(["cc", *inc, "-fsanitize=address", "-g", f"-I{lvgl_host.FW}", f"{t}/t.c", *map(str, sf.EXTRA), str(a), "-lm", "-o", f"{t}/t"], check=True)
        r = subprocess.run([f"{t}/t"], capture_output=True)
    said = r.stderr.decode().splitlines()
    if r.returncode:
        raise AssertionError("\n".join(said[-30:]))
    n = 466 * 466 * 2
    return said, [r.stdout[i:i + n] for i in range(0, len(r.stdout), n)]


@unittest.skipUnless(lvgl_host.available(), "no LVGL here")
class SamePixels(unittest.TestCase):
    def test_old_and_new(self):
        (said0, old), (said1, new) = frames(old_face()), frames(sf.FACE)
        self.assertEqual(said0[:-1], said1[:-1])
        self.assertEqual((len(old), len(new)), (len(said0) - 1,) * 2)
        for what, a, b in zip(said0, old, new):
            if a != b:
                pa, pb = memoryview(a).cast("H"), memoryview(b).cast("H")
                d = [(x, y) for x, y in zip(pa, pb) if x != y]
                off = max(max(abs((x >> 11) - (y >> 11)), abs((x >> 5 & 63) - (y >> 5 & 63)), abs((x & 31) - (y & 31))) for x, y in d)
                self.fail(f"{what}: {len(d)} pixels differ, by {off} at most")
        # what was meant to be drawn was: by LVGL on both kinds of layer, home's strip never
        n = {}
        for s in said0[:-1]:
            m = re.match(r"(.*) (\d+) (\d+) (\d+) \S+$", s)
            n.setdefault(m[1], []).append((int(m[3]), int(m[4])))
        for k in ("home", "dimmed", "moved", "see-through", "drawing"):
            self.assertEqual({*n[k]}, {(0, 0)}, k)
        for k, argb in (("its own opacity", 0), ("rest", 0), ("rest see-through", 0), ("scaled", 1), ("turned", 1), ("see-through, no ground", 1),
                        ("drawing see-through", 1)):
            self.assertTrue(all(x[argb] for x in n[k]), k)
        self.assertNotEqual(new[0], new[1])                       # (dimmed)
        self.assertEqual(len({f for w, f in zip(said1, new) if w.startswith("rest ")}), 12)   # each its own minute, or its own place
        was, now = (int(s[-1].split()[1]) for s in (said0, said1))
        print(was, now) if __name__ == "__main__" else None
        self.assertLess(now, was * .34)


if __name__ == "__main__":
    unittest.main()
