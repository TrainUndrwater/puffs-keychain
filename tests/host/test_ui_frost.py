"""The clear glass on home and while talking (27 Dec, the approved design): two 84 px glass buttons, one glass bar whose
round ends are exactly those buttons, everything inside the round glass. The glass's sums (ui_frost_logic.c) are
compiled and run: drawn strip by strip as LVGL does, it comes out as if drawn whole, and a redraw over a still
background never blurs again."""
import ctypes
import math
import pathlib
import re
import subprocess
import tempfile
import time
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"


def read(name):
    return (FW / name).read_text()


def defines(*names):
    """The numbers the firmware says, worked out by the C compiler from its own #defines."""
    lines = [l for f in ("home_mic.h", "voicechat_logic.h") for l in read(f).splitlines() if l.startswith("#define")]
    for f in ("voicechat.h", "voicechat.c"):
        lines += [l for l in read(f).splitlines() if re.match(r"#define (VC_CAP_|VC_STOP_|VC_ARROW_X|VC_RING_D|VC_CHAT_PAD)", l)]
    src = "#include <stdio.h>\n" + "\n".join(lines) + "\nint main(void){\n" + "".join(
        f'printf("%g\\n", (double)({n}));\n' for n in names) + "return 0;}\n"
    with tempfile.TemporaryDirectory() as t:
        (pathlib.Path(t) / "d.c").write_text(src)
        subprocess.run(["cc", "-w", "-o", f"{t}/d", f"{t}/d.c"], check=True)
        out = subprocess.run([f"{t}/d"], capture_output=True, text=True, check=True).stdout.split()
    return dict(zip(names, map(float, out)))


