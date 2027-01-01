"""19 Dec: battery.log reaches the Mac at the keychain's own check-ins (POST /batlog), not only when
the Mac's 30-minute copy can reach it (it can't while the keychain rests with Wi-Fi off)."""
import ctypes, pathlib, re, subprocess, sys, tempfile, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))


class PushBuffer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "b.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "batlog_push_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))

    def add(self, buf, n, cap, text):
        return self.lib.batlog_push_add(buf, n, cap, text.encode())

    def test_appends_and_drops(self):
        buf = ctypes.create_string_buffer(64)
        n = self.add(buf, 0, 64, "a 1\n")
        n = self.add(buf, n, 64, "b 2\n")
        self.assertEqual(buf.value, b"a 1\nb 2\n")
        n = self.lib.batlog_push_drop(buf, n, 4)
        self.assertEqual((buf.value, n), (b"b 2\n", 4))

    def test_keeps_newest_whole_lines(self):
        buf = ctypes.create_string_buffer(32)
        n = 0
        for i in range(10):
            n = self.add(buf, n, 32, "line %d\n" % i)
            self.assertLess(n, 32)
            self.assertTrue(buf.value.endswith(b"line %d\n" % i))
            self.assertTrue(buf.value.startswith(b"line "))   # never half a line

    def test_one_text_bigger_than_the_buffer(self):
        buf = ctypes.create_string_buffer(16)
        n = self.add(buf, 0, 16, "".join("l%d\n" % i for i in range(20)))
        self.assertLess(n, 16)
        self.assertTrue(buf.value.endswith(b"l19\n"))
        self.assertTrue(buf.value.startswith(b"l"))

    def test_post_taken_before_new_lines_go_in(self):
        """a full buffer dropped its oldest lines for the new ones, then the post's count dropped as
        many again from the new front: 90 lines never reached the Mac and the next started mid-line."""
        cap = 40
        buf = ctypes.create_string_buffer(cap)
        n = 0
        for i in range(4):
            n = self.add(buf, n, cap, "old %d\n" % i)   # 24 bytes, all posted
        sent = n
        skipped = ctypes.c_int(0)
        n = self.lib.batlog_push_flush(buf, n, cap, b"new 0\nnew 1\nnew 2\n", sent, False, ctypes.byref(skipped))
        self.assertEqual(buf.value, b"new 0\nnew 1\nnew 2\n")
        self.assertEqual(skipped.value, 0)

    def test_post_out_skips_and_counts(self):
        cap = 24
        buf = ctypes.create_string_buffer(cap)
        n = self.add(buf, 0, cap, "a 1\nb 2\nc 3\nd 4\n")   # 16 bytes, out in a post
        skipped = ctypes.c_int(0)
        n = self.lib.batlog_push_flush(buf, n, cap, b"e 5\nf 6\n", 0, True, ctypes.byref(skipped))
        self.assertEqual((buf.value, skipped.value), (b"a 1\nb 2\nc 3\nd 4\n", 2))   # the post's bytes stay put
        n = self.lib.batlog_push_flush(buf, n, cap, b"g 7\n", 0, True, ctypes.byref(skipped))
        self.assertTrue(buf.value.endswith(b"g 7\n"))   # fits: in

    def test_the_oldest_that_had_to_go_are_counted(self):
        """28 Dec: 8:50:16-8:51:30 fell off the front of a full buffer, and nothing said so"""
        cap = 24
        buf = ctypes.create_string_buffer(cap)
        n = self.add(buf, 0, cap, "a 1\nb 2\nc 3\nd 4\n")
        skipped = ctypes.c_int(0)
        n = self.lib.batlog_push_flush(buf, n, cap, b"e 5\nf 6\ng 7\n", 0, False, ctypes.byref(skipped))
        kept = buf.value.count(b"\n")
        self.assertTrue(buf.value.endswith(b"g 7\n"))
        self.assertEqual(skipped.value, 7 - kept)
        self.assertGreater(skipped.value, 0)

    def test_half_full_posts_sooner(self):
        d = self.lib.batlog_push_due
        d.restype, d.argtypes = ctypes.c_bool, [ctypes.c_int, ctypes.c_int, ctypes.c_int64, ctypes.c_bool]
        self.assertTrue(d(0, 15360, 120000, True))
        self.assertFalse(d(5000, 15360, 60000, True))
        self.assertFalse(d(9000, 15360, 19000, True))
        self.assertTrue(d(9000, 15360, 20000, True))
        self.assertFalse(d(15000, 15360, 60000, False))   # the Mac away: every 2 minutes only
        self.assertTrue(d(15000, 15360, 120000, False))
        # the busiest minutes of 28 Dec (8:44-8:45: 30 KB in two) as they came: nothing falls off the front
        cap, buf, n, sk, since, lost = 15360, ctypes.create_string_buffer(15360), 0, ctypes.c_int(0), 0, 0
        for sec in range(120):
            n = self.lib.batlog_push_flush(buf, n, cap, b"x" * 260 + b"\n", 0, False, ctypes.byref(sk))
            since += 1000
            if d(n, cap, since, True):
                n, since = self.lib.batlog_push_drop(buf, n, n), 0
        self.assertEqual(sk.value, 0)

    def test_flush_uses_it(self):
        m = (FW / "main.c").read_text()
        self.assertIn("s_push_n = batlog_push_flush(s_push, s_push_n, BATLOG_PUSH_CAP, s_batlog, sent, busy, &s_push_skipped);", m)
        self.assertIn("lines left out here, no room", m)


