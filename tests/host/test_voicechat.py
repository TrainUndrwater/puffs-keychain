"""Voice chat (beta), the voice strip (owner approved 19 Dec 2026, 10:05 AM: "build this as a new
experimental user experience within settings ... a new toggle"; spec voice-strip-kit/build-spec.md).

Logic: voicechat_logic.c is compiled and run here: the strip takes samples and scrolls one pill per
85 ms, newest on the right; the left end fades; the fold lands on the bubble with the bubble's own
size; the pixels draw where they should.
Presence (preflash): the setting is in the build with Classic as the default, and every hook is
there and guarded, so Classic stays today's behaviour."""
import ctypes
import pathlib
import re
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"

HIST = 29
PILLS = 28


class Strip(ctypes.Structure):
    _fields_ = [("hist", ctypes.c_uint8 * HIST), ("peak", ctypes.c_uint8), ("next_ms", ctypes.c_int64),
                ("pow_sum", ctypes.c_float), ("pow_n", ctypes.c_int), ("floor_db", ctypes.c_float),
                ("speech_db", ctypes.c_float), ("last", ctypes.c_uint8),
                ("n", ctypes.c_uint16), ("n_voiced", ctypes.c_uint16), ("n_hi", ctypes.c_uint16), ("n_dot", ctypes.c_uint16),
                ("sum_lvl", ctypes.c_float), ("sum_db", ctypes.c_float), ("max_db", ctypes.c_float),
                ("who", ctypes.c_uint8), ("other_floor", ctypes.c_float), ("other_speech", ctypes.c_float)]


