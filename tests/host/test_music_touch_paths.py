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


class Drag(ctypes.Structure):   # music_logic.h vol_drag_t
    _fields_ = [("pos", ctypes.c_float), ("back", ctypes.c_float), ("begin", ctypes.c_int), ("vol", ctypes.c_int),
                ("cap", ctypes.c_int), ("bank", ctypes.c_int), ("t", ctypes.c_longlong), ("gentle", ctypes.c_bool), ("even", ctypes.c_bool)]


class Paths(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "ml.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "music_logic.c"), "-lm"], check=True)
        cls.L = ctypes.CDLL(str(so))
        cls.L.music_ring_hit.restype = cls.L.music_ring_left.restype = cls.L.music_ring_at_end.restype = ctypes.c_bool
        cls.L.music_vdrag_begin.argtypes = [ctypes.POINTER(Drag), ctypes.c_int, ctypes.c_int, ctypes.c_longlong]
        cls.L.music_vdrag_move.argtypes = [ctypes.POINTER(Drag), ctypes.c_float, ctypes.c_longlong]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def play(self, pts, v_begin, pos=-1):
        """drag_tick's ring decisions over a recorded path: (what it became, the volumes sent live, sent on release).
        Live sends: at most one per RING_SEND_MS, never the value last sent; release: the last value if it moved."""
        L = self.L
        t0, x0, y0 = pts[0]
        end = L.music_ring_at_end(x0, y0, pos)
        if not L.music_ring_hit(x0, y0) and not end:
            return "off", [], None
        mode, live, last_t, v_sent, v = "wait", [], -10**6, v_begin, v_begin
        prev, d, left = 0, Drag(), False
        for t, x, y in pts[1:]:
            if mode == "wait":
                g = L.music_ring_gesture(x0, y0, x - x0, y - y0, t - t0, end)
                if g == MG["MG_WAIT"]:
                    continue
                if g == MG["MG_IGNORE"]:
                    return "gesture", [], None   # the pull home / a page / a button, as anywhere
                # a hold or a turn along the ring (27 Dec): from the current volume, counted from here
                mode, prev = "held", L.music_ring_sweep(x, y)
                L.music_vdrag_begin(d, v_begin, CAP, t)
                d.gentle, first = y0 < 70, g == MG["MG_RING"] and y0 < 190
                continue
            left = left or L.music_ring_left(x, y)
            if left:
                continue
            now = L.music_ring_sweep(x, y)
            if first:                            # held up there: which way it goes first is still open
                g = L.music_ring_gesture(x0, y0, x - x0, y - y0, 0, True)
                left = g == MG["MG_IGNORE"]
                if g != MG["MG_TURN"]:
                    continue
                first = False
            v = L.music_vdrag_move(d, L.music_ring_dsweep(prev, now) * 100 / 2700, t)
            prev = now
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
        self.assertEqual(self.play(path_hold_then_arc(180, 250, 40, r=175, turn_ms=120), 30)[0], "gesture")
        self.assertEqual(self.play(path_hold_then_arc(180, 250, 40, turn_ms=120), 30)[0], "held")

    def test_pulls_from_the_top_go_home_and_swipes_turn_pages(self):
        for a in range(240, 301, 10):   # the upper arc (nearer the sides a downward pull runs along the ring: a turn)
            x, y = round(233 + 213 * math.cos(math.radians(a))), round(233 + 213 * math.sin(math.radians(a)))
            for slant in (-25, 0, 25):
                self.assertEqual(self.play(path_line(x, y, 90 + slant, 120, 200), 30)[0], "gesture", (a, slant))
        for y in range(180, 300, 20):   # sideways from either side
            for x, deg in ((22, 0), (444, 180)):
                self.assertIn(self.play(path_line(x, y, deg, 150, 180), 30)[0], ("gesture", "off"), (x, y))
        for a in (180, 220, 360):   # a slide along the ring before the hold: a gesture from the band's inner part,
            self.assertEqual(self.play(path_hold_then_arc(a, 120, 30, r=175, turn_ms=1500), 30)[0], "gesture", a)
            self.assertEqual(self.play(path_hold_then_arc(a, 120, 30, turn_ms=1500), 30)[0], "held", a)   # a turn outside

    def test_no_jump_on_hold_and_moves_from_the_current_level(self):
        for a in (150, 200, 250, 290, 330, 370):   # wherever on the ring the finger lands 
            kind, live, final = self.play(path_hold_then_arc(a, 400, 27, turn_ms=2400), 20)
            self.assertEqual(kind, "held")
            # 27 degrees clockwise: +10 % of travel from 20's place, whatever angle the finger held at
            want = self.L.music_pos_to_vol_cap(self.L.music_vol_to_pos_cap(20, CAP) + 10, CAP)
            self.assertLessEqual(abs(final - want), 1, a)   # (the held finger trembles by a pixel)
            self.assertTrue(live and live[0] > 20 and live[0] <= want, live)   # the first send: current + delta, no jump
            self.assertTrue(all(20 < v <= want for v in live), live)
        kind, live, final = self.play(path_hold_then_arc(180, 400, -27, turn_ms=1200), 20)   # back: quieter
        self.assertLess(final, 20)

    def test_clamped_to_zero_and_the_limit(self):
        _, live, final = self.play(path_hold_then_arc(150, 400, 260, turn_ms=2500), 30)   # round past the end
        self.assertEqual(final, 45)   # its limit, and 15 over where it began: both here
        self.assertTrue(all(v <= CAP for v in live))
        _, live, final = self.play(path_hold_then_arc(390, 400, -260, turn_ms=2500), 10)
        self.assertEqual(final, 0)
        self.assertTrue(all(v >= 0 for v in live))

    def test_a_room_above_its_limit_only_goes_down(self):
        _, live, final = self.play(path_hold_then_arc(180, 400, 60, turn_ms=1000), 60)   # louder: refused
        self.assertTrue(final is None and live == [], (live, final))
        self.assertLess(self.play(path_hold_then_arc(330, 400, -90, turn_ms=1000), 60)[2], CAP)   # quieter: down below the limit

    # 29 Dec: "ring turn: from 7, 24 deg off the ring, r 214, 61 ms", then "ring hold: 7 -> 45, sent": a pull
    # straight down from the top right, taken for a turn, through the middle
    def test_the_pull_down_that_sent_45(self):
        x, y = round(233 + 214 * math.cos(math.radians(-24))), round(233 + 214 * math.sin(math.radians(-24)))
        self.assertEqual(self.L.music_ring_off_tangent(x, y, 0, 14), 24)
        for ms in (150, 440, 900):
            self.assertEqual(self.play(path_line(x, y, 90, 300, ms), 7), ("gesture", [], None), ms)
        for a in range(-90, -13, 4):   # straight down from anywhere up there, either side, also slanting to the middle
            for side in (a, -180 - a):
                x, y = round(233 + 214 * math.cos(math.radians(side))), round(233 + 214 * math.sin(math.radians(side)))
                for slant in (0, 10, 25):
                    deg = 90 + (slant if x > 233 else -slant)
                    self.assertEqual(self.play(path_line(x, y, deg, 350, 400), 7), ("gesture", [], None), (side, slant))

    def test_the_top_edge_down_is_the_pull_and_along_is_the_volume(self):   # 31 Dec
        for x in range(90, 380, 20):
            for y in (8, 30, 50, 69, 100):
                if not self.L.music_ring_hit(x, y):
                    continue
                for ms in (120, 500, 1500):
                    for deg in range(65, 116, 5):   # down, also slanted
                        self.assertEqual(self.play(path_line(x, y, deg, 300, ms), 12), ("gesture", [], None), (x, y, deg))
                    for deg in range(0, 181, 5):    # any other way: never a jump
                        kind, live, final = self.play(path_line(x, y, deg, 300, ms), 12)
                        self.assertTrue(final is None or final <= (20 if y < 70 else 27), (x, y, deg, final))
                held = [(t, x, y) for t in range(0, 900, 16)] + [(900 + k * 16, x, y + 5 * k) for k in range(60)]
                self.assertEqual(self.play(held, 12), ("held", [], None), (x, y))   # held, then down: nothing

    def test_the_level_s_end_is_grabbed_at_every_level(self):
        L = self.L
        for v in range(0, 46):
            pos = L.music_vol_to_pos_cap(v, CAP)
            a = 135 + 2.7 * pos
            for turn, hold in ((14, 30), (-14, 30), (14, 400), (-14, 400)):
                for r in (195, 213, 226):
                    kind, live, final = self.play(path_hold_then_arc(a, hold, turn, r=r, turn_ms=1500), v, pos)
                    self.assertEqual(kind, "held", (v, turn, hold, r))
                    if turn > 0 and v < 45:
                        self.assertTrue(v < (final or v) <= v + 15, (v, r, final)) if v > 8 else None
                    if turn < 0 and v > 8:
                        self.assertLess(final, v, (v, r))
            x, y = round(233 + 160 * math.cos(math.radians(a))), round(233 + 160 * math.sin(math.radians(a)))
            self.assertTrue(L.music_ring_at_end(x, y, pos))        # the band reaches further in there
            self.assertFalse(L.music_ring_at_end(x, y, pos - 30 if pos > 50 else pos + 30))   # and only there

    def test_from_the_top_louder_is_gentle(self):
        L, d = self.L, Drag()
        L.music_vdrag_begin(d, 20, 100, 0)
        d.gentle = True
        vols = [L.music_vdrag_move(d, 3.0, t) for t in range(16, 4000, 16)]
        self.assertEqual(vols[-1], 28)
        self.assertLessEqual(vols[61], 25)                         # 5 a second
        self.assertEqual(L.music_vdrag_move(d, -100.0, 4016), 0)   # quieter as fast as ever
        self.assertIn("vd.gentle = p0.y < MUSIC_TOP_BAND;", M)

    def test_a_real_turn_still_works_all_round(self):
        for a in range(140, 398, 8):
            for turn in (25, -25):
                kind, live, final = self.play(path_hold_then_arc(a, 30, turn, turn_ms=3000), 20)
                self.assertEqual(kind, "held", (a, turn))
                self.assertTrue(final is not None and (final > 20) == (turn > 0), (a, turn, final))

    def test_a_turn_that_leaves_the_ring_stays_where_it_was(self):
        start = path_hold_then_arc(180, 400, 0)
        t, x, y = start[-1]
        kind, live, final = self.play(start + [(t + 16 * k, x + 6 * k, y) for k in range(1, 70)], 20)   # straight across
        self.assertEqual((kind, live, final), ("held", [], None))
        arc = path_hold_then_arc(180, 400, 30, turn_ms=2500)
        t, x, y = arc[-1]
        before = self.play(arc, 20)[2]
        across = arc + [(t + 16 * k, round(x + (233 - x) * k / 20), round(y + (233 - y) * k / 20)) for k in range(1, 41)]
        self.assertLessEqual(abs(self.play(across, 20)[2] - before), 1)

    def test_up_ten_a_second_and_fifteen_a_gesture(self):
        L, d = self.L, Drag()
        for cap, begin in ((100, 7), (45, 7), (45, 0), (45, 40)):
            L.music_vdrag_begin(d, begin, cap, 0)
            vols = [L.music_vdrag_move(d, 3.0, t) for t in range(16, 4000, 16)]   # as far and as fast as it goes
            for k, v in enumerate(vols):
                self.assertLessEqual(v, begin + 10 * (k + 1) * 16 / 1000 + 0.001)
            self.assertEqual(vols[-1], min(cap, begin + 15), (cap, begin))
            self.assertEqual(L.music_vdrag_move(d, -100.0, 4016), 0)     # down: at once
        L.music_vdrag_begin(d, 10, 100, 0)
        for t in range(16, 3000, 16):
            L.music_vdrag_move(d, 0.0, t)                                 # resting saves nothing up
        self.assertLessEqual(L.music_vdrag_move(d, 60.0, 3016), 11)
        self.assertEqual([L.music_vol_guard(v, f) for v, f in ((45, 7), (20, 7), (3, 7), (45, -1))], [22, 20, 3, 45])

    def test_turning_back_is_felt_at_once(self):
        L, d = self.L, Drag()
        L.music_vdrag_begin(d, 20, 100, 0)
        for t in range(16, 340, 16):
            v = L.music_vdrag_move(d, 4.0, t)      # far ahead of what is shown
        self.assertLess(v, 25)
        self.assertLess(L.music_vdrag_move(d, -6.0, 350), v)
        L.music_vdrag_begin(d, 5, 45, 0)           # past the bottom, then up: from 0, no lost way
        L.music_vdrag_move(d, -300.0, 16)
        self.assertGreater(L.music_vdrag_move(d, 10.0, 400), 0)

    def test_half_a_slider_is_half_its_range(self):   # down from the middle of the travel, along the curve
        L, d = self.L, Drag()
        L.music_vdrag_begin(d, 45, 45, 0)
        self.assertEqual(L.music_vdrag_move(d, -50.0, 16), L.music_pos_to_vol_cap(50, 45))

    def test_a_tile_in_even_steps(self):   # a tile fills by the volume itself, not along the ring's curve: as far as the finger goes
        L, d = self.L, Drag()
        for cap in (45, 60):
            L.music_vdrag_begin(d, cap, cap, 0)
            L.music_vdrag_even(ctypes.byref(d))
            self.assertEqual(L.music_vdrag_move(d, -50.0, 16), (cap + 1) // 2)
        L.music_vdrag_begin(d, 0, 45, 0)
        L.music_vdrag_even(ctypes.byref(d))
        self.assertEqual([L.music_vdrag_move(d, 1.0, t) for t in range(100, 10000, 100)][-1], 15)   # the same 15 a drag

    def test_wired_everywhere(self):
        d = M[M.index("static void drag_tick(lv_timer_t *t)"):]
        d = d[:d.index("\n}\n")]
        self.assertEqual(d.count("music_vdrag_move("), 1)      # the ring
        self.assertEqual((FW / "speaker_tiles.c").read_text().count("music_vdrag_move("), 1)   # the tiles and their bar: the same function
        self.assertIn("r_left = r_left || music_ring_left(p.x, p.y);", d)
        self.assertIn("s_v.bar ? s_bar.vol >= 0 : s_v.t && s_v.t->r.state == ST_IN && !s_v.t->r.guess", (FW / "speaker_tiles.c").read_text())   # not before its volume is known
        self.assertIn("&& !s_d->now.vol_known) { mode = D_IGNORE; return; }", d)
        self.assertIn("    v = music_vol_guard(v, from);\n", M[M.index("static void send_volume("):][:200])
        self.assertEqual(M.count('send_volume("", v, -1, s_vol_drag);'), 2)   # only the side buttons go without a gesture's guard
        n, h = (FW / "nav.c").read_text(), (FW / "haptic_lab.c").read_text()
        self.assertIn("static pill_t s_vol_pill = { .min = 10, .vol = true };", n)
        self.assertIn("mode = (pl->vol && drag_from_top(p.y)) ||", n)
        self.assertIn("mode == 0 && !pl->vol && ", n)                # a tap does nothing
        self.assertIn("pl->vol ? drag_val_move(&dv, p.x)", n)
        self.assertIn("mode = s->vol && drag_from_top(p.y) ? 2 : 0;", h)
        self.assertIn("mode == 0 && !s->vol;", h)
        self.assertIn("s->vol = true;", h[h.index("static void click_vol_slider("):][:400])
        s = (FW / "sonos_direct.c").read_text()
        self.assertIn("return *v ? atoi(v) : -1;", s)             # no answer is not 0
        self.assertIn("if (s_bal.base[k] < 0) { ++*silent; continue; }", s)
        self.assertEqual(re.search(r"#define DRAG_TOP_PX (\d+)", (FW / "drag_logic.h").read_text()).group(1),
                         re.search(r"#define MUSIC_TOP_BAND (\d+)", H).group(1))

    def test_sends_one_at_a_time_and_always_the_last(self):
        d = M[M.index("static void drag_tick(lv_timer_t *t)"):]
        d = d[:d.index("\n}\n")]
        self.assertIn("if (v != v_sent && !vol_in_flight() && now_ms() - sent_at > RING_SEND_MS) {", d)
        self.assertIn("if (n_sent || v_now != v_begin) { s_vol_final = v_now; s_vol_from = v_begin; s_vol_final_drag = s_vol_drag; }   // never just for a touch", d)
        self.assertIn("#define RING_SEND_MS 300", M)
        self.assertIn('else if (post_job(J_ACT, "vol", b)) s_vol_sent++;', M)
        self.assertIn("if (!sync_connected()) { if (volj) s_vol_done++; continue; }", M)
        self.assertIn("if (volj) s_vol_done++;\n            if (j.k == J_ACT && !strcmp(j.a, \"play\")) play_answered(n > 0);\n            continue;", M)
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
        self.assertIn("if (s_open && music_moving() && !s_vg_on && !speaker_tiles_up()) {", M)

    def test_tap_opens_the_panel_hold_never_does(self):
        d = M[M.index("static void drag_tick(lv_timer_t *t)"):]
        d = d[:d.index("\n}\n")]
        tap = d[d.index("if (mode == D_WAIT) {   // a tap: never a volume"):]
        tap = tap[:tap.index("} else if")]
        self.assertIn("if (rg && s_d->now.nmem > 1) pick_show(true);", tap)
        ring_rel = d[d.index("} else if (mode == D_RING) {"):]
        ring_rel = ring_rel[:ring_rel.index("} else if (mode == D_PAGE)")]
        self.assertNotIn("pick_show", ring_rel)
        held = d[d.index("if (mode == D_RING) {"):d.index("if (mode == D_WAIT && rg)")]
        self.assertNotIn("pick_show", held)

    def test_ring_on_both_pages_controls_centred_without_a_volume_row(self):
        self.assertIn("rg = (s_cur == PG_NOW || s_cur == PG_CTRL) && !gp_spring_running(&s_off) && ring_band(p);", M)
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
        show = nav[nav.index("static bool show_do(const char *what)"):]
        guard = show.index('if ((!strncmp(what, "stroke ", 7) || !strncmp(what, "fpsswipe ", 9)) && remote_touch_blocked()) {')
        self.assertLess(guard, show.index('if (!strncmp(what, "stroke ", 7)) {'))      # before the stroke itself
        self.assertLess(guard, show.index('if (!strncmp(what, "fpsswipe ", 9))'))
        self.assertGreater(guard, show.index("ok = nav_show(cmd);"))                     # "m3000:stroke ..." comes back through it
        self.assertIn("bool on = nav_music_open();", nav)


if __name__ == "__main__":
    unittest.main()
