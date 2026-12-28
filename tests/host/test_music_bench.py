"""The bench build's Music swipe bench: only in that build, touch-free (no finger fed in) and speaker-free (no
Sonos, volume or transport call), started once after 10 s idle or by the Mac, stopped by a real touch or by leaving
Music, and logging fps per run: the ring live, left out while moving, and cached (26 Dec)."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
MUSIC = (FW / "music.c").read_text()


def bench():
    i = MUSIC.index("// ---- The swipe bench")
    return MUSIC[i:MUSIC.index("void music_bench_arm(void)", i)]


class MusicBench(unittest.TestCase):
    def test_only_in_the_ab_build(self):
        b = bench()
        self.assertIn("#ifdef CONFIG_PUFFS_MUSIC_BENCH", b)
        self.assertTrue(b.rstrip().endswith("#endif"))
        t = MUSIC[MUSIC.index("void music_tick(void)"):]
        self.assertIn("#ifdef CONFIG_PUFFS_MUSIC_BENCH\n    if (s_panel) { bsp_display_lock(-1); bench_poll(); bsp_display_unlock(); }", t)
        k = (FW / "Kconfig.projbuild").read_text()
        self.assertIn("config PUFFS_MUSIC_BENCH", k)
        self.assertIn("default n", k[k.index("config PUFFS_MUSIC_BENCH"):][:200])

    def test_no_speaker_volume_or_transport(self):
        b = bench()
        for bad in ("post_job", "send_volume", "request(", "request_to(", "sd_", "J_ACT", "J_PLAY", "J_SVOL", "J_ROOM",
                    "music_hw_volume", "btn_cb", "ring_set", "vp_show", "pick_show", "play_cb", "next_cb", "prev_cb"):
            self.assertNotIn(bad, b, bad)
        # it moves pages only, PG_NOW and PG_CTRL (Recent would ask the Mac for its list)
        pages = set(re.findall(r"go_page\(([^,]+),", b))
        self.assertTrue(pages <= {"PG_NOW", "s_bn.step % 2 ? PG_NOW : PG_CTRL"}, pages)
        gp = MUSIC[MUSIC.index("static void go_page(int page, float v)"):]
        gp = gp[:gp.index("\n}\n")]
        self.assertIn("if (page == PG_RECENT) post_job(J_RECENTS, NULL, NULL);", gp)   # the only job go_page posts

    def test_no_touch_fed_in(self):
        b = bench()
        for bad in ("ui_fps_swipe", "ui_fps_stroke", "lv_indev", "indev_read", "LV_EVENT_PRESS", "LV_EVENT_CLICKED"):
            self.assertNotIn(bad, b, bad)

    def test_started_once_or_by_the_mac_and_stopped_by_a_finger(self):
        b = bench()
        self.assertIn("bool go = (s_bn.armed || !s_bn.done_auto) && idle >= BENCH_IDLE_MS && idle <= BENCH_LATE_MS;", b)
        self.assertNotIn("lv_display_trigger_activity", b)   # never keeps the screen awake
        self.assertIn("#define BENCH_IDLE_MS  10000", b)
        self.assertIn("if (ui_fps_real_press_at() > s_bn.t0 || !s_open || !nav_music_on_top()) { bench_stop(", b)
        self.assertIn("!vp_open() && !pick_open() && !s_ring_held", b)
        self.assertIn('if (!strncmp(out, "ok bench", 8)) music_bench_arm();', (FW / "main.c").read_text())
        br = (ROOT / "companion" / "puffs_bridge.py").read_text()
        self.assertIn('if self.path == "/api/music-bench" and self.client_address[0] in ("127.0.0.1", "::1"):', br)
        self.assertIn('return self._reply(200, b"ok bench")', br)

    def test_logs_per_run(self):
        b = bench()
        self.assertIn('"bench %s: %d frames in %d ms moving (%.1f fps), render avg %d ms, max %d ms"', b)
        self.assertIn('"bench %s: CPU over %u ms: lvgl %u ms, swdraw %u ms"', b)
        self.assertNotIn("cover", b)   # the cover background's runs are gone (26 Dec)


class BenchInTheLog(unittest.TestCase):
    def test_results_reach_battery_log(self):   # read from the Mac, never over USB serial
        self.assertIn("#define BENCH_LOG(...) do { ESP_LOGI(TAG, __VA_ARGS__); use_log(__VA_ARGS__); } while (0)", MUSIC)
        self.assertNotRegex(MUSIC, r'ESP_LOGI\(TAG, "bench')


class RingRuns(unittest.TestCase):   # the ring live, left out while moving, cached: its cost and the cache's gain
    def test_three_runs(self):
        b = bench()
        self.assertIn("#define BENCH_RUNS     3", b)
        self.assertIn('{ "gradient", "gradient, no ring while moving", "gradient, ring cached" }', b)
        st = b[b.index("static void bench_phase_start"):]
        st = st[:st.index("\n}\n")]
        self.assertIn("s_bench_ring_live = s_bn.phase == 0;", st)
        self.assertIn("s_bench_no_ring = s_bn.phase == 1;", st)
        stop = b[b.index("static void bench_stop"):]
        stop = stop[:stop.index("\n}\n")]
        self.assertIn("s_bench_no_ring = false;", stop)
        self.assertIn("s_bench_ring_live = false;", stop)
        self.assertIn("go_page(PG_NOW, 0);", stop)

    def test_ring_switches_only_in_the_bench_build(self):
        r = MUSIC[MUSIC.index("static void ring_draw_cb(lv_event_t *e)"):]
        r = r[:r.index("\n}\n")]
        self.assertIn("#ifdef CONFIG_PUFFS_MUSIC_BENCH\n    if (s_bench_no_ring && gp_spring_running(&s_off)) return;\n#endif", r)
        c = MUSIC[MUSIC.index("static bool ring_cache_blit("):]
        c = c[:c.index("\n}\n")]
        self.assertIn("#ifdef CONFIG_PUFFS_MUSIC_BENCH\n    if (s_bench_ring_live) return false;\n#endif", c)
        i = MUSIC.index("static bool s_bench_no_ring;")
        self.assertIn("#ifdef CONFIG_PUFFS_MUSIC_BENCH", MUSIC[i - 40:i])

    def test_fits_before_the_doze(self):   # start (15 s at most) + three runs < 60 s, never kept awake
        b = bench()
        late = int(re.search(r"#define BENCH_LATE_MS\s+(\d+)", b).group(1))
        trips = int(re.search(r"#define BENCH_TRIPS\s+(\d+)", b).group(1))
        step = int(re.search(r"#define BENCH_STEP_MS\s+(\d+)", b).group(1))
        self.assertLess(late + 3 * (800 + 2 * trips * step), 60000)


if __name__ == "__main__":
    unittest.main()