class Fold(ctypes.Structure):
    _fields_ = [(n, ctypes.c_float) for n in ("cx", "cy", "pitch", "pill_w", "maxh", "box_w", "box_h", "box_a")]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        so = d / "vc.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "voicechat_logic.c"), "-lm"], check=True)
        lib = cls.lib = ctypes.CDLL(str(so))
        S = ctypes.POINTER(Strip)
        lib.vc_strip_reset.argtypes = [S, ctypes.c_int64]
        lib.vc_strip_feed.argtypes = [S, ctypes.c_float]
        lib.vc_strip_tick.argtypes = [S, ctypes.c_int64]
        lib.vc_strip_frac.argtypes = [S, ctypes.c_int64]
        lib.vc_strip_frac.restype = ctypes.c_float
        lib.vc_level_from_dbfs.argtypes = [ctypes.c_float]
        lib.vc_level_from_dbfs.restype = ctypes.c_float
        lib.vc_pill_x.argtypes = [ctypes.c_int, ctypes.c_float]
        lib.vc_pill_x.restype = ctypes.c_float
        lib.vc_pill_shown.argtypes = [ctypes.c_float]
        lib.vc_pill_shown.restype = ctypes.c_bool
        lib.vc_pill_h.argtypes = [ctypes.c_float] * 3
        lib.vc_pill_h.restype = ctypes.c_float
        lib.vc_pill_alpha.argtypes = [ctypes.c_float, ctypes.c_float]
        lib.vc_pill_alpha.restype = ctypes.c_float
        lib.vc_ease.argtypes = [ctypes.c_float]
        lib.vc_ease.restype = ctypes.c_float
        lib.vc_fold_at.argtypes = [ctypes.c_float, ctypes.c_float, ctypes.c_float, ctypes.POINTER(Fold)]
        lib.vc_wave_from_strip.argtypes = [S, ctypes.POINTER(ctypes.c_uint8)]
        lib.vc_capsule.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int] + [ctypes.c_float] * 5 + [ctypes.c_uint16, ctypes.c_float]
        lib.vc_pills.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_int] + [ctypes.c_float] * 5 + [ctypes.c_uint16]
        lib.vc_downscale565.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
        lib.vc_can_pause.argtypes = [ctypes.c_bool] * 7
        lib.vc_can_pause.restype = ctypes.c_bool
        lib.vc_pack_rows.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
        lib.vc_pack_rows.restype = ctypes.c_size_t
        lib.vc_unpack_rows.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
        lib.vc_unpack_rows.restype = ctypes.c_bool
        lib.vc_bg_mask.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p]
        lib.vc_face_scale.argtypes = [ctypes.c_int, ctypes.c_int]
        lib.vc_frost.argtypes = [ctypes.c_void_p] + [ctypes.c_int] * 7 + [ctypes.c_uint16, ctypes.c_uint8, ctypes.c_void_p]

    def test_the_tests_strip_is_as_big_as_the_real_one(self):
        # a field added in C but not here: the C code writes past the end and Python crashes somewhere else (21 Dec)
        import importlib.util
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "s.c").write_text('#include <stdio.h>\n#include "voicechat_logic.h"\nint main(void) { printf("%zu", sizeof(vc_strip_t)); }')
        subprocess.run(["cc", "-I", str(FW), "-o", str(d / "s"), str(d / "s.c")], check=True)
        real = int(subprocess.run([str(d / "s")], capture_output=True, text=True, check=True).stdout)
        spec = importlib.util.spec_from_file_location("levels", pathlib.Path(__file__).with_name("test_strip_levels.py"))
        levels = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(levels)
        self.assertEqual((ctypes.sizeof(Strip), ctypes.sizeof(levels.Strip)), (real, real))

    def test_in_a_call_you_and_puffs_draw_alike(self):
        # Puffs' own sound is some 30 dB above yours at the mic: each has its own tracking, so both sit near a third
        s = Strip()
        self.lib.vc_strip_reset(ctypes.byref(s), 0)
        self.lib.vc_strip_who.argtypes = [ctypes.POINTER(Strip), ctypes.c_int]
        t, seen = 0, {0: [], 1: []}
        for turn in range(6):
            who = turn % 2
            self.lib.vc_strip_who(ctypes.byref(s), who)
            for i in range(60):
                loud = (-20 if who else -50) if i % 6 < 4 else -80
                self.lib.vc_strip_feed_db(ctypes.byref(s), loud)
                t += 85
                self.lib.vc_strip_tick(ctypes.byref(s), t)
                if turn >= 2 and i % 6 == 3 and i > 12:
                    seen[who].append(s.hist[-1] / 255)
        for who in (0, 1):
            mean = sum(seen[who]) / len(seen[who])
            self.assertTrue(0.2 < mean < 0.6, (who, mean))
            self.assertLessEqual(max(seen[who]), 0.81)

    def strip(self, t0=1000):
        s = Strip()
        self.lib.vc_strip_reset(ctypes.byref(s), t0)
        return s

    # ---- sample push and scroll
    def test_one_pill_per_85_ms_newest_on_the_right(self):
        s = self.strip(0)
        self.lib.vc_strip_feed(ctypes.byref(s), 1.0)
        self.assertEqual(self.lib.vc_strip_tick(ctypes.byref(s), 84), 0)
        self.assertEqual(self.lib.vc_strip_tick(ctypes.byref(s), 85), 1)
        self.assertEqual(s.hist[HIST - 1], 255)
        self.assertEqual(list(s.hist[:HIST - 1]), [0] * (HIST - 1))
        self.lib.vc_strip_feed(ctypes.byref(s), 0.0)
        self.lib.vc_strip_tick(ctypes.byref(s), 170)
        self.assertEqual((s.hist[HIST - 2], s.hist[HIST - 1]), (255, 0))   # it moved one left

    def test_the_pill_takes_the_loudest_sample_since_the_last(self):
        s = self.strip(0)
        for v in (0.2, 0.9, 0.4):
            self.lib.vc_strip_feed(ctypes.byref(s), v)
        self.lib.vc_strip_tick(ctypes.byref(s), 85)
        self.assertEqual(s.hist[HIST - 1], round(0.9 * 255))

    def test_a_stall_catches_up_but_never_more_than_the_strip(self):
        s = self.strip(0)
        self.assertEqual(self.lib.vc_strip_tick(ctypes.byref(s), 85 * 3), 3)
        self.assertEqual(self.lib.vc_strip_tick(ctypes.byref(s), 10 ** 6), HIST)
        self.assertGreater(s.next_ms, 10 ** 6)

    def test_frac_runs_zero_to_one_between_pills(self):
        s = self.strip(0)
        self.assertAlmostEqual(self.lib.vc_strip_frac(ctypes.byref(s), 0), 0.0, places=3)
        self.assertAlmostEqual(self.lib.vc_strip_frac(ctypes.byref(s), 42), 42 / 85, places=3)
        self.assertAlmostEqual(self.lib.vc_strip_frac(ctypes.byref(s), 90), 1.0, places=3)

    def test_level_is_the_voice_arcs_mapping(self):
        f = self.lib.vc_level_from_dbfs
        self.assertEqual(f(-90), 0.0)
        self.assertAlmostEqual(f(-51), 0.5, places=4)
        self.assertEqual(f(0), 1.0)

    def test_positions_slide_left_and_the_newest_enters_on_the_right(self):
        x = self.lib.vc_pill_x
        self.assertAlmostEqual(x(1, 1.0), 96)                 # the oldest shown pill at rest
        self.assertAlmostEqual(x(HIST - 1, 1.0), 96 + 27 * 9)  # the newest at rest: 339
        self.assertFalse(self.lib.vc_pill_shown(x(HIST - 1, 0.0)))   # just pushed: right of the strip
        self.assertTrue(self.lib.vc_pill_shown(x(HIST - 1, 0.5)))
        self.assertLess(x(5, 0.6), x(5, 0.2))                 # moving left as frac grows
        # every shown pill sits in the drawn band
        for i in range(HIST):
            for fr in (0.0, 0.3, 0.99):
                px = x(i, fr)
                if self.lib.vc_pill_shown(px):
                    self.assertGreaterEqual(px - 2.5, 86)
                    self.assertLessEqual(px + 2.5, 86 + 264)

    def test_heights_and_the_band(self):
        self.assertEqual(self.lib.vc_pill_h(0, 5, 62), 5)
        self.assertEqual(self.lib.vc_pill_h(1, 5, 62), 67)
        self.assertLessEqual(67 / 2 + 362, 326 + 72)    # the tallest pill inside the band
        self.assertGreaterEqual(362 - 67 / 2, 326)

    def test_left_fade_and_quiet_dots(self):
        a = self.lib.vc_pill_alpha
        self.assertEqual(a(339, 0.8), 1.0)
        self.assertEqual(a(339, 0.0), 0.5)               # quiet: a dot at half strength
        self.assertLess(a(100, 0.8), 0.25)               # the left end fades out
        self.assertGreater(a(130, 0.8), a(110, 0.8))

    def test_ease_ends(self):
        self.assertEqual(self.lib.vc_ease(0), 0)
        self.assertEqual(self.lib.vc_ease(1), 1)
        self.assertAlmostEqual(self.lib.vc_ease(0.5), 0.5, places=4)
        self.assertEqual(self.lib.vc_ease(2), 1)

    # ---- fold geometry
    def fold(self, e, bx=339.0, by=325.0):
        f = Fold()
        self.lib.vc_fold_at(e, bx, by, ctypes.byref(f))
        return f

    def test_fold_starts_on_the_strip(self):
        f = self.fold(0)
        self.assertAlmostEqual(f.cx, 96 + 27 * 9 / 2)
        self.assertAlmostEqual(f.cy, 362)
        self.assertEqual((f.pitch, f.pill_w, f.maxh, f.box_a), (9, 4, 44, 0))   # 3:23 PM thinner; 3:37 PM 20% taller

    def test_fold_lands_on_the_bubble_with_its_own_size(self):
        f = self.fold(1, 339, 325)
        self.assertAlmostEqual(f.cx, 339)
        self.assertAlmostEqual(f.cy, 325)
        self.assertEqual((f.pitch, f.pill_w, f.maxh, f.box_a), (5, 3, 25, 1))
        # the chat bubble round the voice message: the 138 x 28 wave, 18 / 11 px pads
        self.assertAlmostEqual(f.box_w, 138 + 36)
        self.assertAlmostEqual(f.box_h, 28 + 22)

    def test_the_moving_picture_holds_the_widest_bubble(self):
        f = self.fold(0)
        self.assertLessEqual(f.box_w + 4, 292)
        self.assertLessEqual(f.maxh + f.pill_w + 2, 72)

    def test_the_voice_message_is_the_28_newest(self):
        s = self.strip(0)
        for k in range(HIST):
            s.hist[k] = k
        out = (ctypes.c_uint8 * PILLS)()
        self.lib.vc_wave_from_strip(ctypes.byref(s), out)
        self.assertEqual(list(out), list(range(1, HIST)))

    # ---- pixels
    def test_capsule_over_black_is_opaque_and_antialiased(self):
        w, h = 20, 40
        px = (ctypes.c_uint16 * (w * h))()
        self.lib.vc_capsule(px, None, w, h, 10, 10, 10, 30, 2.5, 0xFFFF, 1.0)
        self.assertEqual(px[20 * w + 10], 0xFFFF)        # the middle, full white
        self.assertEqual(px[20 * w + 2], 0)              # outside: still black
        edge = px[20 * w + 12]                           # the side: partly covered, in between
        self.assertTrue(0 < edge <= 0xFFFF)
        self.assertEqual(px[3 * w + 10], 0)              # past the round end

    def test_capsule_with_alpha_composes(self):
        w, h = 12, 12
        px = (ctypes.c_uint16 * (w * h))()
        a = (ctypes.c_uint8 * (w * h))()
        self.lib.vc_capsule(px, a, w, h, 6, 6, 6, 6, 4, 0x001F, 0.5)    # half-strength blue dot
        self.assertEqual(a[6 * w + 6], 128)
        self.lib.vc_capsule(px, a, w, h, 6, 6, 6, 6, 2, 0xFFFF, 1.0)    # white over it, opaque
        self.assertEqual((a[6 * w + 6], px[6 * w + 6]), (255, 0xFFFF))
        self.assertEqual(a[0], 0)

    def test_pills_draw_28_columns_at_pitch_5(self):
        w, h = 138, 28
        px = (ctypes.c_uint16 * (w * h))()
        a = (ctypes.c_uint8 * (w * h))()
        lv = (ctypes.c_uint8 * PILLS)(*([255] * PILLS))
        self.lib.vc_pills(px, a, w, h, lv, PILLS, w / 2, h / 2, 5, 3, 25, 0xFFFF)
        cols = [x for x in range(w) if a[(h // 2) * w + x] == 255]
        self.assertEqual(len(cols), PILLS * 3)            # 3 px each, the gaps between them clear
        self.assertEqual(cols[0], 0)
        self.assertEqual(cols[-1], w - 1)

    def test_downscale_averages(self):
        sw = 4
        src = (ctypes.c_uint16 * 16)(*([0xF800, 0x0000] * 8))   # red and black columns
        dst = (ctypes.c_uint16 * 4)()
        self.lib.vc_downscale565(src, sw, 4, 4, dst, 2, 2)
        self.assertEqual(dst[0] >> 11, 15)                 # half red

    # ---- the idle pause (the 60 a second tick stops when nothing moves)
    PAUSE_ARGS = ("on", "phase_idle", "talk_busy", "listen_raw", "handsfree", "pal_talking", "pal_settled")
    AT_REST = dict(on=True, phase_idle=True, talk_busy=False, listen_raw=False, handsfree=False,
                   pal_talking=False, pal_settled=True)

    def can_pause(self, **kw):
        st = dict(self.AT_REST, **kw)
        return self.lib.vc_can_pause(*(st[k] for k in self.PAUSE_ARGS))

    def test_the_tick_pauses_when_idle(self):
        self.assertTrue(self.can_pause())                                        # home at rest, beta on
        self.assertTrue(self.can_pause(on=False))                                # Classic: all taken down

    def test_anything_moving_keeps_the_tick(self):
        for k, v in (("phase_idle", False),       # record screen, opening, fold
                     ("talk_busy", True),         # a turn
                     ("listen_raw", True),        # mic held / home's follow-up window
                     ("handsfree", True),         # the mic's pulse
                     ("pal_talking", True),       # the small pal's bob
                     ("pal_settled", False)):     # the pal's stills still to make
            self.assertFalse(self.can_pause(**{k: v}), k)
        self.assertFalse(self.can_pause(on=False, phase_idle=False))             # switching off: the overlay first

    # ---- v2
    def test_live_pal_frames_pack_and_unpack(self):
        w, h = 8, 3
        px = (ctypes.c_uint16 * (w * h))(*([0, 0, 0x1234, 0xF800, 0, 0, 0, 0] + [0] * 8 + [0xFFFF] * 8))
        out = (ctypes.c_uint8 * (h * 4 + w * h * 2))()
        n = self.lib.vc_pack_rows(px, w, h, out)
        self.assertEqual(n, 3 * 4 + 2 * 2 + 0 + 8 * 2)      # black at both ends is left out
        back = (ctypes.c_uint16 * (w * h))(*([0x5555] * (w * h)))
        self.assertTrue(self.lib.vc_unpack_rows(out, n, back, w, h))
        self.assertEqual(list(back), list(px))                # and comes back black
        self.assertFalse(self.lib.vc_unpack_rows(out, n - 1, back, w, h))   # cut short: refused
        self.assertFalse(self.lib.vc_unpack_rows(out, n, back, 4, h))       # too wide for the picture

    # ---- the pal in a circle (owner 19 Dec 11:18 AM: a black square over Messages; "needs to be in a circle")
    def small_pal(self, n=64):
        # a made-up pal: black backdrop, a grey body in the middle with a black eye inside it
        px = (ctypes.c_uint16 * (n * n))()
        for y in range(n // 4, n):
            for x in range(n // 4, 3 * n // 4):
                px[y * n + x] = 0x8410
        px[(n // 2) * n + n // 2] = 0   # the eye: black, but not joined to the edge
        return px

    def test_backdrop_goes_the_pal_stays(self):
        n = 64
        px, a = self.small_pal(n), (ctypes.c_uint8 * (n * n))()
        self.lib.vc_bg_mask(px, n, n, a, (ctypes.c_uint32 * (n * n))())
        self.assertEqual(a[0], 0)                          # the corner: backdrop
        self.assertEqual(a[(n // 2) * n + n // 4 + 1], 255)  # the body
        self.assertEqual(a[(n // 2) * n + n // 2], 255)      # the black eye inside it stays

    def test_frost_blurs_and_tints_only_the_circle(self):
        # Messages' mic as frosted glass (3:15-3:16 PM): text under it shows, softened and lightly tinted
        n, stride = 58, 70
        px = (ctypes.c_uint16 * (stride * n))()
        for y in range(n):
            for x in range(stride):
                px[y * stride + x] = 0xFFFF if (x // 4) % 2 else 0x0000   # sharp white/black stripes: "text"
        before = list(px)
        tmp = (ctypes.c_uint16 * (3 * n * n))()
        self.lib.vc_frost(px, stride, n, n, 29, 29, 29, 3, 0xCE79, 60, tmp)
        self.assertEqual(px[0], before[0])                    # the corner: outside the circle, untouched
        self.assertEqual(px[29 * stride + 60], before[29 * stride + 60])   # outside the rectangle: untouched
        mid = [px[29 * stride + x] >> 11 for x in range(20, 40)]
        self.assertLess(max(mid) - min(mid), 31)              # softened: no longer full black-to-white
        self.assertGreater(max(mid) - min(mid), 0)            # but still there: the text shows through
        self.assertGreater(min(mid), 0)                       # tinted: no pure black left
        # a still, flat area stays the tinted flat colour (blur of flat is flat)
        flat = (ctypes.c_uint16 * (n * n))(*([0x0000] * (n * n)))
        self.lib.vc_frost(flat, n, n, n, 29, 29, 29, 3, 0xCE79, 60, tmp)
        self.assertEqual(flat[29 * n + 29] >> 11, (25 * 60 + 127) // 255)

    def test_face_pal_native_when_close(self):
        self.assertEqual(self.lib.vc_face_scale(360, 340), 256)   # within 15%: its own frames, no scaling
        self.assertEqual(self.lib.vc_face_scale(300, 340), 256)   # never bigger than its frames
        self.assertEqual(self.lib.vc_face_scale(460, 340), 340 * 256 // 460)
        self.assertEqual(self.lib.vc_face_scale(0, 340), 256)


    def test_clock_render_matches_the_font(self):
        # vc_clock_render against the font file itself: every minute of the day fits the buffer made for
        # the widest time, the ink sits inside the line with its feet on the baseline, and the width is the
        # label's (advances, -2 between glyphs)
        import re
        src = (FW / "oswald_180_clock.c").read_text()
        bm_txt = src[src.index("glyph_bitmap[] = {"):]
        bm = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{1,2})\b", bm_txt[:bm_txt.index("};")]))
        lh = int(re.search(r"\.line_height = (\d+)", src).group(1))
        base = int(re.search(r"\.base_line = (\d+)", src).group(1))
        rows = re.findall(r"\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), \.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)", src)[1:]
        class G(ctypes.Structure):
            _fields_ = [("bitmap", ctypes.c_uint32), ("adv", ctypes.c_uint16), ("w", ctypes.c_uint8), ("h", ctypes.c_uint8),
                        ("ox", ctypes.c_int8), ("oy", ctypes.c_int8)]
        g = (G * 11)(*[G(int(b), (int(a) + 8) >> 4, int(w), int(h), int(x), int(y)) for b, a, w, h, x, y in rows])
        self.lib.vc_clock_render.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_int]
        self.lib.vc_clock_width.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int]
        wide = max(x.adv for x in g[:10])
        cmax = 4 * wide + g[10].adv + 4 * -2 + 4                      # as clock_mem
        buf = (ctypes.c_uint8 * (cmax * lh))()
        for t in (b"1:11", b"10:08", b"12:59", b"8:88"):
            w = self.lib.vc_clock_render(t, g, bm, -2, lh, base, buf, cmax)
            self.assertEqual(w, sum(g[c - 48 if c != 58 else 10].adv for c in t) - 2 * (len(t) - 1))
            rows_ink = [y for y in range(lh) if any(buf[y * cmax + x] for x in range(w))]
            self.assertGreater(len(rows_ink), 140)                     # whole ~150 px digits
            self.assertLessEqual(rows_ink[-1], lh - base + 2)          # feet on the baseline (the 0's dips 2)
        for h in range(1, 13):
            for m in range(60):
                self.assertLessEqual(self.lib.vc_clock_width(f"{h}:{m:02d}".encode(), g, -2), cmax)
        # test_clock_scaled_fits_in_place: at 90% (3:35 PM, B), drawn straight from the font into the
        # picture's own colour plane, then packed: every time is over half the widest, so it fits in place
        self.lib.vc_clock_render_scaled.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.c_int,
                                                    ctypes.c_int, ctypes.c_int, ctypes.c_void_p, ctypes.c_int]
        pmax, ch = cmax * 90 // 100 + 1, lh * 90 // 100
        small = (ctypes.c_uint8 * (pmax * ch))()
        for h in range(1, 13):
            for m in (0, 11, 59):
                t = f"{h}:{m:02d}".encode()
                w = self.lib.vc_clock_render_scaled(t, g, bm, -2, lh, base, 90, small, pmax)
                self.assertGreater(w, 0)
                self.assertGreaterEqual(w * 2, pmax, t)
        w = self.lib.vc_clock_render_scaled(b"10:08", g, bm, -2, lh, base, 90, small, pmax)
        ink = [y for y in range(ch) if any(small[y * pmax + x] for x in range(w))]
        self.assertGreater(len(ink), 125)                                 # ~135 px digits
        self.assertGreater(max(small), 240)                               # solid strokes stay solid


class Presence(unittest.TestCase):
    """Preflash: the feature is in the build, off by default, and Classic is untouched."""

    def read(self, name):
        return (FW / name).read_text()

    def test_setting_key_and_classic_default(self):
        vc = self.read("voicechat.c")
        self.assertIn('"chat_style"', vc)
        self.assertRegex(vc, r"uint8_t v = 0;")           # nothing saved: Classic
        self.assertIn("s_on = v == 1;", vc)
        self.assertIn("static bool s_on;", vc)

    def test_built_with_the_firmware(self):
        cm = self.read("CMakeLists.txt")
        self.assertIn('"voicechat.c"', cm)
        self.assertIn('"voicechat_logic.c"', cm)

    def test_settings_rows(self):
        nav = self.read("nav.c")
        self.assertIn('m_group(pg, "UI");', nav)   # renamed (owner, 19 Dec 12:49 PM): the text only
        self.assertIn('i ? "UI v2" : "Classic"', nav)
        self.assertNotIn('"Voice strip (beta)"', nav)
        self.assertIn('"chat_style"', self.read("voicechat.c"))   # the saved choice survives the rename
        self.assertIn("voicechat_set(", nav)
        self.assertIn("voicechat_init();", nav)

    def test_every_hook_is_guarded(self):
        nav = self.read("nav.c")
        for hook in ("voicechat_wave_bubble(", "voicechat_words_in(", "? VC_CHAT_PAD_BOTTOM :"):
            line = next(l for l in nav.splitlines() if hook in l and not l.lstrip().startswith("//"))
            self.assertIn("voicechat_on()", line, hook)
        self.assertNotIn("if (voicechat_on()) opening = false;", nav)   # 3:36 PM: UI v2 Messages on the gradient too
        self.assertIn("if (voicechat_on()) return;", nav)          # partial captions
        self.assertIn("voicechat_on()", next(l for l in self.read("sprites.c").splitlines() if "watch_listening() ||" in l))
        self.assertIn("voicechat_set_asking(mood == MOOD_ASKING);", self.read("avatar.c"))
        talk = self.read("talk.c")
        self.assertIn("bool talk_listening(void)", talk)

    def test_classic_builds_nothing(self):
        vc = self.read("voicechat.c")
        init = vc[vc.index("void voicechat_init(void)"):]
        self.assertIn("if (s_on) start();", init)
        self.assertNotIn("build()", init)                 # no objects, no PSRAM in Classic

    def test_idle_pause_and_wake(self):
        vc = self.read("voicechat.c")
        self.assertIn("static void timer_pause(void)", vc)
        self.assertIn("static void timer_resume(void)", vc)
        self.assertIn("lv_timer_pause(s_timer);", vc)
        self.assertIn("lv_timer_resume(s_timer);", vc)
        tick = vc[vc.index("static void tick(lv_timer_t *tm)"):vc.index("// ---------------------------------------------------------------- hooks")]
        self.assertEqual(tick.count("timer_pause();"), 2)               # at rest, and once off
        self.assertEqual(tick.count("vc_can_pause("), 2)
        for hook in ("void voicechat_set_asking(", "void voicechat_handsfree(", "void voicechat_chat_attach("):
            body = vc[vc.index(hook):]
            body = body[:body.index("\n}") + 2]
            self.assertIn("timer_resume();", body, hook)
        self.assertIn("if (s_timer) { timer_resume(); return; }", vc)  # switched back on
        # activity from elsewhere wakes it, guarded so Classic is untouched
        self.assertIn("if (voicechat_on()) voicechat_wake();", self.read("talk.c"))
        self.assertIn("if (s_speaking_now && voicechat_on()) voicechat_wake();", self.read("main.c"))
        self.assertEqual(self.read("sprites.c").count("if (voicechat_on()) voicechat_wake();"), 2)

    def test_v2_live_pal(self):
        vc, pal = self.read("voicechat.c"), self.read("voicechat_pal.c")
        self.assertIn('"voicechat_pal.c"', self.read("CMakeLists.txt"))
        self.assertIn("vcpal_start()", vc[vc.index("static void rec_begin"):])
        self.assertIn("pal_live_off();", vc[vc.index("static void rec_end"):])
        self.assertIn("vcpal_check(sprites_pal())", vc)
        self.assertIn("vc250-listening.bin", pal)                     # made once per pal, on the card
        self.assertIn("h.src_size == (uint32_t)st.st_size", pal)      # remade only when the pal changes
        self.assertIn('use_log("vpal:', pal)
        self.assertNotRegex(pal, r'"[^"]*vpal[^"]*ms')                 # fps, never ms
        # the home pal's hold bit no longer shares avatar's cover bit (128)
        self.assertIn("#define VC_HOLD      256", vc)
        self.assertIn("void sprites_hold(uint16_t bit, bool on);", self.read("sprites.h"))
        self.assertIn('use_log("vchat: record screen', vc)

    def test_v2_bubble_grows(self):
        vc = self.read("voicechat.c")
        words = vc[vc.index("void voicechat_words_in("):]
        self.assertIn("bubble_grow(", words)
        self.assertIn("lv_anim_set_duration(&a, VC_WORDS_MS);", vc[vc.index("static void grow_start"):])
        self.assertIn("#define VC_WORDS_MS  450", vc)

    def test_no_long_jobs_in_ui_v2(self):
        """Owner, 19 Dec 12:57 PM: no long-running jobs in UI v2. No "Working on it" chip, no collapse
        chevron, no answer card sliding up over a blurred home: every answer comes in Messages."""
        vc, face, nav, talk = self.read("voicechat.c"), self.read("voicechat_face.c"), self.read("nav.c"), self.read("talk.c")
        for gone in ("chip_show(", "s_chip", "vc_chip_shown", "VC_CHIP_AFTER_MS", "voicechat_answer_card", "s_card",
                     "arrival_step", "s_chev", "nav_chat_collapse", "vcface_blur", "vcface_unread", "voicechat_chat_seen"):
            self.assertNotIn(gone, vc, gone)
        for gone in ("voicechat_answer_card", "nav_chat_collapse", "voicechat_chat_seen"):
            self.assertNotIn(gone, nav, gone)
        for gone in ("s_blur_img", "vc_blur565", "s_unread", "s_dot"):
            self.assertNotIn(gone, face, gone)
        for gone in ("vc_job_text", "vc_arrival_at", "vc_blur565", "vc_chip_shown"):
            self.assertNotIn(gone, self.read("voicechat_logic.h"), gone)
        self.assertNotIn("vc_icon_chevron", self.read("vc_icons.h"))
        # the bridge's J frame is still read off the wire (the frame stays in step), then ignored
        self.assertIn("type == 'J'", talk)
        self.assertNotIn("s_job", talk)
        self.assertNotIn("talk_job_label", self.read("talk.h"))

    def test_v2_home_face(self):
        face, vc = self.read("voicechat_face.c"), self.read("voicechat.c")
        self.assertIn('"voicechat_face.c"', self.read("CMakeLists.txt"))
        self.assertIn("&CLOCK_FONT", face)
        self.assertIn("sprites_set_mirror(s_pal);", face)               # the player's own frames, no second decoder
        self.assertIn("vcface_bake(", vc[vc.index("static void bake"):])
        self.assertIn("vcface_tick(now, true, s_phase != VC_IDLE);", vc)
        self.assertIn("vcface_tick(now, false, false);", vc)                    # off: the Pals home back
        self.assertIn("face_show(s_on && !pal_busy && !voicechat_on());", self.read("home_watch.c"))

    def test_v2_review_fixes(self):
        av, vc, face = self.read("avatar.c"), self.read("voicechat.c"), self.read("voicechat_face.c")
        # the face hides the pal through avatar.c's one cover rule (no tug of war over HIDDEN)
        self.assertIn("if (off || s_vcface) lv_obj_add_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);", av)
        self.assertEqual(av.count("!s_face && !s_vcface)"), 2)            # its colours still read under the face
        self.assertIn("avatar_vcface(true);", face)
        self.assertNotIn("LV_OBJ_FLAG_HIDDEN); s_hid_spr", face)
        # no lost wake between the tick's look and its pause
        self.assertIn("if (s_wake_req) { s_paused = false; return; }", vc)
        self.assertIn("s_wake_req = false;", vc[vc.index("static void tick("):])
        # a Wi-Fi pal swap stops the moving-pal maker first (both renames)
        self.assertEqual(self.read("sync.c").count("vcpal_release(1000);"), 2)

    def test_round_pal_everywhere(self):
        vc, w = self.read("voicechat.c"), self.read("watch.c")
        bake = vc[vc.index("static void bake("):vc.index("// ---------------------------------------------------------------- frame counting")]
        self.assertIn("pic_alloc(&s_big, VC_BIG, VC_BIG, true)", bake)
        self.assertIn("vc_bg_mask(pic_rgb(&s_big)", bake)                      # the fold: no square
        self.assertNotIn("s_small", bake)                                      # no Messages pal (1:12 PM)
        self.assertIn("face ? LV_RADIUS_CIRCLE : AW_TILE_R", w)               # the card's tile: round

    def test_face_clock_whole_digits(self):
        # owner photo, 19 Dec 11:21 AM: the clock's digits were cut off at the bottom. Every glyph fits in
        # the font's line, the label's box is that whole line (never a fixed height), and it draws over
        # the pal's opaque frame (made after it), with its baseline at VCF_CLOCK_BASE (187 since 3:35 PM, at 90%).
        import re
        src = (FW / "oswald_180_clock.c").read_text()
        lh = int(re.search(r"\.line_height = (\d+)", src).group(1))
        base = int(re.search(r"\.base_line = (\d+)", src).group(1))
        glyphs = re.findall(r"\.box_h = (\d+), \.ofs_x = -?\d+, \.ofs_y = (-?\d+)\}", src)
        self.assertEqual(len(glyphs), 12)   # the reserved one, 0-9 and ":"
        for h, oy in glyphs[1:]:
            h, oy = int(h), int(oy)
            self.assertGreaterEqual(oy, -base)                # the foot stays inside the line
            self.assertLessEqual(oy + h, lh - base)           # the top too
        self.assertGreaterEqual(max(int(h) for h, _ in glyphs), 140)   # ~150 px digits
        face = self.read("voicechat_face.c")
        b = face[face.index("static void build(void)"):]
        # (12:43 PM: behind the pal) the label is pictured whole, then drawn after the pal above its outline
        self.assertLess(b.index("s_pal = lv_image_create"), b.index("s_clock = lv_obj_create"))
        self.assertIn("int w = vc_clock_render_scaled(s_ctext, s_glyphs, CLOCK_FONT_BITMAP, CLOCK_LS, s_lh,", face)   # straight from the font
        self.assertIn("s_lh = lv_font_get_line_height(&CLOCK_FONT);", face)
        self.assertIn("s_ch = s_lh * VCF_CLOCK_PCT / 100;", face)   # 3:35 PM: 10% shorter
        self.assertIn("VCF_CLOCK_BASE - (s_lh - CLOCK_FONT.base_line) * VCF_CLOCK_PCT / 100", face)
        self.assertIn('"oswald_180_clock.c"', self.read("CMakeLists.txt"))

    def test_face_clock_never_lost(self):
        # owner photo, 19 Dec 2:22 PM: the clock had vanished after dictating and leaving Messages, and came
        # back only when Music was opened and closed. Its picture was a ~200 KB snapshot plus a ~150 KB buffer
        # made each minute; with PSRAM in pieces after the record screen and Messages both failed, and the
        # minute was marked shown anyway. Now: one buffer made at build, nothing allocated per minute, and
        # a missing picture is tried again every 5 s.
        face = self.read("voicechat_face.c")
        bake = face[face.index("static bool clock_bake(void)"):face.index("static void clock_cb(")]
        for alloc in ("heap_caps_malloc", "heap_caps_free", "lv_snapshot_take", "lv_malloc", "lv_draw_buf_create"):
            self.assertNotIn(alloc, bake)
        self.assertNotIn("lv_snapshot", face)
        cb = face[face.index("static void clock_cb("):face.index("static void pal_apply(")]
        self.assertIn("if (m != s_shown_min || !s_cbuf) {", cb)                     # no picture: always again
        self.assertIn("if (!clock_bake()) { lv_timer_set_period(t, 5000); return; }", cb)   # failed: 5 s, not shown
        self.assertLess(cb.index("clock_bake()) {"), cb.index("s_shown_min = m;"))
        b = face[face.index("static void build(void)"):]
        self.assertIn("clock_mem();", b[:b.index("s_clock_t = lv_timer_create")])   # its memory, at build
        self.assertIn("MALLOC_CAP_SPIRAM", face[face.index("static bool clock_mem("):face.index("static bool clock_bake(")])

    def test_face_clock_self_heals_after_every_route(self):
        # 2:27 PM: gone again after the camera player. Each return to home is logged with its route and
        # the clock checked; a missing clock is put back, whatever covered home
        face = self.read("voicechat_face.c")
        cover = face[face.index("static const char *cover_now("):face.index("static void clock_check(")]
        for route in ('"record"', '"camera"', '"music"', '"chat"', '"app"', '"drawer"', '"other"'):
            self.assertIn(route, cover)
        chk = face[face.index("static void clock_check("):face.index("void vcface_tick(")]
        self.assertIn('use_log("vface: home after %s: clock %s%s"', chk)
        self.assertIn("bool missing = wallclock_valid() && (!s_cbuf || hidden || paused);", chk)
        for fix in ("lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_HIDDEN);", "lv_timer_resume(s_clock_t);",
                    "s_shown_min = -1;", "lv_timer_ready(s_clock_t);"):
            self.assertIn(fix, chk)
        tk = face[face.index("void vcface_tick("):]
        self.assertIn("next = now + 1000;", tk)                    # once a second at most, no per-frame work
        self.assertIn("if (!c) clock_check(true, was);", tk)       # whenever home itself is on screen
        self.assertNotIn("ESP_LOGI", chk)                          # battery.log lines, not serial spam

    def test_face_alerts_in_the_status_pill(self):
        # pick B's pill under the clock moved to the status pill on every screen (owner, 12:46-12:47 PM)
        face, w = self.read("voicechat_face.c"), self.read("watch.c")
        self.assertNotIn("vcface_alerts", face + w)
        self.assertIn("ui_status_alerts(n, open_alert_stack);", w)
        self.assertIn("ui_status_pill(vface);", w)
        # the orange badge never shows in UI v2 (home, record screen, Messages)
        self.assertIn("|| home_watch_shown() || vface);", w)
        self.assertIn("ui_status_time(!(vface && home_free));", w)
        self.assertIn("show(s_time, !s_w_notime)", self.read("ui_status.c"))

    def test_strip_ignores_start_chime(self):
        vc = self.read("voicechat.c")
        self.assertIn("audio_chime_done(VC_CHIME_TAIL_MS) ? audio_level_dbfs() : -90.0f", vc)
        self.assertIn("#define VC_CHIME_TAIL_MS 150", vc)
        self.assertEqual(vc.count("vc_strip_feed_db(&s_strip,"), 1)          # no other feed around the gate

    def test_speed_lines(self):
        vc = self.read("voicechat.c")
        self.assertIn('meas_end("vstrip"', vc)
        self.assertIn('meas_end("vchat fold"', vc)
        self.assertIn("use_log(", vc)                       # into battery.log
        self.assertNotRegex(vc, r'"[^"]*vstrip[^"]*ms')     # fps, never ms


if __name__ == "__main__":
    unittest.main()