class BridgeAppends(unittest.TestCase):
    def test_append(self):
        import puffs_sync
        p = pathlib.Path(tempfile.mkdtemp()) / "puffs-battery.log"
        p.write_text("old\n")
        self.assertTrue(puffs_sync.append_battery_log(b"2026-12-19 16:00:00 +60s tick 90%\n", p))
        self.assertEqual(p.read_text(), "old\n2026-12-19 16:00:00 +60s tick 90%\n")
        self.assertFalse(puffs_sync.append_battery_log(b"no newline", p))
        self.assertFalse(puffs_sync.append_battery_log(b"\x00bin\n", p))
        self.assertFalse(puffs_sync.append_battery_log(b"x" * 20000 + b"\n", p))

    def test_a_post_sent_again_is_appended_once(self):   # 26 Dec: the 0fa2c95 boot block 5 times
        import puffs_sync
        p = pathlib.Path(tempfile.mkdtemp()) / "puffs-battery.log"
        p.write_text("x 1\n")
        boot = b"2026-12-27 02:42:45 +0s boot build 0fa2c95\n2026-12-26 18:42:52 +8s ota: new build\n"
        more = b"2026-12-26 18:42:59 +14s face profiles\n"
        for body in (boot, boot, boot + more, boot + more, boot + more + b"2026-12-26 18:43:03 +18s live kit\n"):
            self.assertTrue(puffs_sync.append_battery_log(body, p))
        self.assertEqual(p.read_bytes(), b"x 1\n" + boot + more + b"2026-12-26 18:43:03 +18s live kit\n")
        # the keychain's buffer full: its oldest lines gone from the front of the post, the rest still overlap
        self.assertTrue(puffs_sync.append_battery_log(more + b"2026-12-26 18:43:03 +18s live kit\nnew 2\n", p))
        self.assertTrue(p.read_text().endswith("live kit\nnew 2\n"))
        self.assertEqual(p.read_text().count("face profiles"), 1)

    def test_overlap_only_on_whole_lines(self):
        import puffs_sync
        self.assertEqual(puffs_sync.batlog_overlap("a 1\nb 2\n", "b 2\nc 3\n"), 4)
        self.assertEqual(puffs_sync.batlog_overlap("a 1\nxb 2\n", "b 2\nc 3\n"), 0)    # half a line isn't one
        self.assertEqual(puffs_sync.batlog_overlap("", "b 2\n"), 0)
        self.assertEqual(puffs_sync.batlog_overlap("a 1\n", "c 3\n"), 0)

    def test_endpoint(self):
        b = (ROOT / "companion" / "puffs_bridge.py").read_text()
        i = b.index('if self.path == "/batlog":')
        seg = b[i:i + 500]
        self.assertIn("if not self._authorized():", seg)
        self.assertIn("puffs_sync.append_battery_log(", seg)


class FirmwarePushes(unittest.TestCase):
    def test_wired(self):
        m = (FW / "main.c").read_text()
        self.assertIn('watch_post("/batlog", body, out, sizeof(out), 4000)', m)
        self.assertIn("xTaskCreatePinnedToCoreWithCaps(push_task,", m)   # never blocks the loop
        self.assertIn("if (sync_connected() && mac_status_checks() && batlog_push_due(s_push_n + s_batlog_n, BATLOG_PUSH_CAP, now_ms() - push_at, s_push_ok)) {", m)
        self.assertIn('"batlog_push_logic.c"', (FW / "CMakeLists.txt").read_text())


class TasksGiveTheirMemoryBack(unittest.TestCase):
    """20 Dec: resting on the dock the keychain lost 13 KB of internal RAM an hour. Each battery.log push (every
    2 minutes) made a WithCaps task that ended with vTaskDelete, which never frees one (ESP-IDF idf_additions.c)."""

    def test_no_withcaps_task_ends_with_plain_delete(self):
        bad, seen = [], 0
        for f in sorted(FW.glob("*.c")):
            src = f.read_text()
            for fn in set(re.findall(r"xTaskCreate(?:PinnedToCore)?WithCaps\((\w+),", src)):
                m = re.search(r"^(?:static )?void (?:IRAM_ATTR )?" + fn + r"\(void \*\w*\)\n?\s*\{.*?^\}", src, re.M | re.S)
                self.assertTrue(m, f"{f.name}: {fn} not found")
                seen += 1
                if re.search(r"\bvTaskDelete\(", m.group(0)):
                    bad.append(f"{f.name}: {fn}")
        self.assertEqual(bad, [])
        self.assertGreater(seen, 15)   # it really looked

    def test_one_push_task_for_good(self):
        m = (FW / "main.c").read_text()
        push = m[m.index("static void batlog_push(void)"):]
        push = push[:push.index("\n}\n")]
        self.assertIn("if (!s_push_task && xTaskCreatePinnedToCoreWithCaps(push_task,", push)
        self.assertLess(push.index("s_push_busy = true;"), push.index("s_push_body = body;"))
        self.assertLess(push.index("s_push_body = body;"), push.index("xTaskNotifyGive(s_push_task);"))
        task = m[m.index("static void push_task("):m.index("static void batlog_push(void)")]
        self.assertIn("for (;;) {", task)
        self.assertIn("ulTaskNotifyTake(pdTRUE, portMAX_DELAY);", task)


if __name__ == "__main__":
    unittest.main()
