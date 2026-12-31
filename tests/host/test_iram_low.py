"""22 Dec 11:21 AM: free internal RAM hit 6 KB in the minute a Mac-off call ended, a drawing landed and the camera
player opened three times (aborts came near 7 KB before). What held it now leaves internal RAM or waits for room,
and the next low point explains itself in the battery log."""
import ctypes, pathlib, re, subprocess, tempfile, textwrap, unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
rd = lambda n: (FW / n).read_text()


def body(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n")]


def worst(fmt):
    """A use_log format at its longest: sizes (%u) five digits, flags (%d) one, words (%s) nine letters"""
    out = re.sub(r"%[-0-9.]*l*u", "99999", fmt)
    out = re.sub(r"%[-0-9.]*l*d", "1", out)
    out = re.sub(r"%[-0-9.]*s", "X" * 9, out)
    return out.replace("%%", "%")


class Logic(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        so = pathlib.Path(tempfile.mkdtemp()) / "iram.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(so), str(FW / "iram_logic.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        for f in ("iram_room", "iram_trip_due"):
            getattr(cls.lib, f).restype = ctypes.c_bool
        cls.lib.iram_room.argtypes = [ctypes.c_size_t] * 4
        cls.lib.iram_trip_due.argtypes = [ctypes.c_size_t, ctypes.c_bool]

    def test_room_needs_the_floor_left_over(self):
        room = self.lib.iram_room
        self.assertTrue(room(60 * 1024, 30 * 1024, 8192, 24 * 1024))
        self.assertFalse(room(30 * 1024, 30 * 1024, 8192, 24 * 1024))   # 22 KB would be left: no
        self.assertFalse(room(60 * 1024, 4 * 1024, 8192, 24 * 1024))    # no block that big
        self.assertFalse(room(4096, 8192, 8192, 0))                     # never wraps round

    def test_trip_once_under_12_kb(self):
        due = self.lib.iram_trip_due
        self.assertTrue(due(6 * 1024, False))
        self.assertFalse(due(6 * 1024, True))
        self.assertFalse(due(12 * 1024, False))

    def test_pack_stays_under_the_line(self):
        line = ctypes.create_string_buffer(112)
        line.value = b"iram low stacks internal:"
        n, names = len(line.value), 0
        while True:
            k = self.lib.iram_pack(line, n, b"swdraw_long_name", 65535)
            if k < 0:
                break
            n, names = k, names + 1
        self.assertGreater(names, 2)
        self.assertLess(len(line.value), 112)
        self.assertEqual(len(line.value), n)
        self.assertIn(b" swdraw_long_name:65535", line.value)


class UseLogQueue(unittest.TestCase):
    """The queue that lost the call's lines: 24 deep, and a count of what didn't fit"""
    @classmethod
    def setUpClass(cls):
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "freertos").mkdir()
        (d / "freertos" / "FreeRTOS.h").write_text(textwrap.dedent("""
            typedef int portMUX_TYPE;
            #define portMUX_INITIALIZER_UNLOCKED 0
            #define portENTER_CRITICAL(m) (void)(m)
            #define portEXIT_CRITICAL(m) (void)(m)
        """))
        (d / "esp_attr.h").write_text("#define EXT_RAM_BSS_ATTR\n")
        (d / "esp_timer.h").write_text("#include <stdint.h>\nextern int64_t t_now;\nstatic inline int64_t esp_timer_get_time(void) { return t_now; }\n")
        (d / "ui_fps.h").write_text("#include <stdint.h>\nint64_t ui_fps_real_press_at(void);\n")
        (d / "t.c").write_text('#include "use_log.h"\n#include "ui_fps.h"\nint64_t t_now, t_press;\nint64_t ui_fps_real_press_at(void) { return t_press; }\n')
        (d / "use_log.c").write_text(rd("use_log.c"))   # (its own folder first: the stubs, not the real headers)
        (d / "use_log.h").write_text(rd("use_log.h"))
        so = d / "u.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-I", str(d), "-o", str(so), str(d / "use_log.c"), str(d / "t.c")], check=True)
        cls.lib = ctypes.CDLL(str(so))
        cls.lib.use_log_take.restype = ctypes.c_bool

    def take(self):
        b = ctypes.create_string_buffer(128)
        return b.value.decode() if self.lib.use_log_take(b, 128) else None

    def test_a_burst_of_46(self):
        for i in range(46):
            self.lib.use_log(b"line %d" % i)   # (no % in it: ctypes can't pass variadic arguments everywhere)
        got = [self.take() for _ in range(40)]
        self.assertEqual(got, ["line %d" % i for i in range(40)])
        self.assertEqual(self.take(), "use log: 6 lines dropped (full)")
        self.assertIsNone(self.take())

    def test_a_remote_tests_lines_say_so(self):
        """29 Dec: real use told apart from ours. A minute after the last remote command, or until a real finger"""
        now, press = (ctypes.c_int64.in_dll(self.lib, n) for n in ("t_now", "t_press"))
        said = lambda what: (self.lib.use_log(what), self.take())[1]
        now.value = 5000000
        self.lib.use_log_test()
        self.assertEqual(said(b"sheet: 40 fps"), "sheet: 40 fps #t")
        self.assertEqual(self.take(), None)
        self.lib.use_log(b"x" * 200)
        b = ctypes.create_string_buffer(200)
        self.assertTrue(self.lib.use_log_take(b, 200) and b.value.endswith(b"x #t") and len(b.value) == 159)
        now.value += 59000000
        self.assertEqual(said(b"a"), "a #t")
        press.value = now.value
        self.assertEqual(said(b"a"), "a")
        now.value += 1
        self.lib.use_log_test()
        self.assertEqual(said(b"a"), "a #t")
        now.value += 60000000
        self.assertEqual(said(b"a"), "a")
        s = rd("sync.c")
        self.assertLess(s.index("owner_guard_refuse(what)"), s.index('if (strncmp(what, "camera ", 7)) use_log_test();'))

    def test_a_calls_lines_have_their_own_places(self):
        """28 Dec 8:44: a call ended as a clip opened over it, 7 lines lost: the call's own never are"""
        for i in range(46):
            self.lib.use_log(b"line %d" % i)
        for i in range(17):
            self.lib.use_log_keep(b"live %d" % i)
        self.lib.use_log(b"late")
        got = [self.take() for _ in range(56)]
        self.assertEqual(got, ["line %d" % i for i in range(40)] + ["live %d" % i for i in range(16)])
        self.assertEqual(self.take(), "use log: 8 lines dropped (full)")
        self.assertIsNone(self.take())
        for f, lines in (("live.c", ("live call: from", "live end:", "live early:", "live stop: tap to silence", "live offer:",
                                     "live: Mac lost mid-call")), ("live_rtc.c", ("live rtc: %lu",)),
                         ("live_chat.c", ("tell puffs: from %s, spoke", "live chime:", "live words: your turns"))):
            for l in lines:
                self.assertIn('use_log_keep("' + l, rd(f))

    def test_lines_in_psram(self):
        self.assertIn("static EXT_RAM_BSS_ATTR char s_line[ALL][W];", rd("use_log.c"))
        self.assertIn("#define N 40", rd("use_log.c"))


