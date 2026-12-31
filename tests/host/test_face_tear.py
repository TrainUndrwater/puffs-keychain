"""The TE hold for home-face frames (27 Dec): a face frame's first strip waits until the panel's scan is just
ahead of it, so the frame lands whole in one scan pass. Pure logic (te_pace_logic.h) with the write as it really
goes, the shipped strips (CONFIG_PUFFS_LCD_BUF_LINES rows) in bursts, and the 32-row margin; sub-ms waits; and the wiring: only face frames are held."""
import ctypes, pathlib, random, re, subprocess, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
B = (FW / "board.c").read_text()

DRIVER = r'''
#include "te_pace_logic.h"
int wait_p(int ph, int d, int y0, int y1, int m, int period) { return te_pace_wait_us_p(ph, d, y0, y1, 466, m, period); }
int safe_p(int ph, int d, int y0, int y1, int m, int period) { return te_pace_safe_p(ph, d, y0, y1, 466, m, period); }
int sleep_tick(int left) { return te_pace_sleep_tick(left); }
int period(int old, int dt) { return te_pace_period(old, dt); }
int slow_pct(unsigned a, unsigned b, unsigned c) { return te_pace_slow_pct(a, b, c); }
int margin(void) { return TE_PACE_MARGIN; }
'''

H = 466
# the shipped strip height (40 since 28 Dec; 48 before) and its burst on the bus: 48 rows went in ~1.1 ms
STRIP = int(re.search(r"^CONFIG_PUFFS_LCD_BUF_LINES=(\d+)$", (ROOT / "firmware" / "config" / "shipped.cfg").read_text(), re.M).group(1))
BURST_US = 1100 * STRIP // 48


def per_strip(us48):
    """A strip's pace (drawn and sent) given as it was measured for 48-row strips, scaled to the shipped height
    (drawing costs by the row, so a frame of the same rows takes the same time)."""
    return us48 * STRIP // 48


