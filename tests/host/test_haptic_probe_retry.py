"""27 Dec: on 3 of ~8 boots (all OTA software resets) the DA7280 never answered at boot, so no buzz for the whole
boot. Now: a bus clear before every look (clocks only while SDA is held low), try 1 on the boot path, tries 2..7 on a
one-shot core-1 task over ~10 s, then only a wanted buzz asks again (dropped, caller never waits), at most every 10 s
and 6 an hour. Never a buzz from a probe. The schedule and clear decision run here on the host; the wiring and the
battery.log lines are checked in the source."""
import ctypes, re, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"
H = (FW / "haptic.c").read_text()

PROBE = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_int)
WAIT = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_int)


class BootOps(ctypes.Structure):
    _fields_ = [("probe", PROBE), ("wait", WAIT), ("ctx", ctypes.c_void_p)]


class Late(ctypes.Structure):
    _fields_ = [("armed", ctypes.c_bool), ("last_ms", ctypes.c_int64), ("hour_ms", ctypes.c_int64),
                ("in_hour", ctypes.c_int), ("total", ctypes.c_int)]


def body(src, sig):
    s = src[src.index(sig):]
    return s[:s.index("\n}\n")]


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        so = Path(cls.tmp.name) / "hb.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-o", str(so), str(FW / "haptic_bus_logic.c")], check=True)
        cls.lib = lib = ctypes.CDLL(str(so))
        lib.hp_boot_run.argtypes = [ctypes.POINTER(BootOps), ctypes.c_int]
        lib.hp_late_arm.argtypes = [ctypes.POINTER(Late), ctypes.c_int64]
        lib.hp_late_due.argtypes = [ctypes.POINTER(Late), ctypes.c_int64]
        lib.hp_late_due.restype = ctypes.c_bool
        cls.tries = 7   # HP_BOOT_TRIES

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def boot(self, answers_on):
        log, t = [], [0]
        def probe(_, n):
            log.append((n, t[0]))
            return 0 if answers_on is not None and n >= answers_on else 1
        def wait(_, ms):
            t[0] += ms
        ops = BootOps(PROBE(probe), WAIT(wait), None)
        return self.lib.hp_boot_run(ctypes.byref(ops), 2), log, t[0]

    def test_not_found_at_boot_found_on_try_2(self):
        found, log, _ = self.boot(2)
        self.assertEqual(found, 2)   # the try number the "found on try N" line says
        self.assertEqual([n for n, _ in log], [2])
        self.assertGreater(log[0][1], 0)   # waited first: never right on top of try 1

    def test_found_late_in_the_window(self):
        found, log, _ = self.boot(5)
        self.assertEqual(found, 5)
        self.assertEqual([n for n, _ in log], [2, 3, 4, 5])

    def test_never_found_is_bounded(self):
        found, log, total = self.boot(None)
        self.assertEqual(found, 0)
        self.assertEqual([n for n, _ in log], list(range(2, self.tries + 1)))   # 6 more looks, then stops
        self.assertLessEqual(total, 10000)   # the window: ~10 s
        self.assertGreaterEqual(total, 8000)
        self.assertEqual(self.lib.hp_boot_gap_ms(1), -1)
        self.assertEqual(self.lib.hp_boot_gap_ms(self.tries + 1), -1)

    def test_late_looks_rate_limited_and_capped(self):
        late = Late()
        # before the boot window ends: a wanted buzz asks for nothing (the boot task is still looking)
        self.assertFalse(self.lib.hp_late_due(ctypes.byref(late), 60000))
        self.lib.hp_late_arm(ctypes.byref(late), 10000)
        looks = [ms for ms in range(10000, 10000 + 3 * 3600000, 1000) if self.lib.hp_late_due(ctypes.byref(late), ms)]
        self.assertTrue(looks)
        self.assertTrue(all(b - a >= 10000 for a, b in zip(looks, looks[1:])))   # never closer than 10 s
        self.assertGreaterEqual(looks[0] - 10000, 10000)                          # nor right after the window
        for h in range(3):
            lo, hi = 10000 + h * 3600000, 10000 + (h + 1) * 3600000
            self.assertLessEqual(sum(lo <= x < hi for x in looks), 6)
        self.assertEqual(late.total, len(looks))
        self.assertLessEqual(len(looks), 18)   # bounded: a never-found chip costs at most 6 looks an hour

    def test_bus_clear_decision(self):
        nxt = self.lib.hp_clear_next
        self.assertEqual(nxt(0, 1, 1), 0)    # lines high: nothing sent (healthy chip sees no traffic)
        self.assertEqual(nxt(0, 0, 1), 1)    # SDA held low: clock
        self.assertEqual(nxt(8, 0, 1), 1)
        self.assertEqual(nxt(9, 0, 1), 0)    # at most 9 clocks, then the STOP
        self.assertEqual(nxt(3, 1, 1), 0)    # released after 3: stop clocking
        self.assertEqual(nxt(0, 0, 0), -1)   # SCL held low: nothing a master can do

    def test_clear_loop_on_a_fake_stuck_chip(self):
        # a chip mid-read holding SDA low for its remaining 4 bits
        held, pulses = 4, 0
        while self.lib.hp_clear_next(pulses, 0 if pulses < held else 1, 1) == 1:
            pulses += 1
        self.assertEqual(pulses, 4)


