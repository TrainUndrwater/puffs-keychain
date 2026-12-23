"""Volume on the buttons in Messages (owner's decision card, 21 Dec 2:13 PM, "Volume in Messages, any mode": "In Messages
top = louder, bottom = quieter, with a small volume bar; you talk with the on-screen mic. Other screens unchanged.").
The decisions (hw_volume_logic.c) run here as compiled C; the bar is laid out and drawn by real LVGL from hw_volume.c's
own code. HWVOL_PNG=path also writes the drawn bar as a PNG."""
import math
import os
import re
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

import lvgl_host as H

FW = H.FW
MV = (FW / "hw_volume.c").read_text()

DRIVER = r'''
#include <stdio.h>
#include <string.h>
#include "hw_volume_logic.h"
static const char *name(mv_act_t a) { return a == MV_UP ? "UP" : a == MV_DOWN ? "DOWN" : a == MV_DONE ? "DONE" : a == MV_UNDO ? "UNDO" : 0; }
/* lines on stdin: "<t_ms> <top 0/1> <bottom 0/1> <here 0/1>"; out: "<t> top|bot <act>" and "<t> pass <top> <bot>" */
int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "next")) {
        int cur, dir;
        while (scanf("%d %d", &cur, &dir) == 2) printf("%d\n", hwvol_next(cur, dir));
        return 0;
    }
    hwvol_t s = { 0 };
    long long t; int top, bot, here;
    while (scanf("%lld %d %d %d", &t, &top, &bot, &here) == 4) {
        mv_act_t a, b; bool pt, pb;
        hwvol_poll(&s, top, bot, here, t, &a, &b, &pt, &pb);
        if (name(a)) printf("%lld top %s\n", t, name(a));
        if (name(b)) printf("%lld bot %s\n", t, name(b));
        printf("%lld pass %d %d\n", t, pt, pb);
    }
    return 0;
}
'''


