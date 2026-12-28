"""Owner, 19 Dec 2:33 PM: on the rest screen a large Z appears at the centre, then slightly off it, and so on.
3:14 PM: "I need a larger one and more in the middle" (the first try, an LVGL snapshot, never showed).
The small Z is scaled up once into one RGB565A8 picture while resting (big_z_logic.c, compiled and run here),
then only moved and faded; given back when the rest screen goes or the green dot takes over."""
import ctypes, pathlib, re, subprocess, tempfile, unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
A = (FW / "avatar.c").read_text()


def body(sig):
    i = A.index(sig)
    return A[i:A.index("\n}\n", i)]


def define(name):
    e = re.search(r"#define %s \(([^)]*)\)" % name, A).group(1)
    return eval(e.replace("/", "//"))


class ZzzHasBigZ(unittest.TestCase):
    def test_only_on_the_zs_stage(self):
        self.assertIn("big_z(stage == 1);", body("void avatar_rest(int stage)"))

    def test_made_once_then_moved(self):
        b = body("static void big_z(bool on)")
        self.assertNotIn("lv_snapshot_take(", b)
        self.assertEqual(b.count("big_z_scale(z0, zzz0_w, zzz0_h, s_big_z_px, BIG_Z_W, BIG_Z_H);"), 1)   # z0: zzz0 inflated (27 Dec)
        self.assertIn(".cf = LV_COLOR_FORMAT_ARGB8888", b)   # the small z's own format (RGB565A8 lost its outline, 3:24 PM)

    def test_given_back(self):
        b = body("static void big_z(bool on)")
        self.assertIn("heap_caps_free(s_big_z_px);", b)
        self.assertIn("lv_image_cache_drop(&s_big_z_dsc);", b)

    def test_logged(self):
        b = body("static void big_z(bool on)")
        self.assertIn('use_log("zzz big: shown, %dx%d, made in %d ms"', b)
        self.assertIn('use_log("zzz big: skipped, no room', b)


class BigZIsBigAndCentred(unittest.TestCase):
    """3:14 PM: larger, and more in the middle."""
    def test_big(self):
        w, h = define("BIG_Z_W"), define("BIG_Z_H")
        self.assertGreaterEqual(h, 150)            # the Z itself (glow aside, ~3/4 of the picture) at least ~110 px of 466
        self.assertLessEqual(h, 200)               # 3:38 PM: "decrease the size by about 25%" (was 264)
        self.assertLess(w * h * 4, 150 * 1024)     # ARGB8888, about 142 KB, only while resting

    def test_centred(self):
        cb = body("static void big_z_step(int32_t v)   // from")
        dx = [int(x) for x in re.search(r"DX\[4\] = \{ ([^}]*) \}", cb).group(1).split(",")]
        dy = [int(x) for x in re.search(r"DY\[4\] = \{ ([^}]*) \}", cb).group(1).split(",")]
        self.assertEqual((dx[0], dy[0]), (0, 0))                 # first right at the centre
        for x, y in zip(dx, dy):
            self.assertLessEqual((x * x + y * y) ** 0.5, 30)    # the others just off it
        self.assertIn("BIG_Z_CX + DX[spot] - BIG_Z_W / 2", cb)
        self.assertIn("BIG_Z_CY + DY[spot] - BIG_Z_H / 2", cb)
        self.assertEqual((define("BIG_Z_CX"), define("BIG_Z_CY")), (233 - 25, 233 + 30))   # 3:55 PM: lower, left


