"""The freeze guard explains itself
"""
import ctypes, subprocess, tempfile, unittest
from pathlib import Path

FW = Path(__file__).resolve().parents[2] / "firmware" / "main"


class Line(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(d / "f.so"), str(FW / "freeze_snap_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "f.so"))
        cls.L.freeze_snap_line.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_char, ctypes.POINTER(ctypes.c_uint32), ctypes.c_int]

    def line(self, name, st, pcs, n=160):
        buf = ctypes.create_string_buffer(n)
        arr = (ctypes.c_uint32 * 4)(*pcs)
        self.L.freeze_snap_line(buf, n, name, st, arr, 4)
        return buf.value.decode()

    def test_blocked_with_callers(self):
        self.assertEqual(self.line(b"lvgl", b"B", [0x42001234, 0x42005678, 0, 0]), "freeze: lvgl B 0x42001234 < 0x42005678")

    def test_running_has_no_pc(self):
        self.assertEqual(self.line(b"gallery", b"R", [0, 0, 0, 0]), "freeze: gallery R")

    def test_never_overflows(self):
        s = self.line(b"swdraw", b"B", [0x42000001] * 4, n=24)
        self.assertLessEqual(len(s), 23)


class Wired(unittest.TestCase):
    M = (FW / "main.c").read_text()
    S = (FW / "freeze_snap.c").read_text()

    def test_taken_before_the_restart_and_reported_next_boot(self):
        sc = self.M[self.M.index("static void stall_check(void *arg)"):]
        sc = sc[:sc.index("\n}\n")]
        self.assertLess(sc.index("freeze_snap_take(s_frames_total - frames_at);"), sc.index("esp_restart();"))
        self.assertIn("freeze_snap_report(freeze_event);", self.M)

    def test_rtc_only_no_internal_ram(self):
        self.assertIn("static RTC_NOINIT_ATTR snap_t s_snap[FREEZE_SNAP_TASKS];", self.S)
        self.assertIn("EXT_RAM_BSS_ATTR static TaskSnapshot_t s_all[64];", self.S)
        self.assertNotIn("malloc", self.S)

    def test_running_tasks_not_unwound(self):
        self.assertIn("if (h == run0 || h == run1) { s->state = 'R'; break; }", self.S)

    def test_tail_in_rtc_not_card(self):
        self.assertIn("static RTC_NOINIT_ATTR char s_tail[BATLOG_TAIL_CAP];", self.M)
        self.assertNotIn("BATLOG_AWAKE_FLUSH_MS", self.M)   # no extra card writes (the card is the suspect)
        self.assertIn("batlog_tail_add(s_tail, sizeof(s_tail), &s_tail_at, s_batlog + s_batlog_n, (size_t)n);", self.M)
        boot = self.M[self.M.index("if (s_froze_magic == 0xF20CE) {"):]
        self.assertLess(boot.index("batlog_tail_read("), boot.index("memset(s_tail, 0, sizeof(s_tail));"))   # read, then fresh

    def test_built(self):
        self.assertIn('"freeze_snap.c" "freeze_snap_logic.c" "batlog_tail_logic.c"', (FW / "CMakeLists.txt").read_text())


class Tail(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        d = Path(tempfile.mkdtemp())
        subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-I", str(FW), "-o", str(d / "t.so"), str(FW / "batlog_tail_logic.c")], check=True)
        cls.L = ctypes.CDLL(str(d / "t.so"))

    def run_lines(self, lines, cap=64):
        ring = ctypes.create_string_buffer(cap)
        at = ctypes.c_uint32(0)
        for l in lines:
            b = l.encode()
            self.L.batlog_tail_add(ring, ctypes.c_size_t(cap), ctypes.byref(at), b, ctypes.c_size_t(len(b)))
        out = ctypes.create_string_buffer(cap + 1)
        self.L.batlog_tail_read(ring, ctypes.c_size_t(cap), at, out, ctypes.c_size_t(cap + 1))
        return out.value.decode()

    def test_keeps_the_newest_whole_lines(self):
        lines = [f"line {i:02d} gallery\n" for i in range(20)]
        got = self.run_lines(lines)
        self.assertTrue(got.endswith("line 19 gallery\n"))
        self.assertTrue(all(l.startswith("line ") for l in got.splitlines()))   # no cut line at the front

    def test_short_log(self):
        self.assertEqual(self.run_lines(["a\n", "b\n"], cap=64), "a\nb\n")   # not wrapped yet: nothing cut


if __name__ == "__main__":
    unittest.main()