class JpegTables(unittest.TestCase):
    def test_wrapped_and_floored(self):
        cm, jm = rd("CMakeLists.txt"), rd("jpeg_mem.c")
        self.assertIn('"jpeg_mem.c"', cm)
        self.assertIn("foreach(f jpeg_calloc_inner jpeg_calloc_align_inner jpeg_calloc jpeg_calloc_align jpeg_free jpeg_free_align)", cm)
        self.assertIn('"-u __wrap_jpeg_calloc_inner"', cm)
        for f in ("__wrap_jpeg_calloc_inner(size_t size)", "__wrap_jpeg_calloc_align_inner(size_t size, int aligned)"):
            b = body(jm, f)
            self.assertIn("inside(", b)
            self.assertLess(b.index("CAPS_IN)"), b.index("CAPS_PS)"))   # internal only when inside() said so, then PSRAM
            self.assertIn("return counted(p);", b)
        self.assertIn("IRAM_JPEG_FLOOR", body(jm, "static bool inside(size_t n)"))
        self.assertIn("uncount(p); __real_jpeg_free(p);", jm)

    def test_camplay_untouched_by_this(self):   # (another branch edits camplay.c)
        self.assertIn("jpeg_dec_open(&cfg, &s_dec)", rd("camplay.c"))


class PalReadBuffer(unittest.TestCase):
    def test_taken_only_with_room_and_let_go_for_the_player(self):
        sp = rd("sprites.c")
        b = body(sp, "static size_t read_all_inner(int fd, uint8_t *dst, size_t n, bool use_bounce)\n{")   # 23 Dec: read_all_b times it
        self.assertIn("BOUNCE_BYTES, IRAM_BOUNCE_FLOOR))", b)
        self.assertLess(b.index("iram_room("), b.index("bounce = heap_caps_malloc(BOUNCE_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);"))
        self.assertIn("heap_caps_free(bounce);", body(sp, "static void frames_release(void)"))
        self.assertIn("unsigned sprites_bounce_internal(void);", rd("sprites.h"))


