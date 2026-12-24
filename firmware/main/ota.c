// Flashing over Wi-Fi (owner, 19 Dec). See ota.h and docs/OTA.md.
//
// tools/puffs_ota.py hands the build to the bridge on the Mac; the keychain fetches it from there
// (see "the keychain fetches it" below) and keeps it only if its sha256 matches the offer, which
// came in a sealed answer to the keychain's own signed check-in.
//
// A new build starts "pending". It's marked good once it has been up 60 s and has an address on
// the Wi-Fi (so it can take the next fix). If it restarts before that, for any reason, the
// bootloader goes back to the build before it (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE).
#include "ota.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "mbedtls/sha256.h"

#include "power.h"
#include "sync.h"
#include "use_log.h"
#include "storage.h"   // storage_drain before the restart
#include "nvs.h"
#include "live.h"
#include "talk.h"
#include "watch.h"

static const char *TAG = "ota";

#define OTA_GOOD_AFTER_S   60     // up this long, with Wi-Fi, before a new build counts as good
#define OTA_MIN_BATTERY    30     // on battery alone, refuse below this percent

static esp_timer_handle_t s_check;
static void report(const char *state, const char *why, int ms);
#define OTA_CHUNK (256 * 1024)   // the bridge's most per piece (puffs_ota_relay.CHUNK_MAX)
#define OTA_CHUNK_SMALL (128 * 1024)   // if PSRAM can't spare two big ones

static volatile bool s_pulling;
static volatile bool s_settling;    // a new build not yet marked good (and its report not sent)
static char s_report[400];          // the next report for the bridge (s_report_due), under s_mux
static volatile bool s_report_due;
static volatile int s_report_seq;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_last[65];             // NVS ota_last, read at boot (NVS can't be read from a PSRAM stack)
// No room in internal RAM for the fetch's two tasks (19 Dec 1:13 PM, "no room for the task": the
// critical pill fix never came) isn't the build's fault: the offer is taken again a little later
#define NO_ROOM "no room for the task"
#define OTA_RETRY_MS 20000
static int64_t s_retry_at;         // ms since boot: not before this after a NO_ROOM
static char s_failed[65];           // a build that failed here: not fetched again while still offered
static char s_offer[65];            // the sha256 being fetched now
static long s_offer_size;

static volatile bool s_restart;   // main's loop restarts after writing battery.log

bool ota_restart_wanted(void) { return s_restart; }

static void check_healthy(void *arg)
{
    (void)arg;
    if (!sync_connected()) {   // try again in 30 s; a restart before then rolls back
        esp_timer_start_once(s_check, 30 * 1000000LL);
        return;
    }
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        ESP_LOGI(TAG, "new build marked good");
        report("good", "", 0);   // tools/puffs_ota.py waits for this
        s_settling = false;      // the report is due now: ota_settling() stays true until it's sent
    }
}

void ota_boot_check(void)
{
    nvs_handle_t n;   // app_main: an internal stack, so NVS is fine here
    size_t len = sizeof(s_last);
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_str(n, "ota_last", s_last, &len); nvs_close(n); }
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_app_desc_t *d = esp_app_get_description();
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
    if (bad) use_log("ota: a build in %s didn't stay up and was rolled back", bad->label);
    esp_ota_img_states_t st;
    if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        use_log("ota: new build %s in %s, checking it stays up", d->version, run->label);
        s_settling = true;
        const esp_timer_create_args_t a = { .callback = check_healthy, .name = "ota_check" };
        if (esp_timer_create(&a, &s_check) == ESP_OK) esp_timer_start_once(s_check, OTA_GOOD_AFTER_S * 1000000LL);
    }
}

