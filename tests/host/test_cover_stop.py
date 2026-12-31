"""29 Dec: a talk that started while Puffs fetched a cover from its music service waited up to 4 s for the ~40 KB of
internal memory the secure connection holds. cover_get runs here as it is in music.c, on a made-up clock and network."""
import pathlib
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
SIM = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ESP_OK 0
#define ESP_ERR_HTTP_EAGAIN 0x7007
#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_INTERNAL 0
#define pdMS_TO_TICKS(x) (x)
#define COVER_MAX (256 * 1024)
#define heap_caps_realloc(p, n, c) realloc(p, n)
#define heap_caps_free free
#define heap_caps_get_free_size(c) 90000
#define use_log(...) (void)0
typedef int esp_err_t; typedef int *esp_http_client_handle_t;
typedef struct { bool is_async; int timeout_ms; } esp_http_client_config_t;
static long long clk; static int talk_at, shut_at, stall, size, got, open_ms, held, cleaned, tmo; static bool as; static bool s_open = true;
static int64_t now_ms(void) { if (shut_at && clk >= shut_at) s_open = false; return clk; }
static bool live_busy(void) { return talk_at && clk >= talk_at; }
static void vTaskDelay(int t) { clk += t; }
static int h;
static esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) { as = c->is_async; tmo = c->timeout_ms; return &h; }
static void esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int t) { tmo = t; }
static int esp_http_client_open(esp_http_client_handle_t c, int n) { held = 1; if (as && clk < open_ms) { clk += 5; return ESP_ERR_HTTP_EAGAIN; } if (!as) clk += open_ms; return ESP_OK; }
static int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { if (stall == 1) { clk += tmo; return -ESP_ERR_HTTP_EAGAIN; } clk += 20; return size; }
static int esp_http_client_get_status_code(esp_http_client_handle_t c) { return 200; }
static int esp_http_client_read(esp_http_client_handle_t c, char *b, int n) {
    if (got >= size) return 0;
    if (stall == 2 && got > size / 2) { clk += tmo; return -ESP_ERR_HTTP_EAGAIN; }
    if (n > size - got) n = size - got; memset(b, 7, n); got += n; clk += n / 100; return n; }
static bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return got >= size; }
static void esp_http_client_cleanup(esp_http_client_handle_t c) { held = 0; cleaned++; }
"""
MAIN = r"""
int main(int c, char **v) {
    open_ms = atoi(v[1]); size = atoi(v[2]); stall = atoi(v[3]); talk_at = atoi(v[4]); shut_at = atoi(v[5]);
    esp_http_client_config_t cfg = { .is_async = atoi(v[6]), .timeout_ms = 1500 };
    int n = 0; uint8_t *b = cover_get(&cfg, &n);
    printf("%d %lld %d\n", b ? n : 0, clk, held == 0 && cleaned == 1); free(b);
}
"""


class CoverStop(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        src = (FW / "music.c").read_text()
        defs = "\n".join(x for x in src.splitlines() if x.startswith("#define COVER_") and "COVER_MAX" not in x and "COVER_TLS" not in x)
        f = src[src.index("static volatile bool s_now_cover;"):]
        f = f[:f.index("\n}\n", f.index("static uint8_t *cover_get(")) + 3]
        d = pathlib.Path(tempfile.mkdtemp())
        (d / "t.c").write_text(SIM + defs + "\n" + f + MAIN)
        cls.exe = d / "t"
        subprocess.run(["cc", "-O1", "-Wall", "-Werror", "-Wno-unused-parameter", "-fsanitize=address", "-o", str(cls.exe), str(d / "t.c")], check=True)

    def get(self, open_ms=400, size=60000, stall=0, talk=0, shut=0, service=1):
        r = subprocess.run([self.exe, *map(str, (open_ms, size, stall, talk, shut, service))], check=True, capture_output=True, text=True, timeout=10)
        n, ms, given_back = map(int, r.stdout.split())
        self.assertTrue(given_back)
        return n, ms

    def test_whole(self):
        self.assertEqual(self.get()[0], 60000)
        self.assertEqual(self.get(size=200000)[0], 200000)
        self.assertEqual(self.get(service=0)[0], 60000)   # a speaker's own picture: as before
        self.assertEqual(self.get(size=300000)[0], 0)      # too big

    def test_a_talk_stops_it_at_once_wherever_it_is(self):
        for kw in ({"open_ms": 3000, "talk": 1000}, {"stall": 1, "talk": 1000}, {"stall": 2, "talk": 1500}, {"size": 200000, "talk": 900}):
            n, ms = self.get(**kw)
            self.assertEqual(n, 0, kw)
            self.assertLessEqual(ms - kw["talk"], 130, kw)

    def test_music_closed_and_a_dead_line(self):
        n, ms = self.get(stall=2, shut=1200)
        self.assertEqual(n, 0)
        self.assertLessEqual(ms, 1330)   # one look (100 ms) and one read
        for stall in (1, 2):
            n, ms = self.get(stall=stall)
            self.assertEqual(n, 0)
            self.assertLess(ms, 8200)

    def test_only_the_services_and_both_log_lines(self):
        m = (FW / "music.c").read_text()
        i = m.index("static uint8_t *cover_from_service(")
        self.assertIn(".is_async = true", m[i:m.index("\n}\n", i)])
        self.assertEqual(m.count("is_async = true"), 1)
        self.assertIn("settings memory: %u of %u entries free", (FW / "main.c").read_text())
        self.assertIn('mail and calendar offered: %s\\n'.replace("\\n", ""), (FW / "live.c").read_text())


if __name__ == "__main__":
    unittest.main()