def build(d):
    exe = os.path.join(d, "mv")
    src = os.path.join(d, "mv.c")
    Path(src).write_text(DRIVER)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", f"-I{FW}", src, str(FW / "hw_volume_logic.c"), "-o", exe], check=True)
    return exe


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = build(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_seq(self, looks):
        """looks: (t, top, bot, here) every 20 ms, as buttons.c polls"""
        out = subprocess.run([self.exe], input="".join(f"{t} {a} {b} {h}\n" for t, a, b, h in looks),
                             capture_output=True, text=True, check=True).stdout.split("\n")
        acts = [(int(l.split()[0]), l.split()[1], l.split()[2]) for l in out if l and "pass" not in l]
        passes = {int(l.split()[0]): (l.split()[2] == "1", l.split()[3] == "1") for l in out if "pass" in l}
        return acts, passes

    @staticmethod
    def press(which, start, length, here=True, total=None, step=20, here_from=None):
        total = total or start + length + 200
        looks = []
        for t in range(0, total, step):
            down = start <= t < start + length
            h = here if here_from is None else t >= here_from
            looks.append((t, int(down and which == "top"), int(down and which == "bot"), int(h)))
        return looks

    def next(self, pairs):
        out = subprocess.run([self.exe, "next"], input="".join(f"{c} {d}\n" for c, d in pairs),
                             capture_output=True, text=True, check=True).stdout.split()
        return [int(x) for x in out]

    def test_only_while_messages_is_on_top(self):
        for which in ("top", "bot"):
            acts, passes = self.run_seq(self.press(which, 100, 300, here=False))
            self.assertEqual(acts, [], which)                      # no volume off Messages
            i = 0 if which == "top" else 1
            self.assertTrue(all(p[i] for t, p in passes.items() if 100 <= t < 400), which)   # the old logic sees the whole press
            acts, passes = self.run_seq(self.press(which, 100, 300, here=True))
            self.assertTrue(acts, which)
            self.assertFalse(any(p[i] for p in passes.values()), which)   # never a talk or a rest from a volume press

    def test_short_press_is_one_step_and_kept(self):
        acts, _ = self.run_seq(self.press("top", 100, 120))
        self.assertEqual(acts, [(140, "top", "UP"), (220, "top", "DONE")])   # 40 ms in, saved at the let-go
        acts, _ = self.run_seq(self.press("bot", 100, 120))
        self.assertEqual(acts, [(140, "bot", "DOWN"), (220, "bot", "DONE")])

    def test_hold_repeats_every_250_ms(self):
        acts, _ = self.run_seq(self.press("bot", 0, 2000))
        steps = [t for t, w, a in acts if a == "DOWN"]
        self.assertEqual(steps[:2], [40, 400])                     # a quick press never gives two
        gaps = {b - a for a, b in zip(steps[1:], steps[2:])}
        for g in gaps:                                             # (polled every 20 ms)
            self.assertTrue(240 <= g <= 260, gaps)
        self.assertEqual(len(steps), 1 + 1 + (2000 - 1 - 400) // 250)

    def test_slow_looks_never_burst(self):   # the light dot looks every 150 ms: a late look gives one step, not several
        acts, _ = self.run_seq(self.press("top", 0, 1500, step=150))
        steps = [t for t, w, a in acts if a == "UP"]
        self.assertTrue(all(b - a >= 150 for a, b in zip(steps, steps[1:])), steps)

    def test_long_top_press_is_still_the_power_hold(self):
        # the power chip powers off on its own long press of the top button: past 3 s no more steps, the level
        # goes back (UNDO), nothing is saved at the let-go, and the old logic never sees it as a talk
        acts, passes = self.run_seq(self.press("top", 0, 6000))
        ups = [t for t, w, a in acts if a == "UP"]
        self.assertTrue(ups and max(ups) < 3000)
        self.assertEqual([a for t, w, a in acts if a != "UP"], ["UNDO"])
        self.assertTrue(all(not p[0] for p in passes.values()))
        # off Messages a long press is exactly as before: passed through all the way
        acts, passes = self.run_seq(self.press("top", 0, 6000, here=False))
        self.assertEqual(acts, [])
        self.assertTrue(all(p[0] for t, p in passes.items() if t < 6000))
        # the bottom button has no long press of its own: held, it keeps stepping down (the floor holds)
        acts, _ = self.run_seq(self.press("bot", 0, 6000))
        self.assertNotIn("UNDO", [a for t, w, a in acts])

    def test_a_press_keeps_the_meaning_it_began_with(self):
        # began on home (a talk press), and Messages opened under the finger: still a talk press to the end
        acts, passes = self.run_seq(self.press("top", 0, 1000, here_from=200))
        self.assertEqual(acts, [])
        self.assertTrue(all(p[0] for t, p in passes.items() if t < 1000))
        # the next press, in Messages, is volume
        looks = self.press("top", 0, 300, here=False, total=400) + [(400 + t, int(t < 120), 0, 1) for t in range(0, 400, 20)]
        acts, _ = self.run_seq(looks)
        self.assertEqual([a for t, w, a in acts], ["UP", "DONE"])

    def test_steps_and_floor(self):
        self.assertEqual(self.next([(45, 1), (45, -1), (50, 1), (50, -1), (10, -1), (15, -1), (100, 1), (95, 1), (5, -1)]),
                         [50, 40, 60, 40, 10, 10, 100, 100, 10])
        v, seen = 100, []
        for _ in range(20):
            v = self.next([(v, -1)])[0]
            seen.append(v)
        self.assertEqual(seen[:9], [90, 80, 70, 60, 50, 40, 30, 20, 10])
        self.assertEqual(set(seen[9:]), {10})                      # never under the 10 % floor
        v = 10
        for _ in range(12):
            v = self.next([(v, 1)])[0]
        self.assertEqual(v, 100)


class Wiring(unittest.TestCase):
    def src(self, f):
        return (FW / f).read_text()

    def test_same_level_floor_and_key_as_settings(self):
        a = self.src("audio.c")
        self.assertIn("#define VOL_MIN 10", a)
        self.assertIn("#define HWVOL_MIN  10", self.src("hw_volume_logic.h"))
        self.assertIn("audio_set_volume(", MV)                    # Settings' own setter
        self.assertNotIn('"vol"', MV)                              # no key of its own
        self.assertNotIn("nvs_", MV)
        self.assertIn("audio_set_volume(audio_volume(), true);", MV)   # saved once, at the let-go
        n = self.src("nav.c")
        self.assertIn("void nav_volume_changed(void) { s_vol_pill.pct = audio_volume(); pill_show(&s_vol_pill);", n)

    def test_playing_audio_follows(self):
        a = self.src("audio.c")
        f = H.func(a, "void audio_volume_apply(void)")
        self.assertIn("if (s_codec_on && s_spk_held) esp_codec_dev_set_out_vol(s_spk, audio_volume());", f)
        self.assertIn("xSemaphoreTake(s_codec_mux", f)
        self.assertEqual(MV.count("audio_volume_apply();"), 2)     # each step and the undo
        # the live call's sound goes out through audio_play, with the speaker held by audio_live
        self.assertIn("audio_play(out, FRAME);", self.src("live.c"))
        self.assertIn("audio_speaker_on(true);", H.func(a, "void audio_live("))

    def test_where_it_applies(self):
        f = H.func(MV, "bool hw_volume_here(void)")
        for k in ("nav_chat_on_top()", "voicechat_on()", "if (app_screen_dark() || cam_alert_showing() || watch_active()) return false;"):
            self.assertIn(k, f)
        self.assertIn("bool nav_chat_on_top(void) { return s_v[SHEET_CHAT] > 0 && !s_panel && s_v[SHEET_TRAY] <= 0; }",
                      self.src("nav.c"))

    def test_voice_page_uses_the_same_library(self):   # owner, 21 Dec 7:01 PM: one library, Messages and Voice
        hv = (FW / "hw_volume.c").read_text()
        here = hv[hv.index("bool hw_volume_here(void)"):]
        here = here[:here.index("\n}\n")]
        self.assertIn("return (voicechat_on() && nav_chat_on_top()) || nav_voice_page_on_top();", here)
        nav = (FW / "nav.c").read_text()
        self.assertIn("return s_settings && s_panel == s_settings && s_mp_cur == MP_VOICE && s_v[SHEET_CHAT] <= 0 && s_v[SHEET_TRAY] <= 0;", nav)
        # the device's own volume: the Settings level, live on the speaker, and its slider follows
        self.assertIn("audio_set_volume(", hv)
        self.assertIn("audio_volume_apply()", hv)
        self.assertIn("pill_show(&s_vol_pill);", nav[nav.index("void nav_volume_changed(void)"):][:300])
        # no other screen calls into it: the buttons ask hw_volume_here once, as a press begins
        users = [f.name for f in FW.glob("*.c") if "hw_volume_here()" in f.read_text()]
        self.assertEqual(sorted(users), ["buttons.c", "hw_volume.c"] if "hw_volume_here()" in hv else ["buttons.c"])

    def test_buttons_feed_it(self):
        b = self.src("buttons.c")
        self.assertIn("hwvol_poll(&mv, talk_held, rest_raw, starts && hw_volume_here(),", b)
        self.assertIn("bool boot = talk_held && talk_pass;", b)
        self.assertIn("bool rest = rest_raw && rest_pass;", b)
        self.assertLess(b.index("hwvol_poll("), b.index("app_post(EV_PTT_START, 3);"))
        m = self.src("main.c")
        i = m.index("case EV_HW_VOL:")
        self.assertIn("hw_volume_event(ev.arg, woke_screen);", m[i:i + 200])
        self.assertIn("EV_HW_VOL,", self.src("app.h"))
        c = self.src("CMakeLists.txt")
        self.assertIn('"hw_volume.c" "hw_volume_logic.c"', c)

    def test_tick_not_in_quiet_hours_or_silent(self):
        f = H.func(MV, "void hw_volume_event(int arg, bool woke_screen)")
        self.assertIn('if (!cam_quiet_now() && !audio_incognito()) haptic_click("detent", false);', f)
        self.assertIn("if (woke_screen) return;", f)

    def test_lvgl_on_the_lvgl_task(self):   # 21 Dec 5:15 PM: main's stack ran out drawing the bar from there
        f = H.func(MV, "void hw_volume_event(int arg, bool woke_screen)")
        for gone in ("bar_show(", "nav_volume_changed(", "lv_obj_"):
            self.assertNotIn(gone, f)
        self.assertIn("ui_post(v, false);", f)
        self.assertIn("ui_post(-1, arg == HWVOL_EV_UNDO);", f)
        post = H.func(MV, "static void ui_post(int pct, bool hide)")
        self.assertLess(post.index("bsp_display_lock(-1);"), post.index("lv_async_call(ui_cb, NULL);"))
        self.assertLess(post.index("lv_async_call(ui_cb, NULL);"), post.index("bsp_display_unlock();"))
        cb = H.func(MV, "static void ui_cb(void *arg)")
        self.assertIn("bar_show(s_ui_pct);", cb)
        self.assertIn("nav_volume_changed();", cb)
        show = H.func(MV, "static void bar_show(int pct)")
        self.assertNotIn("_create(", show.replace("if (!s_box) bar_build(lv_layer_top());", ""))   # made once

    def test_statics_off_internal_ram(self):
        for l in re.findall(r"^static [^(]*;", MV, re.M):
            if "*const " in l:
                continue                                           # a constant: flash
            self.fail(f"a static in internal RAM: {l}")


def overlay_program():
    f = lambda head: H.func(MV, head)
    defs = "\n".join(l for l in MV.splitlines() if l.startswith("#define MV_"))
    return "\n".join(['''#include "lvgl.h"
#include "src/core/lv_obj_event_private.h"
#include <stdio.h>
#include <stdint.h>
#include "hw_volume_logic.h"
#define EXT_RAM_BSS_ATTR
''', defs, '''
EXT_RAM_BSS_ATTR static lv_obj_t *s_box, *s_track, *s_fill;
EXT_RAM_BSS_ATTR static lv_timer_t *s_hide;
''', f("static void no_hit_cb(lv_event_t *e)"), f("static void hide_cb(lv_timer_t *t)"),
        f("static lv_obj_t *plain(lv_obj_t *parent"), f("static void bar_build(lv_obj_t *layer)"),
        f("static int fill_h(int pct)"), f("static void bar_show(int pct)"), r'''
static uint8_t fb[466 * 466 * 2];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static void put(const char *n, lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); printf("%s %d %d %d %d\n", n, (int)a.x1, (int)a.y1, (int)a.x2 + 1, (int)a.y2 + 1); }
int main(int argc, char **argv)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, fb, NULL, sizeof(fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    int pct = atoi(argv[1]);
    bar_show(10);
    lv_obj_t *first = s_box;
    bar_show(pct);                       /* a second step: the same objects */
    printf("same %d 0 0 0 0\n", first == s_box);
    lv_obj_update_layout(lv_layer_top());
    put("box", s_box); put("track", s_track); put("fill", s_fill);
    lv_area_t c; lv_obj_get_coords(s_box, &c);
    lv_point_t p = { (c.x1 + c.x2) / 2, (c.y1 + c.y2) / 2 };
    printf("hit %d 0 0 0 0\n", lv_indev_search_obj(lv_layer_top(), &p) != NULL);
    lv_refr_now(d);
    FILE *o = fopen(argv[2], "wb");
    fprintf(o, "P6 466 466 255\n");
    for (int i = 0; i < 466 * 466; i++) {
        uint16_t v = ((uint16_t *)fb)[i];
        fputc((v >> 11) << 3, o); fputc(((v >> 5) & 63) << 2, o); fputc((v & 31) << 3, o);
    }
    fclose(o);
    return 0;
}
'''])


def write_png(path, rgb, w, h):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Overlay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as d:
            ppm = os.path.join(d, "o.ppm")
            out = H.run("#include <stdlib.h>\n" + overlay_program(), args=["50", ppm])
            px = Path(ppm).read_bytes()
        cls.px = px[px.index(b"255\n") + 4:]
        cls.box = {l.split()[0]: tuple(int(x) for x in l.split()[1:]) for l in out.splitlines()}
        if os.environ.get("HWVOL_PNG"):
            write_png(os.environ["HWVOL_PNG"], cls.px, 466, 466)

    def test_built_once_and_never_in_a_fingers_way(self):
        self.assertEqual(self.box["same"][0], 1)
        self.assertEqual(self.box["hit"][0], 0)

    def test_slim_at_the_right_edge_inside_the_glass(self):
        x1, y1, x2, y2 = self.box["box"]
        self.assertLessEqual(x2 - x1, 30)
        self.assertGreater(x1, 466 * 3 // 4)
        self.assertEqual((y1 + y2) // 2, 233)
        ink = [(x, y) for y in range(466) for x in range(466) if max(self.px[(y * 466 + x) * 3:(y * 466 + x) * 3 + 3]) > 8]
        self.assertTrue(ink)
        far = max(math.hypot(x + 0.5 - 233, y + 0.5 - 233) for x, y in ink)
        self.assertLess(far, 233 - 6)                              # all of it inside the round glass

    def test_fill_shows_the_level(self):
        tx1, ty1, tx2, ty2 = self.box["track"]
        fx1, fy1, fx2, fy2 = self.box["fill"]
        self.assertEqual(fy2, ty2)                                 # from the bottom up
        w = tx2 - tx1
        self.assertEqual(fy2 - fy1, w + (ty2 - ty1 - w) * (50 - 10) // 90)   # 50 %
        mid = (tx1 + tx2) // 2
        lit = [y for y in range(ty1, ty2) if self.px[(y * 466 + mid) * 3] > 200]
        self.assertAlmostEqual(len(lit), fy2 - fy1, delta=3)


if __name__ == "__main__":
    unittest.main()