class Layout(unittest.TestCase):
    N = ("HOME_BTN_D", "HOME_MIC_CX", "HOME_MIC_CY", "HOME_MUSIC_CX", "HOME_MUSIC_CY", "VC_CAP_X", "VC_CAP_W", "VC_CAP_H",
         "VC_CAP_TOP", "VC_STOP_D", "VC_STOP_SQ", "VC_ARROW_X", "VC_Y", "VC_RING_D", "VC_X0", "VC_RIGHT", "VC_PILL_W",
         "VC_PILL_MAXH", "VC_BAND_X", "VC_BAND_Y", "VC_BAND_W", "VC_BAND_H", "VC_CHAT_PAD_BOTTOM")

    @classmethod
    def setUpClass(cls):
        cls.d = defines(*cls.N)

    def inside(self, cx, cy, r):
        self.assertLessEqual(math.hypot(cx - 233, cy - 233) + r, 233, (cx, cy, r))

    def test_the_numbers(self):
        d = self.d
        self.assertEqual(d["HOME_BTN_D"], 84)
        self.assertEqual((d["HOME_MUSIC_CX"], d["HOME_MUSIC_CY"]), (93, 354))
        self.assertEqual((d["HOME_MIC_CX"], d["HOME_MIC_CY"]), (373, 354))
        self.assertEqual((d["VC_CAP_X"], d["VC_CAP_X"] + d["VC_CAP_W"], d["VC_CAP_H"]), (51, 415, 84))
        self.assertEqual(d["VC_CAP_TOP"] + d["VC_CAP_H"] / 2, 354)
        self.assertEqual((d["VC_STOP_D"], d["VC_STOP_SQ"], d["VC_ARROW_X"], d["VC_Y"]), (68, 22, 373, 354))
        self.assertEqual(d["VC_PILL_W"] + d["VC_PILL_MAXH"], 50)           # the tallest bar ~50 px

    def test_the_bars_ends_are_the_buttons(self):
        d = self.d
        r = d["VC_CAP_H"] / 2
        self.assertEqual(r, d["HOME_BTN_D"] / 2)
        self.assertEqual((d["VC_CAP_X"] + r, d["VC_CAP_TOP"] + r), (d["HOME_MUSIC_CX"], d["HOME_MUSIC_CY"]))
        self.assertEqual((d["VC_CAP_X"] + d["VC_CAP_W"] - r, d["VC_CAP_TOP"] + r), (d["HOME_MIC_CX"], d["HOME_MIC_CY"]))
        self.assertIn("_Static_assert(VC_CAP_X + VC_CAP_H / 2 == HOME_MUSIC_CX", read("voicechat.c"))

    def test_everything_inside_the_round_glass(self):
        d = self.d
        r = d["HOME_BTN_D"] / 2
        for cx in (d["HOME_MUSIC_CX"], d["HOME_MIC_CX"]):   # the buttons, so the bar's ends (its middle is nearer)
            self.inside(cx, d["HOME_MIC_CY"], r)
            self.assertAlmostEqual(233 - (math.hypot(cx - 233, d["HOME_MIC_CY"] - 233) + r), 6, delta=0.1)   # 6 px in
        self.inside(d["VC_ARROW_X"], d["VC_Y"], d["VC_STOP_D"] / 2)
        self.inside(d["HOME_MIC_CX"], d["HOME_MIC_CY"], d["VC_RING_D"] / 2)   # Messages' hands-free ring

    def test_the_waveform_fits_the_bar(self):
        d = self.d
        lo = d["VC_X0"] - 6 - d["VC_PILL_W"] / 2                     # the oldest as it slides out
        hi = d["VC_RIGHT"] + 6 + d["VC_PILL_W"] / 2                  # the newest as it slides in
        self.assertGreaterEqual(lo, d["VC_BAND_X"])
        self.assertLessEqual(hi, d["VC_BAND_X"] + d["VC_BAND_W"])
        self.assertLess(hi, d["VC_ARROW_X"] - d["VC_STOP_D"] / 2)    # clear of Stop
        self.assertAlmostEqual(lo, 84, delta=4)
        self.assertAlmostEqual(hi, 318, delta=5)
        half = (d["VC_PILL_W"] + d["VC_PILL_MAXH"]) / 2
        self.assertLessEqual(d["VC_BAND_Y"], d["VC_Y"] - half)
        self.assertGreaterEqual(d["VC_BAND_Y"] + d["VC_BAND_H"], d["VC_Y"] + half)
        self.assertGreater(d["VC_BAND_X"], d["VC_CAP_X"] + 20)       # inside the bar's left round end

    def test_messages_newest_clears_the_mic(self):
        d = self.d
        self.assertLessEqual(466 - d["VC_CHAT_PAD_BOTTOM"], d["HOME_MIC_CY"] - d["HOME_BTN_D"] / 2 - 8)

    def test_one_glass_for_all(self):
        hm, vc = read("home_mic.c"), read("voicechat.c")
        self.assertIn("ui_frost_button(lv_layer_top(), HOME_BTN_D, HOME_MIC_CX, HOME_MIC_CY, &vc_icon_mic, &ui_frost_clear)", hm)
        self.assertIn("ui_frost_button(lv_layer_top(), HOME_BTN_D, HOME_MUSIC_CX, HOME_MUSIC_CY, &vc_icon_note, &ui_frost_clear)", hm)
        self.assertIn("tile_button(&home_tile_sonos_on, HOME_MUSIC_CX, HOME_MUSIC_CY, music_cb)", hm)   # playing: the gradient
        self.assertIn("s_cap = ui_frost_bar(s_ov, VC_CAP_X, VC_CAP_TOP, VC_CAP_W, VC_CAP_H, &ui_frost_clear);", vc)
        self.assertIn("ui_frost_button(s_sheet, HOME_BTN_D, VC_MSG_MIC_X, VC_MSG_MIC_Y, &vc_icon_mic, &ui_frost_clear)", vc)
        self.assertIn("s_send = circle(s_ov, VC_STOP_D, VC_STOP);", vc)
        self.assertIn("#define VC_STOP      0xFF9F0A", vc)
        f = read("ui_frost.c")
        self.assertIn("ui_frost_clear = { .tint = 0x787882, .tint_a = 102, .blur = 14, .rim_opa = 41, .rim_top_opa = 97 }", f)
        self.assertIn('"ui_frost_logic.c"', read("CMakeLists.txt"))

    def test_talking_is_one_look(self):
        vc = read("voicechat.c")
        b = vc[vc.index("static void rec_begin(bool from_chat, int64_t now)"):]
        b = b[:b.index("\n}\n")]
        self.assertIn("lv_obj_set_style_bg_opa(s_ov, LV_OPA_TRANSP, 0);", b)   # no black record screen on home
        self.assertIn("hide(s_cap, false);", b)
        self.assertNotIn("s_ov_pal", vc)   # no big pal at all (28 Dec)
        self.assertIn("join_begin(risen);", b)
        self.assertIn("vc_hold(from_chat);", b)   # the face behind keeps playing on home, held under Messages (27 Dec)
        j = vc[vc.index("static void join_begin(bool risen)"):]
        self.assertIn("lv_anim_set_values(&a, VC_CAP_H, VC_CAP_W);", j)         # from the mic's circle to the whole bar
        self.assertIn("#define VC_JOIN_MS   200", vc)
        self.assertIn("if (fps < VC_JOIN_FPS) s_join_plain = true;", vc)