class BigZScale(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "z.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "big_z_logic.c")], check=True)
        cls.f = ctypes.CDLL(str(so)).big_z_scale

    def run_scale(self, src, sw, sh, dw, dh):
        out = (ctypes.c_uint8 * (dw * dh * 4))()
        self.f((ctypes.c_uint8 * len(src))(*src), sw, sh, out, dw, dh)
        return [tuple(out[4 * i:4 * i + 4]) for i in range(dw * dh)]

    def test_flat_white_stays_white_and_opaque(self):
        self.assertEqual(set(self.run_scale([255, 255, 255, 255] * 4, 2, 2, 5, 5)), {(255, 255, 255, 255)})

    def test_no_dark_fringe(self):
        px = self.run_scale([255, 255, 255, 255, 0, 0, 0, 0], 2, 1, 8, 1)
        for b, g, r, a in px:
            if a:
                self.assertEqual((b, g, r), (255, 255, 255))
        self.assertEqual(px[0][3], 255)
        self.assertEqual(px[-1][3], 0)

    def test_same_channel_order_as_the_small_z(self):
        self.assertEqual(set(self.run_scale([230, 82, 151, 255], 1, 1, 3, 3)), {(230, 82, 151, 255)})   # the outline's purple


class BigZMatchesSmallZStyle(unittest.TestCase):
    """3:24 PM: "looks weird": the same Z, just bigger. Scaled from the small z's own picture, same format."""
    def test_from_the_small_z(self):
        b = body("static void big_z(bool on)")
        self.assertIn("const uint8_t *z0 = zzz_use(ZU_BIG, true);", b)
        self.assertIn("big_z_scale(z0, zzz0_w, zzz0_h,", b)
        self.assertAlmostEqual(define("BIG_Z_W") / 102, define("BIG_Z_H") / 110, delta=0.02)   # outline and glow in proportion


class BigZInZzzSequence(unittest.TestCase):
    """3:24 PM: "isn't timing in-line with the others": the fourth beat of the small z's loop, on their clock."""
    def test_same_clock(self):
        fz = body("static void fx_z(void *obj, int32_t v)")
        self.assertIn("if (i == 0) { big_z_step(v); zzz_fps_note(v); }", fz)
        self.assertIn("float u = (v / 1000.0f - i * ZZZ_BEAT) / ZZZ_SLICE;", fz)
        st = body("static void big_z_step(int32_t v)   // from")
        self.assertIn("float t = v / 1000.0f - 3 * ZZZ_BEAT;", st)
        self.assertIn("float u = t / ZZZ_SLICE;", st)
        self.assertIn("float fade = u < 0.3f ? u / 0.3f : (u > 0.7f ? (1 - u) / 0.3f : 1);", fz)
        self.assertIn("float fade = u < 0.3f ? u / 0.3f : (u > 0.7f ? (1 - u) / 0.3f : 1);", st)
        self.assertIn("fx_anim(s_sleep_z[i], fx_z, 0, 1000, ZZZ_LOOP_MS, 0, LV_ANIM_REPEAT_INFINITE);", A)
        self.assertNotIn("big_z_cb", A)   # no loop of its own

    def test_small_z_timing_unchanged(self):
        loop = int(re_def("ZZZ_LOOP_MS")); beat = float(re_def("ZZZ_BEAT").rstrip("f")); sl = float(re_def("ZZZ_SLICE").rstrip("f"))
        self.assertAlmostEqual(loop * beat, 1200, delta=1)   # a beat: as the old 3.6 s loop's thirds
        self.assertAlmostEqual(loop * sl, 1620, delta=1)     # shown 0.45 of the old loop


def spots():
    cb = body("static void big_z_step(int32_t v)   // from")
    dx = [int(x) for x in re.search(r"DX\[4\] = \{ ([^}]*) \}", cb).group(1).split(",")]
    dy = [int(x) for x in re.search(r"DY\[4\] = \{ ([^}]*) \}", cb).group(1).split(",")]
    return dx, dy


def big_frame(v, spot):
    """(x, y, opa) of the big Z at loop step v (0..999) in that spot, as big_z_step places it, or None hidden."""
    dx, dy = spots()
    w, h = define("BIG_Z_W"), define("BIG_Z_H")
    t = v / 1000 - 3 * 0.25
    if t < 0:
        t += 1
    u = t / 0.3375
    if u > 1:
        return None
    fade = u / 0.3 if u < 0.3 else ((1 - u) / 0.3 if u > 0.7 else 1)
    return ((define("BIG_Z_CX") + dx[spot] - w // 2 + int(18 * u)) & ~1,
            (define("BIG_Z_CY") + dy[spot] - h // 2 + 25 - int(50 * u)) & ~1, int(255 * fade))


class BigZNeverOverlapsSmallZ(unittest.TestCase):
    """3:55 PM photo: a small z sat on the big Z's upper half. 10 px apart, boxes (glow included), every step."""
    def test_gap(self):
        zx = [int(x) for x in re.search(r"ZX\[3\] = \{ ([^}]*) \}", A).group(1).split(",")]
        zy = [int(x) for x in re.search(r"ZY\[3\] = \{ ([^}]*) \}", A).group(1).split(",")]
        sizes = [(102, 110), (74, 78), (50, 54)]
        w, h = define("BIG_Z_W"), define("BIG_Z_H")
        small = []
        for i in range(3):
            sw, sh = sizes[i]
            for k in range(101):
                u = k / 100
                x, y = zx[i] - sw // 2 + int(10 * u), zy[i] - sh // 2 + 14 - int(28 * u)
                small.append((x, y, x + sw, y + sh))
        for spot in range(4):
            for v in range(0, 1000, 7):
                f = big_frame(v, spot)
                if not f:
                    continue
                bx0, by0 = f[0], f[1]
                bx1, by1 = bx0 + w, by0 + h
                for x0, y0, x1, y1 in small:
                    apart = bx1 + 10 <= x0 or x1 + 10 <= bx0 or by1 + 10 <= y0 or y1 + 10 <= by0
                    self.assertTrue(apart, (spot, v, (bx0, by0, bx1, by1), (x0, y0, x1, y1)))


class ZNeverVisibleAtReset(unittest.TestCase):
    """3:55 PM: "it drops down for a split second before the littler Z shows up": the spot changed at the
    loop's end while the big Z was still showing. Now it moves on only while unseen; no visible jump."""
    def test_spot_changes_hidden(self):
        cb = body("static void big_z_step(int32_t v)   // from")
        self.assertNotIn("if (v < last) spot", cb)
        self.assertIn("if (u > 1 || (hidden && u > 0.1f)) {", cb)
        self.assertLess(cb.index("hidden = true;"), cb.index("if (hidden) { spot = (spot + 1) & 3; hidden = false; }"))

    def test_two_loops(self):
        hidden, spot, prev = True, 0, None
        for loop in range(2):
            for v in range(0, 1000, 7):
                f = big_frame(v, spot)
                t_ = v / 1000 - 0.75
                u = (t_ + 1 if t_ < 0 else t_) / 0.3375
                if f is None or (hidden and u > 0.1):
                    hidden, prev = True, None
                    continue
                if hidden:
                    spot, hidden = (spot + 1) & 3, False
                    f = big_frame(v, spot)
                    self.assertLess(f[2], 40)   # comes in faint
                elif prev:
                    self.assertLessEqual(abs(f[1] - prev[1]), 4, (loop, v))   # no jump while showing
                    self.assertLessEqual(abs(f[0] - prev[0]), 4, (loop, v))
                prev = f


class SmallZsNudged(unittest.TestCase):
    """Owner 19 Dec 4:55 PM: the second and third z lower and to the left (the third had little room at the rim)."""
    def test_nudge(self):
        self.assertIn("ZNUDGE_X[3] = { 0, -10, -12 }, ZNUDGE_Y[3] = { 0, 10, 12 };", A)
        self.assertIn("ZX[i] = x + ZNUDGE_X[i];", A)
        zx = [int(x) for x in re.search(r"ZX\[3\] = \{ ([^}]*) \}", A).group(1).split(",")]
        zy = [int(x) for x in re.search(r"ZY\[3\] = \{ ([^}]*) \}", A).group(1).split(",")]
        self.assertEqual((zx, zy), ([388, 394, 394], [222, 175, 130]))
        for (x, y), (w, h) in zip(zip(zx, zy), [(102, 110), (74, 78), (50, 54)]):   # each glyph's middle well inside the glass
            self.assertLess(((x + 10 - 233) ** 2 + (y - 233) ** 2) ** 0.5 + min(w, h) / 2, 233)


class ZzzIdleWhenAwake(unittest.TestCase):
    """19 Dec 4:24 PM (screen pass): the z's must not step while the keychain is awake. Their animation starts
    only in the sleeping mood, and every mood change deletes it first (fx_reset), as does the green dot."""
    def test_gated(self):
        starts = [i for i in range(len(A)) if A.startswith("fx_anim(s_sleep_z[i], fx_z,", i)]
        self.assertEqual(len(starts), 1)
        before = A[:starts[0]]
        self.assertEqual(before.rfind("case MOOD_SLEEP:"), before.rfind("case MOOD_"))   # inside MOOD_SLEEP only
        self.assertIn("lv_anim_delete(s_sleep_z[i], fx_z);", body("static void fx_reset(void)"))
        self.assertIn("if (stage >= 2) { fx_reset(); zzz_on(false);", A)


def re_def(name):
    return re.search(r"#define %s\s+(\S+)" % name, A).group(1)


if __name__ == "__main__":
    unittest.main()


class ZzzSmooth(unittest.TestCase):
    """3:38 PM: "their frame rate is pretty rough": ~30 steps a second (was ~7 on the 4.8 s loop), logged."""
    def test_rate(self):
        step = int(re.search(r"#define ZZZ_STEP\s+(\d+)", A).group(1))
        loop = int(re.search(r"#define ZZZ_LOOP_MS\s+(\d+)", A).group(1))
        self.assertGreaterEqual(1000 / (step * loop / 1000), 28)
        fz = body("static void fx_z(void *obj, int32_t v)")
        self.assertIn("v -= v % ZZZ_STEP;", fz)
        self.assertIn('use_log("zzz fps %d', A)