class RecordingBuffer(unittest.TestCase):
    def test_only_while_a_file_is_open(self):
        au = rd("audio.c")
        w = body(au, "static void writer_task(void *arg)")
        self.assertNotIn("heap_caps_malloc(FILE_BUF_BYTES, MALLOC_CAP_INTERNAL)", w)   # no longer from boot on
        self.assertIn("char *filebuf = NULL;", w)
        self.assertLess(w.index("filebuf = filebuf_take();"), w.index("setvbuf(f, filebuf, _IOFBF, FILE_BUF_BYTES);"))
        self.assertLess(w.index("if (fclose(f) != 0)"), w.index("filebuf_give(&filebuf);"))
        t = body(au, "static char *filebuf_take(void)")
        self.assertIn("FILE_BUF_BYTES, IRAM_FILEBUF_FLOOR))", t)
        self.assertIn("heap_caps_malloc(FILE_BUF_BYTES, MALLOC_CAP_SPIRAM)", t)

    def test_play_buffers_in_psram(self):
        p = body(rd("audio.c"), "void audio_play(const int16_t *samples, size_t n)")
        self.assertIn("static EXT_RAM_BSS_ATTR int16_t st[512 * 2];", p)
        self.assertIn("static EXT_RAM_BSS_ATTR int16_t m[512];", p)


class StaticTables(unittest.TestCase):
    def test_more_files_in_psram(self):
        lf = rd("extram.lf")
        for f in ("weather_card", "ui_motion", "ui_cache", "haptic_lab", "haptic_lab_logic", "cameras_app", "voicechat"):
            self.assertIn("    %s (extram_bss)\n" % f, lf)
            src = rd(f + ".c")
            for bad in ("atomic_", "portMUX", "IRAM_ATTR", "Static"):   # what must stay internal
                self.assertNotIn(bad, src.replace("_Static_assert", ""), f)
        self.assertIn("archive: libespressif__esp_libsrtp.a", lf)
        self.assertIn("        datatypes (extram_bss)", lf)

    def test_status_poll_buffers_over_the_internal_limit(self):
        limit = int(re.search(r"CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=(\d+)", (FW.parent / "sdkconfig.defaults").read_text()).group(1))
        ms = rd("mac_status.c")
        self.assertGreater(int(re.search(r"#define HTTP_BUF (\d+)", ms).group(1)), limit)
        self.assertEqual(ms.count(".buffer_size = HTTP_BUF"), 2)
        self.assertEqual(ms.count(".buffer_size_tx = HTTP_BUF"), 2)


class LogLines(unittest.TestCase):
    def test_live_mem_for_every_call(self):
        lv = rd("live.c")
        end = body(lv, "static void mem_end(size_t before)")
        self.assertIn('use_log_keep("live mem: psram low %u largest after %u; internal from %u, after %u KB"', end)
        self.assertIn('use_log_keep("live mem %s, internal low/blk KB:%s", atomic_load(&s_solo) ? "by itself" : "via Mac", s_mem);', end)
        self.assertIn('mem_stage("oai");', body(lv, "static bool run_solo(const char *offer, int64_t began)"))
        self.assertLess(body(lv, "static void mem_stage(const char *name)").index("iram_trip_poll();"),
                        body(lv, "static void mem_stage(const char *name)").index("heap_caps_monitor_local_minimum_free_size_start();"))
        stages = " open 65/65 oai 65/65 connect 65/65 talk 65/65 close 65/65"   # every stage, two-digit KB
        self.assertLess(len("live mem by itself, internal low/blk KB:" + stages), 112)
        self.assertLess(len(stages) + 1, 96)   # s_mem

    def test_tripwire_wired(self):
        mn = rd("main.c")
        self.assertIn("iram_trip_poll();", mn)
        self.assertIn("iram_stacks_poll();", mn)
        self.assertIn('"iram_logic.c" "iram_trip.c"', rd("CMakeLists.txt"))
        tr = rd("iram_trip.c")
        self.assertIn("uxTaskGetSystemState(ts, cap, NULL)", tr)
        self.assertIn("usStackHighWaterMark", tr)
        self.assertIn("esp_ptr_internal(ts[i].pxStackBase)", tr)
        self.assertIn("!atomic_exchange(&s_fired, true)", tr)

    def test_new_lines_fit(self):
        for name in ("iram_trip.c", "live.c", "use_log.c"):
            for fmt in re.findall(r'use_log\("((?:[^"\\]|\\.)*)"', rd(name)):
                if name == "live.c" and not fmt.startswith("live mem"):
                    continue
                if fmt == "%s":
                    continue
                self.assertLess(len(worst(fmt)), 112, fmt)
        for fmt in re.findall(r'snprintf\(out, n, "((?:[^"\\]|\\.)*)"', rd("use_log.c")):
            if fmt != "%s":
                self.assertLess(len(worst(fmt)), 112, fmt)


if __name__ == "__main__":
    unittest.main()
