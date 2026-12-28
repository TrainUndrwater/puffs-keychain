"""Music's touches, as recorded paths: what may become a volume change.

The ring is the volume on Now playing and Controls: a finger held still on it (RING_HOLD_SLOP px, RING_HOLD_MS) takes
it, with one click, at the CURRENT volume; from there the sweep along the ring moves it up or down from that level,
never to the finger. Moving first is what it is anywhere else (the pull home, a page swipe, a button's tap), and a
touch or a hold alone never sends a volume. Controls has no volume row any more. Fake paths only: nothing here
reaches a speaker.
"""
import ctypes
import math
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
H = (FW / "music_logic.h").read_text()
M = (FW / "music.c").read_text()
MG = {n: i for i, n in enumerate(re.search(r"enum \{ (MG_WAIT[^}]*)\}", H).group(1).replace(" ", "").split(","))}
CAP = 45   # a room's limit (a made-up room)


def path_line(x0, y0, deg, px, ms, hz=60):
    """A straight stroke recorded at the touch rate: (t_ms, x, y) samples, px long over ms."""
    n = max(1, ms * hz // 1000)
    return [(k * ms // n, round(x0 + px * k / n * math.cos(math.radians(deg))),
             round(y0 + px * k / n * math.sin(math.radians(deg)))) for k in range(n + 1)]


def path_hold_then_arc(a0, hold_ms, turn_deg, r=213, turn_ms=800, hz=60):
    """Held still on the ring at angle a0 (a 2 px tremble), then slid along it by turn_deg."""
    pts = []
    n = hold_ms * hz // 1000
    for k in range(n + 1):
        a = math.radians(a0)
        pts.append((k * hold_ms // max(1, n), round(233 + r * math.cos(a)) + (k % 2) * 2, round(233 + r * math.sin(a))))
    m = turn_ms * hz // 1000
    for k in range(1, m + 1):
        a = math.radians(a0 + turn_deg * k / m)
        pts.append((hold_ms + k * turn_ms // m, round(233 + r * math.cos(a)), round(233 + r * math.sin(a))))
    return pts


class Paths(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.music_ring_hit.restype = ctypes.c_bool

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def play(self, pts, v_begin):
        """drag_tick's ring decisions over a recorded path: (what it became, the volumes sent live, sent on release).
        Live sends: at most one per RING_SEND_MS, never the value last sent; release: the last value if it moved."""
        L = self.L
        t0, x0, y0 = pts[0]
        if not L.music_ring_hit(x0, y0):
            return "off", [], None
        mode, live, last_t, v_sent, v = "wait", [], -10**6, v_begin, v_begin
        prev = ds = 0
        for t, x, y in pts[1:]:
            if mode == "wait":
                g = L.music_ring_gesture(x0, y0, x - x0, y - y0, t - t0)
                if g == MG["MG_WAIT"]:
                    continue
                if g == MG["MG_IGNORE"]:
                    return "gesture", [], None   # the pull home / a page / a button, as anywhere
                # a hold or a turn along the ring (27 Dec): from the current volume, counted from here
                mode, prev, ds = "held", L.music_ring_sweep(x, y), 0
                continue
            now = L.music_ring_sweep(x, y)
            ds += L.music_ring_dsweep(prev, now)
            prev = now
            v = L.music_ring_hold_vol(v_begin, ds, CAP)
            p0 = L.music_vol_to_pos_cap(v_begin, CAP)
            lo, hi = -p0 * 2700 // 100, (100 - p0) * 2700 // 100
            ds = max(ds, lo)
            if v_begin <= CAP:
                ds = min(ds, hi)
            if v != v_sent and t - last_t > 300:
                live.append(v); last_t = t; v_sent = v
        if mode == "wait":
            _, x, y = pts[-1]
            return ("tap" if (x - x0) ** 2 + (y - y0) ** 2 <= 100 else "none"), [], None
        return "held", live, (v if v != v_begin else None)

    def test_a_tap_or_a_hold_alone_never_sends(self):
        for a in range(140, 400, 20):
            x, y = round(233 + 213 * math.cos(math.radians(a))), round(233 + 213 * math.sin(math.radians(a)))
            self.assertEqual(self.play([(0, x, y), (120, x + 1, y)], 30), ("tap", [], None), a)     # a tap: the panel
            kind, live, final = self.play(path_hold_then_arc(a, 900, 0), 30)                       # held, not moved
            self.assertEqual((kind, live, final), ("held", [], None), a)

    def test_the_hold_threshold(self):
        self.assertIn("#define RING_HOLD_MS   300", H)
        self.assertIn("#define RING_HOLD_SLOP 10", H)
        self.assertEqual(self.L.music_ring_hold(2, 2, 299), MG["MG_WAIT"])
        self.assertEqual(self.L.music_ring_hold(2, 2, 300), MG["MG_RING"])
        self.assertEqual(self.L.music_ring_hold(7, 7, 300), MG["MG_RING"])     # within 10 px
        self.assertEqual(self.L.music_ring_hold(8, 7, 100), MG["MG_IGNORE"])   # past it before the hold: a gesture
        # slid at 250 ms from the band's inner part: no hold, a gesture; from its outer part, along it: a turn (27 Dec)
        self.assertEqual(self.play(path_hold_then_arc(270, 250, 40, r=175, turn_ms=120), 30)[0], "gesture")
        self.assertEqual(self.play(path_hold_then_arc(270, 250, 40, turn_ms=120), 30)[0], "held")

    def test_pulls_from_the_top_go_home_and_swipes_turn_pages(self):
        for a in range(240, 301, 10):   # the upper arc (nearer the sides a downward pull runs along the ring: a turn)
            x, y = round(233 + 213 * math.cos(math.radians(a))), round(233 + 213 * math.sin(math.radians(a)))
            for slant in (-25, 0, 25):
                self.assertEqual(self.play(path_line(x, y, 90 + slant, 120, 200), 30)[0], "gesture", (a, slant))
        for y in range(180, 300, 20):   # sideways from either side
            for x, deg in ((22, 0), (444, 180)):
                self.assertIn(self.play(path_line(x, y, deg, 150, 180), 30)[0], ("gesture", "off"), (x, y))
        for a in (180, 270, 360):   # a slide along the ring before the hold: a gesture from the band's inner part,
            self.assertEqual(self.play(path_hold_then_arc(a, 120, 30, r=175, turn_ms=1500), 30)[0], "gesture", a)
            self.assertEqual(self.play(path_hold_then_arc(a, 120, 30, turn_ms=1500), 30)[0], "held", a)   # a turn outside

    def test_no_jump_on_hold_and_moves_from_the_current_level(self):
        for a in (150, 270, 380):   # wherever on the ring the finger lands
            kind, live, final = self.play(path_hold_then_arc(a, 400, 27, turn_ms=1200), 20)
            self.assertEqual(kind, "held")
            # 27 degrees clockwise: +10 % of travel from 20's place, whatever angle the finger held at
            want = self.L.music_pos_to_vol_cap(self.L.music_vol_to_pos_cap(20, CAP) + 10, CAP)
            self.assertEqual(final, want, a)
            self.assertTrue(live and live[0] > 20 and live[0] <= want, live)   # the first send: current + delta, no jump
            self.assertTrue(all(20 < v <= want for v in live), live)
        kind, live, final = self.play(path_hold_then_arc(270, 400, -27, turn_ms=1200), 20)   # back: quieter
        self.assertLess(final, 20)

    def test_clamped_to_zero_and_the_limit(self):
        _, live, final = self.play(path_hold_then_arc(150, 400, 260, turn_ms=2500), 30)   # round past the end
        self.assertEqual(final, CAP)
        self.assertTrue(all(v <= CAP for v in live))
        _, live, final = self.play(path_hold_then_arc(390, 400, -260, turn_ms=2500), 10)
        self.assertEqual(final, 0)
        self.assertTrue(all(v >= 0 for v in live))

    def test_a_room_above_its_limit_only_goes_down(self):
        self.assertEqual(self.L.music_ring_hold_vol(60, 0, CAP), 60)      # held: as it was
        self.assertEqual(self.L.music_ring_hold_vol(60, 900, CAP), 60)    # louder: refused
        _, live, final = self.play(path_hold_then_arc(270, 400, 60, turn_ms=1000), 60)
        self.assertTrue(final is None and live == [], (live, final))
        self.assertLess(self.L.music_ring_hold_vol(60, -900, CAP), CAP)   # quieter: down below the limit

    def test_sends_one_at_a_time_and_always_the_last(self):
        d = M[M.index("static void drag_tick(lv_timer_t *t)"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("if (v != v_sent && !vol_in_flight() && now_ms() - sent_at > RING_SEND_MS) {", d)
        self.assertIn("if (v_now != v_begin) s_vol_final = v_now;   // never just for a touch", d)
        self.assertIn("#define RING_SEND_MS 300", M)
        self.assertIn('else if (post_job(J_ACT, "vol", b)) s_vol_sent++;', M)
        self.assertIn("if (!sync_connected()) { if (volj) s_vol_done++; continue; }", M)
        self.assertIn("if (volj) s_vol_done++;\n            continue;", M)
        t = M[M.index("void music_tick(void)"):]
        self.assertIn("if (s_vol_final >= 0 && !vol_in_flight()) {", t)
        self.assertEqual(M.count("send_volume("), 7)   # its definition, the side buttons (2), the panel's slider (live, release), the ring (live, release)

    def test_after_the_hold_nothing_else_starts_and_leaving_ends_it(self):
        d = M[M.index("static void drag_tick(lv_timer_t *t)"):]
        d = d[:d.index("\n}\n")]
        held = d[d.index("if (g == MG_RING || g == MG_TURN) {"):]
        held = held[:held.index("return;")]
        self.assertIn("lv_indev_reset(in, NULL);", held)          # no page, no pull home, no button from here on
        self.assertIn("lv_indev_wait_release(in);", held)
        self.assertIn("bool felt = ui_micro_hold_buzz();", held)
        self.assertIn('use_log("ring hold: buzz %s"', held)
        self.assertIn("v_now = v_begin = v_sent = s_d->now.volume;", held)
        ring = d[d.index("if (mode == D_RING) {"):]
        ring = ring[:ring.index("int now = music_ring_sweep")]
        self.assertIn("if (!s_open || !nav_music_on_top()) {", ring)   # Music left, an alert, a call
        self.assertIn("mode = D_IGNORE;", ring)
        self.assertNotIn("send_volume", ring)
        self.assertIn("if (s_ring_held) ring_hold(false, 0);", M[M.index("void music_hidden(void)"):])

    def test_the_hold_buzz_is_always_felt(self):   # 27 Dec: a buzz when volume mode starts
        u = (FW / "ui_micro.c").read_text()
        f = u[u.index("bool ui_micro_hold_buzz(void)"):]
        f = f[:f.index("\n}\n")]
        self.assertIn("if (haptic_strength() == 0) return false;", f)   # only haptics off stops it
        self.assertNotIn("cam_quiet_now", f)                            # quiet hours: still felt
        self.assertNotIn("audio_incognito", f)                          # Silent: still felt (it has no sound)
        self.assertNotIn("tap_now", f)                                  # never dropped by the tap gate
        self.assertIn('hx_named_index("heavy")', f)                    # firmer than the tap click
        self.assertIn("HX_SOUND_NONE", f)
        self.assertIn("if (haptic_busy()) haptic_stop();", f)          # never queued behind a tick

    def test_swipe_line_not_counting_a_hold(self):
        self.assertIn("if (s_open && music_moving() && !s_vg_on) {", M)

    def test_tap_opens_the_panel_hold_never_does(self):
        d = M[M.index("static void drag_tick(lv_timer_t *t)"):]
        d = d[:d.index("\n}\n")]
        tap = d[d.index("if (mode == D_WAIT) {   // a tap: never a volume"):]
        tap = tap[:tap.index("} else if")]
        self.assertIn("if (rg && s_d->now.nmem > 1) vp_show(true, 0);", tap)
        ring_rel = d[d.index("} else if (mode == D_RING) {"):]
        ring_rel = ring_rel[:ring_rel.index("} else if (mode == D_PAGE)")]
        self.assertNotIn("vp_show", ring_rel)
        held = d[d.index("if (mode == D_RING) {"):d.index("if (mode == D_WAIT && rg)")]
        self.assertNotIn("vp_show", held)

    def test_ring_on_both_pages_controls_centred_without_a_volume_row(self):
        self.assertIn("rg = (s_cur == PG_NOW || s_cur == PG_CTRL) && !vp_open()", M)
        self.assertIn("s_ring = lv_obj_create(lv_obj_get_parent(s_strip));", M)
        self.assertNotIn("pill_make(&s_vsl", M)
        c = M[M.index("static void build_ctrl(lv_obj_t *pg)"):]
        c = c[:c.index("\n}\n")]
        self.assertIn("round_btn(pg, 233, CT_TRANSPORT_Y, CT_PLAY_D,", c)
        vals = {k: int(v) for k, v in re.findall(r"#define (CT_\w+)\s+(\d+)", H)}
        inner = 218 - 16 // 2 - 12   # the held ring's inner edge, less NP_RING_CLEAR
        def far(cx, cy, r): return math.hypot(cx - 233, cy - 233) + r
        self.assertLessEqual(far(233 - vals["CT_SIDE_DX"], vals["CT_TRANSPORT_Y"], vals["CT_SIDE_D"] / 2), inner)
        self.assertLessEqual(far(233, vals["CT_TRANSPORT_Y"], vals["CT_PLAY_D"] / 2), inner)
        self.assertLessEqual(far(233 - vals["CT_SR_DX"], vals["CT_SR_Y"], vals["CT_SR_D"] / 2), inner)
        self.assertLessEqual(math.hypot(vals["CT_ROOM_W"] / 2, 233 - (vals["CT_ROOM_Y"] - 13)), inner)   # the room line's corners
        self.assertEqual(vals["CT_PLAY_D"], 104)


class RemoteFinger(unittest.TestCase):
    def test_no_remote_touch_while_music_is_open(self):   # a stroke on Music can reach real speakers (26 Dec)
        nav = (FW / "nav.c").read_text()
        show = nav[nav.index("bool nav_show(const char *what)"):]
        guard = show.index('if ((!strncmp(what, "stroke ", 7) || !strncmp(what, "fpsswipe ", 9)) && remote_touch_blocked()) {')
        self.assertLess(guard, show.index('if (!strncmp(what, "stroke ", 7)) {'))      # before the stroke itself
        self.assertLess(guard, show.index('if (!strncmp(what, "fpsswipe ", 9))'))
        self.assertGreater(guard, show.index("ok = nav_show(cmd);"))                     # "m3000:stroke ..." comes back through it
        self.assertIn("bool on = nav_music_open();", nav)


if __name__ == "__main__":
    unittest.main()