class Glass(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = pathlib.Path(cls.tmp.name) / "uf.so"
        probe = pathlib.Path(cls.tmp.name) / "probe.c"   # what frost_cb reads of the glass
        probe.write_text('#include "ui_frost_logic.h"\nint uf_test_fresh(const uf_glass_t *g) { return g->fresh; }\n')
        subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-I", str(FW), "-o", str(so), str(FW / "ui_frost_logic.c"),
                        str(probe), "-lm"], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.uf_bytes.restype = ctypes.c_size_t
        cls.lib.uf_capture.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    class Look(ctypes.Structure):
        _fields_ = [("tint", ctypes.c_uint16), ("tint_a", ctypes.c_uint8), ("blur", ctypes.c_uint8),
                    ("rim_a", ctypes.c_uint8), ("rim_top_a", ctypes.c_uint8)]

    LOOK = Look(0x7BD0, 102, 14, 41, 97)   # RGB(120,120,130) as RGB565

    def glass(self, w, h):
        g = (ctypes.c_uint8 * 128)()   # uf_glass_t (generous)
        mem = (ctypes.c_uint8 * self.lib.uf_bytes(w, h))()
        self.lib.uf_init(g, w, h, mem)
        return g, mem

    def scene(self, w, h, seed=1):
        px = (ctypes.c_uint16 * (w * h))()
        for y in range(h):
            for x in range(w):
                px[y * w + x] = 0xFFFF if ((x + seed * 7) // 9 + y // 13) % 2 else 0x1082 * ((x * y) % 7)
        return px

    def draw(self, px, w, h, g, strip, show_w=None):
        """As LVGL does: strip-tall pieces, each captured then composited; a blur at most once a frame."""
        out = (ctypes.c_uint16 * (w * h))(*px)
        blurred = False
        for y0 in range(0, h, strip):
            y1 = min(h, y0 + strip) - 1
            p = ctypes.byref(out, y0 * w * 2)
            self.lib.uf_capture(g, p, w, 0, y0, w - 1, y1)
            if not blurred:
                self.lib.uf_blur(g, ctypes.byref(self.LOOK))
                blurred = True
            self.lib.uf_composite(g, p, w, 0, y0, w - 1, y1, w, h, show_w or w, ctypes.byref(self.LOOK))
        return out

    def test_strips_draw_as_whole_once_settled(self):
        # 12-line strips (the firmware's draw buffer): the first frame may lag, the settle redraw matches one piece
        w, h = 364, 84
        px = self.scene(w, h)
        g1, m1 = self.glass(w, h)
        self.draw(px, w, h, g1, 12)
        a = self.draw(px, w, h, g1, 12)       # the timer's redraw: nothing new captured, blurred from all of it
        g2, m2 = self.glass(w, h)
        self.draw(px, w, h, g2, h)
        b = self.draw(px, w, h, g2, h)
        self.assertEqual(list(a), list(b))    # no seams between strips

    def test_a_still_background_is_not_blurred_again(self):
        w, h = 84, 84
        px = self.scene(w, h)
        g, m = self.glass(w, h)
        self.draw(px, w, h, g, 12)
        self.assertFalse(self.lib.uf_capture(g, px, w, 0, 0, w - 1, h - 1))   # the waveform's frame over a still face
        px2 = self.scene(w, h, seed=2)
        self.assertTrue(self.lib.uf_capture(g, px2, w, 0, 0, w - 1, h - 1))   # a face frame: blurred again

    def test_only_the_shape_changes(self):
        w, h = 84, 84
        px = self.scene(w, h)
        g, m = self.glass(w, h)
        out = self.draw(px, w, h, g, h)
        self.assertEqual(out[0], px[0])                       # the box's corner: outside the circle
        self.assertEqual(out[w - 1], px[w - 1])
        mid = [out[42 * w + x] >> 11 for x in range(30, 54)]
        self.assertLess(max(mid) - min(mid), 6)               # blurred: the stripes are gone

    def test_flat_background_and_the_rim(self):
        w, h = 364, 84
        px = (ctypes.c_uint16 * (w * h))(*([0x0000] * (w * h)))
        g, m = self.glass(w, h)
        out = self.draw(px, w, h, g, h)
        c = out[42 * w + 182]                                  # the middle: black under 40% of the tint
        self.assertAlmostEqual(c >> 11, round(120 * 102 / 255 / 8), delta=1)
        top, bottom = out[0 * w + 182], out[(h - 1) * w + 182]
        self.assertGreater(top >> 11, bottom >> 11)            # the rim brighter along the top edge
        self.assertGreater(bottom >> 11, c >> 11)              # but there all round
        # no memory: the same tint, flat
        flat = (ctypes.c_uint16 * (w * h))(*px)
        self.lib.uf_composite(None, flat, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(self.LOOK))
        self.assertAlmostEqual(flat[42 * w + 182] >> 11, c >> 11, delta=1)

    def test_the_join_shows_only_its_right_end(self):
        w, h = 364, 84
        px = (ctypes.c_uint16 * (w * h))(*([0x0000] * (w * h)))
        g, m = self.glass(w, h)
        out = self.draw(px, w, h, g, h, show_w=84)
        self.assertEqual(out[42 * w + 100], 0)                 # the left of the bar: not there yet
        self.assertNotEqual(out[42 * w + 322], 0)              # the mic's circle: glass

    def test_the_buttons_full_size_glass_matches(self):
        # 27 Dec, speed over a playing face: a button keeps its glass at full size (pic), stretched once per blur;
        # each strip's inside is then a row copy. It draws what the per-strip stretch drew.
        w, h = 84, 84
        px = self.scene(w, h)
        g1, m1 = self.glass(w, h)
        a = self.draw(px, w, h, g1, 12)
        a = self.draw(px, w, h, g1, 12)
        g2, m2 = self.glass(w, h)
        pic = (ctypes.c_uint16 * (w * h))()
        self.lib.uf_set_pic(g2, pic)
        b = self.draw(px, w, h, g2, 12)
        b = self.draw(px, w, h, g2, 12)
        self.assertEqual(list(a[42 * w + 10:42 * w + 74]), list(b[42 * w + 10:42 * w + 74]))   # the inside: exact
        for i in range(w * h):                                  # the rim: within a step of RGB565
            for sh, m in ((11, 31), (5, 63), (0, 31)):
                self.assertLessEqual(abs((a[i] >> sh & m) - (b[i] >> sh & m)), 2, i)
        t = time.perf_counter()
        for i in range(50):
            self.lib.uf_composite(g1, a, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(self.LOOK))
        slow = time.perf_counter() - t
        t = time.perf_counter()
        for i in range(50):
            self.lib.uf_composite(g2, b, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(self.LOOK))
        fast = time.perf_counter() - t
        print(f"\nglass: a button's composite on the host {slow / 50 * 1e6:.0f} us stretched, {fast / 50 * 1e6:.0f} us from pic")
        self.assertLess(fast, slow)

    def frame(self, px, w, h, g, strip):
        """As frost_cb does since 27 Dec: before a frame's first capture, a blur from the last frames' whole capture
        (the first sight: after it); then each strip captured and composited from that one blur."""
        out = (ctypes.c_uint16 * (w * h))(*px)
        first = True
        for y0 in range(0, h, strip):
            y1 = min(h, y0 + strip) - 1
            p = ctypes.byref(out, y0 * w * 2)
            fresh = bool(self.lib.uf_test_fresh(g))
            if first and not fresh:
                self.lib.uf_blur(g, ctypes.byref(self.LOOK))
            self.lib.uf_capture(g, p, w, 0, y0, w - 1, y1)
            if first and fresh:
                self.lib.uf_blur(g, ctypes.byref(self.LOOK))
            first = False
            self.lib.uf_composite(g, p, w, 0, y0, w - 1, y1, w, h, w, ctypes.byref(self.LOOK))
        return out

    def test_no_seam_when_the_face_moves(self):
        # 27 Dec: a seam across the buttons where a 48-row strip boundary crossed them (the blur from a part-captured
        # frame). Every strip of a frame must come from one blur of one whole earlier frame.
        for w, h in ((84, 84), (364, 84)):
            for strip in (12, 24, 40, 48):
                a, b = self.scene(w, h, seed=1), self.scene(w, h, seed=5)   # the face, then its next frame
                g, m = self.glass(w, h)
                self.frame(a, w, h, g, strip)
                self.frame(a, w, h, g, strip)      # settled on frame a
                got = self.frame(b, w, h, g, strip)
                ref, mr = self.glass(w, h)         # frame a captured whole, blurred once, over frame b
                self.lib.uf_capture(ref, a, w, 0, 0, w - 1, h - 1)
                self.lib.uf_blur(ref, ctypes.byref(self.LOOK))
                want = (ctypes.c_uint16 * (w * h))(*b)
                self.lib.uf_composite(ref, want, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(self.LOOK))
                self.assertEqual(list(got), list(want), (w, strip))
                # the old order (blur after the first strip's capture) mixed the two frames: this test sees it
                g2, m2 = self.glass(w, h)
                self.draw(a, w, h, g2, strip)
                self.draw(a, w, h, g2, strip)
                self.assertNotEqual(list(self.draw(b, w, h, g2, strip)), list(want), (w, strip))
                got = self.frame(b, w, h, g, strip)   # the settle redraw: frame b whole
                ref, mr = self.glass(w, h)
                self.lib.uf_capture(ref, b, w, 0, 0, w - 1, h - 1)
                self.lib.uf_blur(ref, ctypes.byref(self.LOOK))
                want = (ctypes.c_uint16 * (w * h))(*b)
                self.lib.uf_composite(ref, want, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(self.LOOK))
                self.assertEqual(list(got), list(want), (w, strip))
        f = read("ui_frost.c")
        cb = f[f.index("static void frost_cb"):]
        cb = cb[:cb.index("\n}\n")]
        self.assertIn("bool first = s->cap_frame != s_frame;", cb)
        self.assertIn("!hold && first && g->stale && !g->fresh && now - s->blur_ms >= every", cb)
        self.assertLess(cb.index("uf_blur(g, &k);"), cb.index("uf_capture(g, p"))   # the blur before any capture
        self.assertEqual(cb.count("uf_blur(g, &k);"), 2)                             # (and the first-sight one)
        self.assertIn("if (!tint && first && g->fresh)", cb)
        self.assertNotIn("blur_frame", f)

    def test_a_playing_face_blurs_seldom(self):
        f = read("ui_frost.c")
        self.assertIn('#include "sprites.h"', f)
        self.assertIn("#define UI_FROST_FACE_BLUR_MS 250", f)            # every 4th face frame at most (15 fps)
        self.assertIn("bool face = sprites_face_refresh();", f)
        self.assertIn("uint32_t every = face ? (bar ? UI_FROST_FACE_BAR_BLUR_MS : UI_FROST_FACE_BLUR_MS) : UI_FROST_BLUR_MS;", f)   # the bar: 500 ms (test_talkbar_speed.py)
        self.assertIn("now - s->blur_ms >= every", f)
        # no settle redraw of the whole circles between face frames
        self.assertIn("s->face ? UI_FROST_FACE_SETTLE_MS : UI_FROST_SETTLE_MS", f)
        self.assertIn("#define UI_FROST_FACE_SETTLE_MS 400", f)
        self.assertIn("uf_set_pic(&s->g, s_pics", f)                    # the buttons' full-size glass
        self.assertIn("#define UI_FROST_FACE_TINT_ONLY 0", f)           # the fallback, off
        self.assertIn("memcpy(row + f0, pic + f0", read("ui_frost_logic.c"))

    def test_memory_and_host_speed(self):
        b = self.lib.uf_bytes
        area = b(364, 84) + 3 * b(84, 84)
        self.assertLessEqual(area, 65 * 1024)
        f = read("ui_frost.c")
        self.assertIn("#define UI_FROST_AREA (UF_BYTES(UI_FROST_MAX_W, UI_FROST_MAX_H) + 3 * UF_BYTES(UI_FROST_MAX_H, UI_FROST_MAX_H))", f)
        w, h = 364, 84
        px = self.scene(w, h)
        g, m = self.glass(w, h)
        t = time.perf_counter()
        for i in range(20):
            self.lib.uf_capture(g, px, w, 0, 0, w - 1, h - 1)
            self.lib.uf_blur(g, ctypes.byref(self.LOOK))
        blur_us = (time.perf_counter() - t) / 20 * 1e6
        out = (ctypes.c_uint16 * (w * h))(*px)
        t = time.perf_counter()
        for i in range(20):
            self.lib.uf_composite(g, out, w, 0, 0, w - 1, h - 1, w, h, w, ctypes.byref(self.LOOK))
        comp_us = (time.perf_counter() - t) / 20 * 1e6
        print(f"\nglass: area {area} bytes; the bar on the host: capture+blur {blur_us:.0f} us, composite {comp_us:.0f} us")


if __name__ == "__main__":
    unittest.main()