class Wiring(unittest.TestCase):
    def test_log_lines(self):
        self.assertIn('use_log("haptic: found on try %d (bus clear: %s)", s_tries, s_cleared ? "yes" : "no");', H)
        self.assertIn('use_log("haptic: not found after %d tries (err %d)', H)
        m = (FW / "main.c").read_text()
        self.assertIn('use_log("haptic at boot: %s (err %d)', m)

    def test_boot_path_one_look_rest_on_a_task(self):
        s = body(H, "static esp_err_t haptic_start_here(void)")
        self.assertIn("if (probe_try(1)) return haptic_bring_up();", s)
        self.assertIn("probe_spawn(true);", s)
        self.assertNotIn("vTaskDelay", s)   # app_main waits for try 1 only
        sp = body(H, "static bool probe_spawn(bool boot)\n{")
        self.assertIn('xTaskCreatePinnedToCore(haptic_probe_task, "haptic_probe", 6144,', sp)
        self.assertIn(", 1) == pdPASS", sp)   # core 1, the bus's own core
        t = body(H, "static void haptic_probe_task(void *arg)")
        self.assertIn("hp_boot_run(&ops, 2)", t)
        self.assertIn("hp_late_arm(&s_late,", t)
        self.assertIn("s_probing = false;", t)

    def test_bus_clear_before_every_look(self):
        p = body(H, "static bool probe_try(int n)")
        self.assertLess(p.index("bus_clear(c[0].sda, c[0].scl)"), p.index("try_pins("))
        c = body(H, "static bool bus_clear(int sda, int scl)")
        self.assertIn("hp_clear_next(p, gpio_get_level(sda), gpio_get_level(scl))", c)

    def test_buzz_request_never_waits_or_probes(self):
        a = body(H, "static void retry_ask(void)\n{")
        self.assertIn("hp_late_due(&s_late, ms)", a)
        self.assertIn("probe_spawn(false);", a)
        self.assertNotRegex(a, r"\bs_dev\b|\bs_bus\b|i2c_|vTaskDelay|probe_try")
        e = body(H, "bool haptic_ensure(void)")
        self.assertNotIn("haptic_start", e)
        self.assertNotIn("probe_try", e)

    def test_probe_never_plays(self):
        for f in ("static bool probe_try(int n)", "static void haptic_probe_task(void *arg)",
                  "static esp_err_t haptic_bring_up(void)\n{"):
            b = body(H, f)
            for play in ("play(", "play_seq(", "play_events(", "xQueueSend(", "res_measure("):
                self.assertNotIn(play, b, f"{f}: {play}")


if __name__ == "__main__":
    unittest.main()
