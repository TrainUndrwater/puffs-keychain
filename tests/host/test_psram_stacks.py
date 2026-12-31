"""Tasks with their stack in PSRAM (livetools 10 KB, sonoskit 8 KB, the music worker, httpd) and flash (24 Dec review).

ESP-IDF turns the cache off during a flash operation unless code and read-only data already run from PSRAM; with the
cache off, a task whose stack is in PSRAM crashes (cache_utils.c asserts the stack is in internal RAM). Puffs keeps
SPIRAM_FETCH_INSTRUCTIONS and SPIRAM_RODATA on, so spi_flash_os_func_app.c never turns the cache off
(SPI_FLASH_CACHE_NO_DISABLE). That is what lets those tasks read or write NVS. Should that ever change, these tests
say why it matters. And the one lazy NVS read on their path, the home key, is read once at boot on the main task.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware"


class PsramStacksAndFlash(unittest.TestCase):
    def test_flash_operations_leave_the_cache_on(self):
        d = (FW / "sdkconfig.defaults").read_text()
        for line in ("CONFIG_SPIRAM_FETCH_INSTRUCTIONS=y", "CONFIG_SPIRAM_RODATA=y", "CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY=y"):
            self.assertIn(line, d.splitlines())

    def test_home_key_read_at_boot_on_the_main_task(self):
        sync = (FW / "main" / "sync.c").read_text()
        body = sync[sync.index("esp_err_t sync_init(void)\n{"):]
        body = body[:body.index("\n}\n")]
        self.assertLess(body.index("(void)home_key();"), body.index("esp_netif_init()"))   # first thing, before Wi-Fi
        main = (FW / "main" / "main.c").read_text()
        app = main[main.index("void app_main(void)"):]
        boot = app.index("sync_init();")
        # the tasks with PSRAM stacks that sign requests start after it
        for later in ("sonos_find_init();", "live_kit_start();"):
            if later in app:
                self.assertGreater(app.index(later), boot, later)

    def test_sonos_writes_flash_only_from_the_main_task(self):
        if not (FW / "main" / "sonos_find.c").exists():
            self.skipTest("no Sonos search in this build")
        f = (FW / "main" / "sonos_find.c").read_text()
        for fn in ("static void kit_ask(void)", "static void kit_task(void *arg)", "static find_t pass(", "static find_t find_run(", "find_t sonos_find_if("):
            body = f[f.index(fn):]
            body = body[:body.index("\n}\n")]
            self.assertNotIn("nvs_set", body, fn)
            self.assertNotIn("nvs_commit", body, fn)


if __name__ == "__main__":
    unittest.main()
