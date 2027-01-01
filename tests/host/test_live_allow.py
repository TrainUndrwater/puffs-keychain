"""May a talk be about a video or an alert: what the Mac last said is kept over a restart (31 Dec), a no as well as a yes."""
import pathlib
import re
import subprocess
import tempfile
import unittest

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
CJSON = next(iter(sorted((FW.parent / "managed_components").glob("*cjson/cJSON/cJSON.c"))), None)

PROG = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "cJSON.h"
#include "live_allow.h"
typedef int nvs_handle_t, esp_err_t; enum { NVS_READONLY, NVS_READWRITE };
#define ESP_OK 0
static int flash = -1, writes, bad; static int64_t clock_us = 1;
static int nvs_open(const char *n, int m, int *h) { *h = 0; return m == NVS_READWRITE && bad; }
static void nvs_close(int h) { (void)h; } static int nvs_commit(int h) { (void)h; return 0; }
static int nvs_get_u8(int h, const char *k, uint8_t *v) { if (flash < 0) return 1; *v = (uint8_t)flash; return 0; }
static int nvs_set_u8(int h, const char *k, uint8_t v) { flash = v; writes++; return 0; }
#define esp_timer_get_time() clock_us
#define use_log(...) ((void)0)
ALLOW
static bool s_live_none, s_online = true;
STATUS
static void heard(const char *j)   // a check-in, then the main loop
{
    cJSON *root = cJSON_Parse(j); assert(root);
    APPLY
    cJSON_Delete(root);
    if (live_allow_saving()) live_allow_save();
}
static void restart(void) { s_now = s_kept = 0; s_live_none = s_online = false; live_allow_load(); }
#define IS(v, a) assert(mac_live_video() == (v) && mac_live_alerts() == (a))
int main(void)
{
    restart(); IS(0, 0);                                        /* never said: no */
    s_online = true;
    heard("{\"live\":{\"video\":false,\"alerts\":false}}"); assert(!writes);
    heard("{\"live\":{\"video\":true,\"alerts\":true}}"); IS(1, 1); assert(writes == 1);
    heard("{\"live\":{\"video\":true,\"alerts\":true}}"); assert(writes == 1);      /* only when changed */
    restart(); IS(1, 1);                                        /* the Mac off: as it last said */
    s_online = true;
    heard("{}"); IS(1, 1);                                      /* not in the answer: nothing changes */
    heard("{\"live\":{}}"); heard("{\"live\":{\"video\":null}}"); IS(1, 1); assert(writes == 1);
    heard("{\"live\":null}"); IS(0, 0); assert(writes == 1);   /* live voice off on a Mac that is there: the usual way */
    s_online = false; IS(1, 1); s_online = true;
    heard("{\"live\":{\"video\":true,\"alerts\":false}}"); IS(1, 0); assert(writes == 2);
    restart(); IS(1, 0);                                        /* a no is kept too */
    s_online = true; bad = 1;
    heard("{\"live\":{\"video\":false}}"); IS(0, 0); assert(writes == 2 && !live_allow_saving());   /* flash busy: later */
    bad = 0; clock_us += 61000000; assert(live_allow_saving()); live_allow_save(); assert(writes == 3);
    restart(); IS(0, 0);
    flash = 200; restart(); IS(0, 0);
    return 0;
}
'''


class Allow(unittest.TestCase):
    @unittest.skipUnless(CJSON, "needs managed_components")
    def test_kept_over_a_restart(self):
        ms, inc = read("mac_status.c"), lambda s: re.sub(r'#include "[^\n]*\n', "", s)
        a = ms.index('    const cJSON *live = cJSON_GetObjectItem(root, "live");')
        said = ms[ms.index("static int said("):ms.index("static void apply(")]
        gets = "\n".join(re.findall(r"^bool mac_live_\w+\(void\) .*$", ms, re.M))
        prog = (PROG.replace("ALLOW", inc(read("live_allow.c"))).replace("STATUS", said + gets)
                .replace("APPLY", ms[a:ms.index(";\n", ms.index("live_allow_said(", a)) + 1]))
        with tempfile.TemporaryDirectory() as d:
            (pathlib.Path(d) / "t.c").write_text(prog)
            subprocess.run(["cc", "-std=gnu11", "-g", "-fsanitize=address,undefined", f"-I{FW}", f"-I{CJSON.parent}", f"{d}/t.c", str(CJSON),
                            "-lm", "-o", f"{d}/t"], check=True)
            subprocess.run([f"{d}/t"], check=True, env={"ASAN_OPTIONS": "detect_leaks=0"})

    def test_hooked_in(self):
        m = read("main.c")
        self.assertLess(m.index("nvs_flash_init();"), m.index("    live_allow_load();"))
        self.assertLess(m.index("    live_allow_load();"), m.index("mac_status_start();"))
        self.assertIn("if (live_allow_saving() && !live_busy() && !talk_busy() &&", m)   # never as a talk starts
        self.assertIn('"live_allow.c"', read("CMakeLists.txt"))


if __name__ == "__main__":
    unittest.main()
