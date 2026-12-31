"""No task with its stack in PSRAM maps flash: that stops the chip (30 Dec 1:55 PM, GET /api/ota; flash_reach.py says why)."""
import pathlib
import unittest

import flash_reach as fr

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware"


def ways(files=None):
    fns, by = fr.graph(files)
    out = []
    for f, t in fr.psram_tasks(files):
        for k in by.get(t, []):
            if f in ("http", k[0]):
                out += [" > ".join(p) for p in fr.paths(k, fns, by)]
    return out


class FlashMap(unittest.TestCase):
    def test_no_psram_stack_maps_flash(self):
        self.assertEqual(ways(), [])

    def test_the_web_server_and_the_tasks_are_seen(self):
        t = fr.psram_tasks()
        self.assertGreater(sum(f == "http" for f, _ in t), 25)
        self.assertIn(("http", "ota_get_handler"), t)
        self.assertIn(("ota.c", "pull_task"), t)
        fns, by = fr.graph()
        self.assertEqual([t for t in t if not by.get(t[1])], [])

    def test_it_catches_the_crash_of_30_dec(self):
        src = {"a.c": """static void deep(void)
{
    esp_ota_get_state_partition(run, &st);
}
static esp_err_t h(httpd_req_t *r)
{
    deep();
    return 0;
}
static void t(void *a)
{
    if (x) { deep(); }
}
void go(void)
{
    xTaskCreatePinnedToCoreWithCaps(t, "t", 4096, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM);
    httpd_uri_t u = { .handler = h };
}
"""}
        self.assertEqual(len(ways(src)), 2)

    def test_the_cache_stays_on_for_plain_flash_calls(self):   # else NVS from these tasks stops the chip too
        d = (FW / "sdkconfig.defaults").read_text()
        self.assertIn("CONFIG_SPIRAM_FETCH_INSTRUCTIONS=y", d)
        self.assertIn("CONFIG_SPIRAM_RODATA=y", d)

    def test_ota_state_is_kept_at_boot(self):
        o = (FW / "main/ota.c").read_text()
        h = o[o.index("esp_err_t ota_get_handler("):]
        self.assertIn("if (!sync_authorized_signed_only(req)) return ESP_OK;", h)
        self.assertIn("s_state", h)
        c = o[o.index("static void check_healthy("):o.index("void ota_boot_check(void)")]
        self.assertIn('s_state = "good";', c)


if __name__ == "__main__":
    unittest.main()