static bool hex32(const char *s, uint8_t out[32])
{
    if (strlen(s) != 64) return false;
    for (int i = 0; i < 32; i++) {
        unsigned v;
        if (sscanf(s + 2 * i, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

// ------------------------------------------------------------------ the keychain fetches it
// The Mac can't open a connection to the keychain on this network (19 Dec: every connection the
// Mac starts times out; the keychain's own requests to the Mac work). So the bridge holds the new
// build, offers it in the keychain's /status check-in ({"ota": {"size", "sha256"}}), and the
// keychain fetches it over its own signed, sealed requests (GET /ota/image?off=&len=), writes it to
// the spare slot, and switches only if the sha256 matches the offer. It tells the bridge how it
// went (POST /ota/report), and again once the new build is marked good.

static void report(const char *state, const char *why, int ms)
{
    const esp_app_desc_t *d = esp_app_get_description();
    char elf[65], r[sizeof(s_report)];
    for (int i = 0; i < 32; i++) sprintf(elf + 2 * i, "%02x", d->app_elf_sha256[i]);
    snprintf(r, sizeof(r), "{\"state\":\"%s\",\"why\":\"%.96s\",\"ms\":%d,\"version\":\"%.32s\",\"sha\":\"%.64s\",\"elf\":\"%s\"}",
             state, why ? why : "", ms, d->version, s_offer, elf);
    taskENTER_CRITICAL(&s_mux);
    memcpy(s_report, r, sizeof(r));
    s_report_seq++;
    s_report_due = true;
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s%s%s", state, why && *why ? ": " : "", why ? why : "");
    use_log("ota: %s%s%s", state, why && *why ? ", " : "", why ? why : "");
}

static void remember_fetched(const char *sha)   // write_task only (internal stack): never fetched twice
{
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_str(n, "ota_last", sha); nvs_commit(n); nvs_close(n); }
    snprintf(s_last, sizeof(s_last), "%s", sha);
}

// Fetch and write overlap (19 Dec, second Wi-Fi flash: erase 3.7 s, fetch 22.4 s, write 6.6 s, one
// after the other): the writer takes a piece from s_full, hashes and writes it, and hands the
// buffer back on s_free while the next piece is already coming in. Pieces stay in order (FIFO),
// so the sha256 is the same as before. A NULL piece ends it.
typedef struct { char *p; int n; } piece_t;
static QueueHandle_t s_full, s_free;
static SemaphoreHandle_t s_wdone, s_wbegun;
static volatile bool s_wfail;
static int64_t s_twrite, s_terase;
// The writer is the only task that touches flash (19 Dec: the fetch's stack went to PSRAM, so a
// busy moment needs 4 KB of internal RAM for a flash, not 10): it opens the spare slot (the erase),
// hashes and writes each piece, and at the end checks the sha256, closes the slot, checks it's a
// Puffs build, switches to it and remembers it in NVS. What it found goes back in these:
static const char *s_wwhy;          // NULL: all good
static long s_wsize;
static const uint8_t *s_wwant;
static char s_wver[33], s_wlabel[17];

static void write_task(void *arg)   // internal-RAM stack: flash writes can't run on a PSRAM stack
{
    (void)arg;
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t h = 0;
    const char *why = NULL;
    if (!part) why = "no spare slot";
    else if (s_wsize <= 0 || s_wsize > (long)part->size) why = "bad size";
    else {
        snprintf(s_wlabel, sizeof(s_wlabel), "%s", part->label);
        int64_t te = esp_timer_get_time();   // the whole size erased up front, in 64 KB blocks
        esp_err_t e = esp_ota_begin(part, (size_t)s_wsize, &h);
        s_terase = esp_timer_get_time() - te;
        if (e != ESP_OK) { h = 0; why = e == ESP_ERR_OTA_ROLLBACK_INVALID_STATE ? "the last new build is still being checked" : "can't open the spare slot"; }
    }
    s_wwhy = why;
    xSemaphoreGive(s_wbegun);
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    piece_t pc;
    for (;;) {   // runs even after a failed open, so the fetch always gets its buffers back
        xQueueReceive(s_full, &pc, portMAX_DELAY);
        if (!pc.p) break;
        if (h && !s_wfail) {
            mbedtls_sha256_update(&sha, (const unsigned char *)pc.p, pc.n);
            int64_t tw = esp_timer_get_time();
            if (esp_ota_write(h, pc.p, pc.n) != ESP_OK) s_wfail = true;
            s_twrite += esp_timer_get_time() - tw;
        }
        xQueueSend(s_free, &pc, portMAX_DELAY);
    }
    uint8_t got[32];
    mbedtls_sha256_finish(&sha, got);
    mbedtls_sha256_free(&sha);
    why = s_wwhy;   // the fetch sets it before the end if the transfer failed
    if (!why && s_wfail) why = "write failed";
    if (!why && memcmp(got, s_wwant, 32) != 0) why = "sha256 doesn't match";   // not what the bridge offered
    if (h && why) esp_ota_abort(h);
    esp_app_desc_t nd;
    if (!why && esp_ota_end(h) != ESP_OK) why = "not a valid build";
    if (!why && (esp_ota_get_partition_description(part, &nd) != ESP_OK ||
                 strncmp(nd.project_name, esp_app_get_description()->project_name, sizeof(nd.project_name)) != 0))
        why = "not a Puffs build";
    if (!why && esp_ota_set_boot_partition(part) != ESP_OK) why = "can't switch slots";
    if (!why) {
        snprintf(s_wver, sizeof(s_wver), "%.32s", nd.version);
        remember_fetched(s_offer);
    }
    s_wwhy = why;
    xSemaphoreGive(s_wdone);
    if (why) { vTaskDelete(NULL); return; }
    // the fetch reports "got"; main's loop writes battery.log and restarts (silently: only a real
    // power-on chimes); if it doesn't within 15 s, restart from here (an internal stack)
    for (int i = 0; i < 150; i++) vTaskDelay(pdMS_TO_TICKS(100));
    storage_drain(2000);
    esp_restart();
}

// The fetch: HTTP only, no flash, so its stack is in PSRAM (19 Dec 1:13 PM: "no room for the task")
static void pull_task(void *arg)
{
    (void)arg;
    uint8_t want[32];
    long size = s_offer_size;
    int chunk = OTA_CHUNK;
    char *buf = heap_caps_malloc(chunk + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *buf2 = buf ? heap_caps_malloc(chunk + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    if (!buf2) {   // tight PSRAM: two smaller pieces, then one
        free(buf);
        chunk = OTA_CHUNK_SMALL;
        buf = heap_caps_malloc(chunk + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        buf2 = buf ? heap_caps_malloc(chunk + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    }
    use_log("ota: fetching, PSRAM %u KB free, largest %u, with its %d x %d KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), buf2 ? 2 : buf ? 1 : 0, chunk / 1024);
    const char *why = NULL;
    int64_t t0 = esp_timer_get_time(), t_net = 0, t_max = 0;
    int pieces = 0;
    bool writer = false;
    if (!hex32(s_offer, want)) why = "bad sha";
    else if (!buf) why = "no memory";
    if (!why) {
        s_full = xQueueCreate(3, sizeof(piece_t));
        s_free = xQueueCreate(2, sizeof(piece_t));
        s_wdone = xSemaphoreCreateBinary();
        s_wbegun = xSemaphoreCreateBinary();
        if (!s_full || !s_free || !s_wdone || !s_wbegun) why = "no memory";
    }
    if (!why) {
        s_wsize = size;
        s_wwant = want;
        s_wfail = false;
        s_wwhy = NULL;
        s_twrite = s_terase = 0;
        s_wver[0] = s_wlabel[0] = 0;
        writer = xTaskCreatePinnedToCore(write_task, "ota_write", 6144, NULL, 4, NULL, 1) == pdPASS;   // internal stack: every flash call, and the image check at the end
        if (!writer) why = NO_ROOM;
        else {
            xSemaphoreTake(s_wbegun, portMAX_DELAY);   // the slot is open (or why not)
            why = s_wwhy;
        }
    }
    if (writer) {
        if (!why) {
            ESP_LOGI(TAG, "fetching %ld bytes into %s, %d KB pieces%s", size, s_wlabel, chunk / 1024, buf2 ? ", overlapped" : "");
            esp_wifi_set_ps(WIFI_PS_NONE);   // full speed while it comes in
            piece_t pc = { buf, 0 };
            xQueueSend(s_free, &pc, 0);
            if (buf2) { pc.p = buf2; xQueueSend(s_free, &pc, 0); }
            char path[64];
            for (long off = 0; off < size && !why; ) {
                xQueueReceive(s_free, &pc, portMAX_DELAY);   // a buffer the writer is done with
                if (s_wfail) { xQueueSend(s_free, &pc, 0); why = "write failed"; break; }
                int len = size - off < chunk ? (int)(size - off) : chunk, n = -1;
                snprintf(path, sizeof(path), "/ota/image?off=%ld&len=%d", off, len);
                int64_t tn = esp_timer_get_time();
                for (int tries = 0; tries < 3 && n != len; tries++) n = watch_request(path, false, pc.p, len + 1, 20000);
                int64_t dt = esp_timer_get_time() - tn;
                t_net += dt;
                if (dt > t_max) t_max = dt;
                if (n != len) { xQueueSend(s_free, &pc, 0); why = "transfer failed"; break; }
                pc.n = n;
                xQueueSend(s_full, &pc, portMAX_DELAY);
                pieces++;
                off += n;
            }
            esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
        }
        if (why) s_wwhy = why;   // the writer abandons the slot
        piece_t end = { NULL, 0 };
        xQueueSend(s_full, &end, portMAX_DELAY);   // the writer finishes what it has, checks, switches
        xSemaphoreTake(s_wdone, portMAX_DELAY);
        why = s_wwhy;
    }
    if (s_full) { vQueueDelete(s_full); s_full = NULL; }
    if (s_free) { vQueueDelete(s_free); s_free = NULL; }
    if (s_wdone) { vSemaphoreDelete(s_wdone); s_wdone = NULL; }
    if (s_wbegun) { vSemaphoreDelete(s_wbegun); s_wbegun = NULL; }
    free(buf2);
    free(buf);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (why) {
        if (!strcmp(why, NO_ROOM)) {   // tight internal RAM for a moment: try again at a later check-in
            ESP_LOGW(TAG, "%s: trying again in %d s", why, OTA_RETRY_MS / 1000);
            s_retry_at = esp_timer_get_time() / 1000 + OTA_RETRY_MS;
            s_offer[0] = 0;
        } else {
            snprintf(s_failed, sizeof(s_failed), "%s", s_offer);   // never again on its own: restage it
            report("failed", why, ms);
            ota_poll();
        }
        s_pulling = false;
        vTaskDeleteWithCaps(NULL);
        return;
    }
    ESP_LOGI(TAG, "%s: %ld bytes in %d ms (%d KB/s); restarting into it", s_wlabel, size, ms,
             ms ? (int)(size / ms * 1000 / 1024) : 0);
    char kbs[200];
    snprintf(kbs, sizeof(kbs), "%.32s, %d KB/s, into %.16s, e%d f%d w%d ms, %d pieces, slowest %d ms", s_wver,
             ms ? (int)(size / ms * 1000 / 1024) : 0, s_wlabel,
             (int)(s_terase / 1000), (int)(t_net / 1000), (int)(s_twrite / 1000), pieces, (int)(t_max / 1000));
    report("got", kbs, ms);
    ota_poll();   // the report goes now: the restart comes next (main's loop, or the writer after 15 s)
    s_restart = true;
    vTaskDeleteWithCaps(NULL);
}

bool ota_pulling(void) { return s_pulling; }

void ota_offer(long size, const char *sha)
{
    // no flash or NVS access here: this runs in mac_status's task, whose stack is in PSRAM
    if (!sha) { s_failed[0] = 0; return; }   // no offer: the bridge has the failure; a restage may try again
    if (s_pulling || !sha || strlen(sha) != 64 || talk_busy() || live_busy() || sync_away() || !strcmp(s_last, sha) || !strcmp(s_failed, sha)) return;
    if (!strcmp(s_offer, sha) && s_offer_size == -1) return;   // refused this one already
    if (esp_timer_get_time() / 1000 < s_retry_at) return;   // no room for the tasks a moment ago
    snprintf(s_offer, sizeof(s_offer), "%s", sha);
    power_status_t p = power_read();
    // (resting on battery is fine: main keeps Wi-Fi up while ota_pulling(), 19 Dec)
    if (p.ok && !p.usb && p.percent >= 0 && p.percent < OTA_MIN_BATTERY) {
        s_offer_size = -1;
        report("refused", "battery low: plug in first", 0);
        return;
    }
    s_offer_size = size;
    s_pulling = true;
    if (xTaskCreatePinnedToCoreWithCaps(pull_task, "ota_pull", 6144, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) {   // HTTP only: PSRAM
        s_pulling = false;   // not a failure of the build (19 Dec 1:13 PM: the pill fix never came): again later
        ESP_LOGW(TAG, "%s: trying again in %d s", NO_ROOM, OTA_RETRY_MS / 1000);
        s_retry_at = esp_timer_get_time() / 1000 + OTA_RETRY_MS;
        s_offer[0] = 0;
    }
}

void ota_poll(void)
{
    if (!s_report_due) return;
    char r[sizeof(s_report)], out[64];
    taskENTER_CRITICAL(&s_mux);
    memcpy(r, s_report, sizeof(r));
    int seq = s_report_seq;
    taskEXIT_CRITICAL(&s_mux);
    if (watch_post("/ota/report", r, out, sizeof(out), 5000) < 0) return;
    taskENTER_CRITICAL(&s_mux);
    if (seq == s_report_seq) s_report_due = false;   // a newer report waits for the next check-in
    taskEXIT_CRITICAL(&s_mux);
}

// mac_status: don't ask the bridge to hold the check-in while a new build settles, so its
// "good" goes out within a check-in or two, not after a 50 s hold (19 Dec: 147 s to good)
bool ota_settling(void) { return s_settling || s_report_due; }

esp_err_t ota_get_handler(httpd_req_t *req)
{
    if (!sync_authorized_signed_only(req)) return ESP_OK;   // no token-only path
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_app_desc_t *d = esp_app_get_description();
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    if (run) esp_ota_get_state_partition(run, &st);
    const char *state = st == ESP_OTA_IMG_PENDING_VERIFY ? "checking" :
                        st == ESP_OTA_IMG_VALID ? "good" : "usb";   // USB-flashed builds carry no state
    char elf[65];
    for (int i = 0; i < 32; i++) sprintf(elf + 2 * i, "%02x", d->app_elf_sha256[i]);
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
    char r[320];
    snprintf(r, sizeof(r),
             "{\"slot\":\"%s\",\"state\":\"%s\",\"version\":\"%.32s\",\"elf_sha256\":\"%s\","
             "\"spare\":%s,\"rolled_back_from\":%s%s%s,\"up_s\":%lld}",
             run ? run->label : "?", state, d->version, elf,
             esp_ota_get_next_update_partition(NULL) ? "true" : "false",
             bad ? "\"" : "", bad ? bad->label : "null", bad ? "\"" : "",
             (long long)(esp_timer_get_time() / 1000000));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, r);
}
