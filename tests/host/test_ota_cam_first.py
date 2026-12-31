"""30 Dec: an install had just taken its 2 x 256 KB when a camera alert came; PSRAM's largest free piece was
172 KB, so neither its still nor its clip had room. An alert goes first: an offer waits, a download stops and gives its
buffers back with nothing reported (the bridge keeps offering a build until got / failed / refused), and a build ready to
start waits for the alert to go. ota.c's own functions run here, the writer as a thread, against stand-ins."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware" / "main"
sys.path.insert(0, str(ROOT / "companion"))

STUBS = r"""
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "ota_space_logic.h"
#include "ota_inuse_logic.h"
#define OTA_RETRY_MS 20000
#define OTA_MIN_BATTERY 30
#define NO_ROOM "no room for the task"
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define use_log(...) ((void)0)
#define portMAX_DELAY 0
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define WIFI_PS_NONE 0
#define WIFI_PS_MIN_MODEM 1
#define ESP_OK 0
#define ESP_ERR_OTA_ROLLBACK_INVALID_STATE 9
#define MALLOC_CAP_SPIRAM 0
#define heap_caps_get_free_size(c) 0u
#define heap_caps_get_largest_free_block(c) 0u
#define vTaskDelete(x) return
#define vTaskDeleteWithCaps(x) ((void)0)
#define esp_wifi_set_ps(x) ((void)0)
typedef int esp_err_t; typedef int esp_ota_handle_t; typedef struct { long size; char label[17]; } esp_partition_t;
typedef struct { char version[32], project_name[32]; } esp_app_desc_t;
typedef struct { bool ok, usb; int percent; } power_status_t;
typedef struct { uint32_t magic; char sha[65]; } ota_take_t;
typedef int mbedtls_sha256_context;
// queues of pointers and semaphores, blocking
typedef struct { pthread_mutex_t m; pthread_cond_t c; int n; size_t sz; char d[4][32]; } q_t;
typedef q_t *QueueHandle_t; typedef q_t *SemaphoreHandle_t;
static q_t *xQueueCreate(int n, size_t sz) { (void)n; q_t *q = calloc(1, sizeof(*q)); q->sz = sz; pthread_mutex_init(&q->m, 0); pthread_cond_init(&q->c, 0); return q; }
static void xQueueSend(q_t *q, const void *p, int w) { (void)w; pthread_mutex_lock(&q->m); memcpy(q->d[q->n++], p, q->sz); pthread_cond_broadcast(&q->c); pthread_mutex_unlock(&q->m); }
static void xQueueReceive(q_t *q, void *p, int w) { (void)w; pthread_mutex_lock(&q->m); while (!q->n) pthread_cond_wait(&q->c, &q->m); memcpy(p, q->d[0], q->sz); memmove(q->d[0], q->d[1], 3 * 32); q->n--; pthread_mutex_unlock(&q->m); }
#define xSemaphoreCreateBinary() xQueueCreate(1, 1)
#define xSemaphoreGive(s) xQueueSend(s, "", 0)
#define xSemaphoreTake(s, w) do { char x_[32]; xQueueReceive(s, x_, 0); } while (0)
#define vQueueDelete(q) free(q)
#define vSemaphoreDelete(q) free(q)
static bool fetching, waiting, showing;      // the alert
static int held, begun, aborted, switched, restarts, reports, asks, alert_at = -1, alert_ticks, delays;
static char last_state[16];
bool watch_cam_fetching(void) { return fetching; }
bool cam_alert_waiting(void) { return waiting; }
bool cam_alert_showing(void) { return showing; }
static void vTaskDelay(int t) { (void)t; delays++; if (alert_ticks && !--alert_ticks) showing = false; }
static int64_t esp_timer_get_time(void) { return 60000000; }
static bool app_screen_awake(void) { return true; }
static int64_t app_idle_ms(void) { return 600000; }
static bool live_busy(void) { return false; }
static bool talk_busy(void) { return false; }
static bool camplay_busy(void) { return showing; }
static bool audio_note_active(void) { return false; }
static bool sync_away(void) { return false; }
static power_status_t power_read(void) { return (power_status_t){ true, true, 90 }; }
static const char *nav_app_name(void) { return NULL; }
static void ui_status_updating(bool on) { (void)on; }
static void arena_lend_one(bool on, size_t n) { (void)on; (void)n; }
static void give_frames_back(bool b) { (void)b; }
static bool rest_close_for_room(void) { return false; }
static void take_bufs(char **a, char **b, int *c) { (void)a; (void)b; (void)c; }
static unsigned psram_blk_kb(void) { return 0; }
static void *room_get(size_t n) { held++; return malloc(n); }
static void bigbuf_drop(void *p) { if (p) { held--; free(p); } }
static void make_room_if_all(void) {}
static bool hold_still(void) { return false; }
static bool borrow_all(void) { return false; }
#define still_get room_get
#define piece_get room_get
static void storage_drain(int ms) { (void)ms; }
static void esp_restart(void) { restarts++; }
static void ota_poll(void) {}
static const esp_partition_t PART = { 5 << 20, "ota_1" };
static const esp_app_desc_t DESC = { "v", "puffs" };
#define esp_ota_get_next_update_partition(x) (&PART)
static const esp_app_desc_t *esp_app_get_description(void) { return &DESC; }
static int esp_ota_begin(const esp_partition_t *p, size_t n, int *h) { (void)p; (void)n; *h = ++begun; return 0; }
static int esp_ota_write(int h, const void *p, size_t n) { (void)h; (void)p; (void)n; return 0; }
static void esp_ota_abort(int h) { (void)h; aborted++; }
static int esp_ota_end(int h) { (void)h; return 0; }
static int esp_ota_get_partition_description(const esp_partition_t *p, esp_app_desc_t *d) { (void)p; *d = DESC; return 0; }
static int esp_ota_set_boot_partition(const esp_partition_t *p) { (void)p; switched++; return 0; }
#define mbedtls_sha256_init(x) ((void)0)
#define mbedtls_sha256_starts(x, y) ((void)0)
#define mbedtls_sha256_update(x, p, n) ((void)0)
#define mbedtls_sha256_finish(x, out) memset(out, 0xab, 32)
#define mbedtls_sha256_free(x) ((void)0)
static int watch_request(const char *path, bool post, char *out, int cap, int ms)
{
    (void)path; (void)post; (void)out; (void)ms;
    if (asks++ == alert_at) fetching = true;   // the alert comes while this piece is on its way
    return cap - 1;
}
static pthread_t writer_t;
static void write_task(void *arg);
static void *writer_run(void *a) { write_task(a); return NULL; }
#define xTaskCreatePinnedToCore(f, ...) (pthread_create(&writer_t, NULL, writer_run, NULL), pdPASS)
static void pull_task(void *arg);
#define xTaskCreatePinnedToCoreWithCaps(f, ...) (f(NULL), pdPASS)
static volatile bool s_pulling, s_push, s_restart;
static int64_t s_retry_at;
static char s_failed[65], s_offer[65], s_last[65], s_take_after[65];
static long s_offer_size;
static ota_take_t s_take;
static void report_code(const char *state, const char *why, int ms, int code) { (void)why; (void)ms; (void)code; reports++; snprintf(last_state, sizeof(last_state), "%s", state); }
static void report(const char *state, const char *why, int ms) { report_code(state, why, ms, 0); }
static void remember_fetched(const char *sha) { snprintf(s_last, sizeof(s_last), "%s", sha); }
"""

MAIN = r"""
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void)
{
    const char *sha = "abababababababababababababababababababababababababababababababab";
    const long size = 5 * OTA_PIECE_BIG + 1000;
    // an alert in any of its stages: the offer waits, nothing taken, nothing reported
    bool *stage[] = { &fetching, &waiting, &showing };
    for (int i = 0; i < 3; i++) {
        *stage[i] = true;
        ota_offer(size, sha, true);
        CHECK(!s_pulling && !held && !begun && !reports && !asks);
        *stage[i] = false;
    }
    // it comes with the third piece on its way: the buffers go back, the slot is dropped, the build isn't a failed one
    alert_at = 2;
    ota_offer(size, sha, false);
    pthread_join(writer_t, NULL);
    CHECK(asks == 3 && begun == 1 && aborted == 1 && !switched);
    CHECK(!held && !s_room_held && !s_pulling && !reports && !s_failed[0] && !s_restart);
    ota_offer(size, sha, false);   // still there
    CHECK(begun == 1);
    // gone: the same build again, whole; then an alert as it's about to restart
    fetching = false;
    asks = 0;
    alert_at = -1;
    ota_offer(size, sha, false);
    CHECK(asks == 6 && begun == 2 && switched == 1 && !held && !strcmp(last_state, "got"));
    CHECK(ota_restart_wanted());
    pthread_join(writer_t, NULL);
    CHECK(restarts == 1);
    showing = true;
    CHECK(!ota_restart_wanted());
    // the writer's own restart, 15 s later: an alert's 40 s don't count
    delays = 0; alert_ticks = 400; s_last[0] = 0; s_pulling = false; s_restart = false;
    showing = false;
    s_offer_size = size;
    snprintf(s_offer, sizeof(s_offer), "%s", sha);
    held_alert = true;
    pull_task(NULL);
    pthread_join(writer_t, NULL);
    CHECK(restarts == 2 && delays >= 400 + 149 && !showing);
    return 0;
}
"""


def fn(src, head):
    s = src[src.index(head):]
    return s[:s.index("\n}\n") + 3]


class CamFirst(unittest.TestCase):
    def test_the_alert_goes_first(self):
        o = (FW / "ota.c").read_text()
        head = o[o.index('#define CAM_FIRST '):o.index("// What GET /api/ota says of this start")]
        mid = o[o.index("typedef struct { char *p; int n; } piece_t;"):o.index("static void write_task(")]
        code = "\n".join([STUBS, "static bool held_alert;", head, fn(o, "static bool hex32("), mid,
                          fn(o, "static void write_task(void *arg)"), "static bool s_still_all;",
                          fn(o, "static void pull_task(void *arg)"), fn(o, "void ota_offer("), MAIN])
        # the last case: the alert is up from the moment the slot is switched
        code = code.replace("switched++; return 0;", "switched++; if (held_alert) showing = true; return 0;")
        code = code.replace("static int held,", "static bool held_alert;\nstatic int held,", 1)
        d = Path(tempfile.mkdtemp())
        (d / "t.c").write_text(code)
        r = subprocess.run(["cc", "-w", "-O1", "-I", str(FW), "-o", str(d / "t"), str(d / "t.c"), str(FW / "ota_space_logic.c"),
                            str(FW / "ota_inuse_logic.c"), "-lpthread"], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[:3000])
        r = subprocess.run([str(d / "t")], capture_output=True, text=True, timeout=30)
        self.assertEqual((r.returncode, r.stdout), (0, ""))

    def test_the_still_waits_for_the_buffers(self):
        w = (FW / "watch.c").read_text()
        job = fn(w, "static bool camera_job(")
        at = [job.index(x) for x in ("s_cam_fetch = true;", "ota_room_wait();", "watch_camera_still_full(id, &side);",
                                     "camplay_cache(id);", "s_cam_fetch = false;")]
        self.assertEqual(at, sorted(at))
        self.assertNotIn("return", job[at[0]:at[-1]])   # never left on
        m = (FW / "main.c").read_text()
        self.assertEqual(len(re.findall(r"ota_restart_wanted\(\)", m)), 1)

    def test_the_bridge_keeps_offering_a_build_not_reported_on(self):
        import puffs_ota_relay as r
        r._reports.clear()
        r._staged.clear()
        r._staged.update(image=b"\xe9" * 10, sha256="ab" * 32, size=10, at=r.time.time(), now=False)
        try:
            self.assertEqual(r.chunk({"off": ["0"], "len": ["4"]})[0], 200)   # a download begun, then stopped
            self.assertEqual(r.offer()["sha256"], "ab" * 32)
            self.assertEqual(r.chunk({"off": ["0"], "len": ["4"]})[0], 200)   # and again from the start
        finally:
            r._staged.clear()


if __name__ == "__main__":
    unittest.main()