def whole_in_one_pass(start, y0, y1, strip_us, period):
    """The face written as LVGL sends it: strip k (STRIP rows) goes out over BURST_US from start + k * strip_us.
    True when every row's first scan after its write is in the same pass (the new frame shows whole)."""
    passes = set()
    for y in range(y0, y1 + 1):
        k, j = divmod(y - y0, STRIP)
        w = start + k * strip_us + j * BURST_US / STRIP
        p = 0
        while p * period + y * period / H <= w:
            p += 1
        passes.add(p)
    return len(passes) == 1


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(DRIVER)
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-w", f"-I{FW}", "-o", str(d / "t.so"), str(d / "t.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))

    def plan(self, ph, y0, y1, strip_us, m=32, period=16667):
        rows = y1 - y0 + 1   # strip_us: already the shipped strips' pace (per_strip)
        # what the learned us-a-row gives (board.c: the frame's time over its rows): the strips' pace by the row.
        # (Whole strips, rounded up, overstated a 380-row face by half a strip once strips were 40 rows.)
        d = rows * strip_us // STRIP
        hold = self.L.wait_p(ph, d, y0, y1, m, period)
        if hold == 0 and not self.L.safe_p(ph, d, y0, y1, m, period):
            return None   # too slow to ever be safe: sent at once, not held
        return hold

    def test_margin_is_32(self):
        self.assertEqual(self.L.margin(), 32)

    def test_a_380_row_face_in_strip_bursts_never_tears(self):
        y0, y1 = 86, 465   # a 380 bust's rows on the glass
        for strip_us in map(per_strip, (2000, 2800, 3400)):   # 16, 22, 27 ms for the face: under ~28 ms
            planned = 0
            for ph in range(0, 16667, 100):
                hold = self.plan(ph, y0, y1, strip_us)
                self.assertIsNotNone(hold, (strip_us, ph))   # always a safe start within one period
                self.assertLess(hold, 16667)
                self.assertTrue(whole_in_one_pass(ph + hold, y0, y1, strip_us, 16667), (strip_us, ph, hold))
                planned += 1
            self.assertEqual(planned, 167)

    def test_the_old_12_row_margin_let_a_burst_tear(self):
        y0, y1, strip_us = 86, 465, per_strip(2800)
        torn = [ph for ph in range(0, 16667, 100)
                if (h := self.plan(ph, y0, y1, strip_us, m=12)) is not None and not whole_in_one_pass(ph + h, y0, y1, strip_us, 16667)]
        self.assertTrue(torn, f"12 rows looked enough for {STRIP}-row bursts")

    def test_a_full_screen_face_frame_too_slow_is_never_held(self):
        for ph in range(0, 16667, 500):
            self.assertIsNone(self.plan(ph, 0, 465, per_strip(4000)))   # the whole glass in ~40 ms: no safe start
            self.assertEqual(self.L.wait_p(ph, 40000, 0, 465, 32, 16667), 0)

    def test_hold_is_found_in_fine_steps(self):
        holds = {self.plan(ph, 86, 465, per_strip(2800)) for ph in range(0, 16667, 50)}
        self.assertTrue(any(h % 500 for h in holds if h))   # 250 us steps, not 500

    def test_the_learned_period_is_used(self):
        # a 58 Hz panel (17.2 ms): planned on its own period, the frame still lands whole
        for ph in range(0, 17240, 200):
            h = self.plan(ph, 86, 465, per_strip(2800), period=17240)
            self.assertTrue(whole_in_one_pass(ph + h, 86, 465, per_strip(2800), 17240), ph)
        self.assertEqual(self.L.period(16667, 17240), (16667 * 7 + 17240) // 8)
        self.assertEqual(self.L.period(16667, 33400), 16667)   # a missed pulse: left out
        self.assertEqual(self.L.period(16667, 3000), 16667)

    def test_sub_ms_wait(self):
        rnd = random.Random(3)
        for _ in range(2000):
            now = rnd.randrange(0, 10 ** 6)
            hold = rnd.randrange(250, 16667, 250)
            until, busy = now + hold, 0
            while self.L.sleep_tick(until - now):
                now = (now // 1000 + 1) * 1000   # vTaskDelay(1): to the next 1 ms tick
            left = until - now
            self.assertGreater(left, -1)             # never late from the ticks
            self.assertLessEqual(left, 1000)         # at most 1 ms busy
            now += max(0, left)
            self.assertEqual(now, until)             # exact

    def test_too_slow_share(self):
        self.assertEqual(self.L.slow_pct(90, 5, 5), 5)
        self.assertEqual(self.L.slow_pct(0, 0, 0), 0)
        self.assertEqual(self.L.slow_pct(0, 0, 7), 100)


class Wired(unittest.TestCase):
    def te_cb(self):
        i = B.index("static void te_frame_cb(lv_event_t *e)")
        return B[i:B.index("\n}\n", i)]

    def test_only_face_frames_are_held(self):   # (27 Dec: and the Pals sheet's, test_pals_tear.py)
        cb = self.te_cb()
        self.assertEqual(cb.count("te_hold("), 1)
        self.assertLess(cb.index("if (kind < 0) return;"), cb.index("te_hold("))
        self.assertLess(cb.index("if (!s_te_first) return;"), cb.index("if (kind < 0) return;"))
        self.assertIn("return te_pace_kind(sprites_face_refresh(), sprites_guest_refresh(), nav_pals_moving());", B)
        sp = (FW / "sprites.c").read_text()
        self.assertIn("bool sprites_face_refresh(void) { return s_face_refr; }", sp)
        self.assertIn("s_face_refr = s_face_inv;", sp)   # set at REFR_START from show_slot's invalidation only
        self.assertEqual(len(re.findall(r"s_face_inv = true;", sp)), 2)   # show_slot's two invalidations, nothing else

    def test_no_pulse_no_hold_and_bounded(self):
        cb = self.te_cb()
        self.assertIn("if (!last || phase >= 60000) {", cb)
        self.assertIn("TE_PACE_MARGIN, s_te_period);", cb)
        i = B.index("static void te_hold(int us)")
        h = B[i:B.index("\n}\n", i)]
        self.assertIn("while (te_pace_sleep_tick((int)(until - esp_timer_get_time()))) vTaskDelay(1);", h)
        self.assertIn("esp_rom_delay_us((uint32_t)left);", h)

    def test_switch_and_line(self):
        k = (FW / "Kconfig.projbuild").read_text()
        m = re.search(r"config PUFFS_LCD_TE_WAIT\n(.*?)(?=\n\s*config |\Z)", k, re.S)
        self.assertIn("default n", m.group(1))   # the coordinator decides; see the report
        self.assertIn('#error "PUFFS_LCD_TE_WAIT and PUFFS_LCD_TE_GPIO both use the TE line', B)
        sp = (FW / "sprites.c").read_text()
        self.assertIn('"pal: TE %u held (avg %u us), %u at once, %u too slow (%d%%), %u small, %u no pulse, %u finger; %u us/row"', sp)
        self.assertIn('if (te[0]) use_log("%s", te);', sp)
        self.assertIn("- board_te_refr_hold_us()", sp)   # a hold isn't counted as drawing


class NoHoldUnderAFinger(unittest.TestCase):   # 27 Dec: a tap or a swipe is never delayed by the TE hold
    def test_skips_while_pressed_or_dragging(self):
        i = B.index("only home-face frames and the Pals sheet's (27 Dec)")
        hold = B.index("te_hold(hold)", i)
        part = B[i:hold]
        self.assertIn("LV_INDEV_STATE_PRESSED", part)
        self.assertIn("ui_pager_dragging()", part)
        self.assertIn("finger++", part)

    def test_counted_in_the_log_line(self):
        sp = (FW / "sprites.c").read_text()
        self.assertIn("no pulse, %u finger;", sp)
        self.assertIn("tc.finger", sp)

    def test_on_in_the_shipped_build(self):
        self.assertIn("CONFIG_PUFFS_LCD_TE_WAIT=y", (ROOT / "firmware" / "config" / "shipped.cfg").read_text())


if __name__ == "__main__":
    unittest.main()
