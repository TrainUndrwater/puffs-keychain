// Flashing over Wi-Fi (19 Dec). See ota.h and docs/OTA.md.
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
#include "bigbuf.h"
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
#include "app.h"
#include "audio.h"        // audio_note_active
#include "camplay.h"
#include "cam_alert.h"
#include "nav.h"          // nav_app_name
#include "sprites.h"      // sprites_release_frames_for (SPR_LEND_OTA)
#include "arena.h"   // arena_lend: the face's frame blocks lent while an app covers home (logged)
#include "bsp/esp-bsp.h"  // bsp_display_lock: the lend's holders are kept under it
#include "ota_retry_logic.h"
#include "ota_guard_logic.h"
#include "ota_inuse_logic.h"
#include "ota_space_logic.h"
#include "esp_attr.h"      // RTC_NOINIT_ATTR: the build to take after a restart for room
#include "mem_rescue.h"   // mem_rescue_give: the last-resort block, before the download's pieces
#include "ui_frost.h"     // ui_frost_drop_copies: the bar's glass copy
#include "ui_status.h"    // ui_status_updating: "Updating" in the pill while it fetches

static const char *TAG = "ota";

#define OTA_GOOD_AFTER_S   60     // up this long, with Wi-Fi, before a new build counts as good
#define OTA_MIN_BATTERY    30     // on battery alone, refuse below this percent

static esp_timer_handle_t s_check;
static void report(const char *state, const char *why, int ms);
#define OTA_CHUNK (256 * 1024)   // the bridge's most per piece (puffs_ota_relay.CHUNK_MAX)
#define OTA_CHUNK_SMALL OTA_PIECE_MIN   // the smallest piece (ota_space_logic.h: 256 KB down to 4 KB)

static volatile bool s_pulling;
static volatile bool s_settling;    // a new build not yet marked good (and its report not sent)
static char s_report[400];          // the next report for the bridge (s_report_due), under s_mux
static volatile bool s_report_due;
static volatile int s_report_seq;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_last[65];             // NVS ota_last, read at boot (NVS can't be read from a PSRAM stack)
// No room in internal RAM for the fetch's two tasks (19 Dec, "no room for the task": the
// critical pill fix never came) isn't the build's fault: the offer is taken again a little later
#define NO_ROOM "no room for the task"
#define OTA_RETRY_MS 20000
static int64_t s_retry_at;         // ms since boot: not before this after a NO_ROOM
static char s_failed[65];           // a build that failed here: not fetched again while still offered
static char s_offer[65];            // the sha256 being fetched now
static long s_offer_size;
static volatile bool s_push;        // this install: the owner said push (tools/puffs_ota.py --now), or taken after a restart
// No piece even after the room was made (27 Dec, ota_space_logic.h): one restart, this flag kept over it (RTC memory
// survives a software restart; no NVS from the fetch's PSRAM stack), and the offer taken right after boot
typedef struct { uint32_t magic; char sha[65]; } ota_take_t;
static RTC_NOINIT_ATTR ota_take_t s_take;
static char s_take_after[65];       // the build restarted for (boot): taken as pushed, never restarted for again

static volatile bool s_restart;   // main's loop restarts after writing battery.log

// A camera alert showing, waiting for the screen or being fetched goes before an install (30 Dec: the download's
// 2 x 256 KB left 172 KB, no still and no clip). An offer isn't taken, a download stops and gives its buffers back, a
// restart waits; the bridge keeps offering the build (nothing is reported), so it starts again once the alert is gone
#define CAM_FIRST "a camera alert goes first"
static bool cam_first(void) { return watch_cam_fetching() || cam_alert_waiting() || cam_alert_showing(); }
static volatile bool s_room_held;   // the download's buffers (or the face's lent blocks) are held
void ota_room_wait(void)
{
    for (int i = 0; i < 100 && s_room_held; i++) vTaskDelay(pdMS_TO_TICKS(50));
}

bool ota_restart_wanted(void) { return s_restart && !cam_first(); }

// What GET /api/ota says of this start, kept at boot: IDF maps flash to read it, and doing that on the web server's stack
// (in PSRAM) stops the chip (30 Dec, 27 Dec; tests/host/test_flash_map.py)
static const char *volatile s_state = "usb";   // USB-flashed builds carry no state
static char s_bad_slot[17];
static void check_healthy(void *arg)
{
    (void)arg;
    if (!sync_connected()) {   // try again in 30 s; a restart before then rolls back
        // no Wi-Fi for 10 minutes: give the build back (ota_guard_logic.h), never through a call, recording or clip
        int64_t now = esp_timer_get_time() / 1000;
        if (ota_guard_restart(now, 0, s_settling, false, live_busy() || talk_busy() || camplay_busy())) {
            use_log("ota: new build had no Wi-Fi for %d min, restarting: the build before it comes back",
                    (int)(now / 60000));
            s_restart = true;   // main's loop restarts; the bootloader rolls the unmarked build back
            return;
        }
        esp_timer_start_once(s_check, 30 * 1000000LL);
        return;
    }
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        ESP_LOGI(TAG, "new build marked good");
        s_state = "good";
        report("good", "", 0);   // tools/puffs_ota.py waits for this
        s_settling = false;      // the report is due now: ota_settling() stays true until it's sent
    }
}

void ota_boot_check(void)
{
    if (s_take.magic == OTA_TAKE_MAGIC) {   // restarted for room: this build is taken at the first check-in
        s_take.sha[64] = 0;
        snprintf(s_take_after, sizeof(s_take_after), "%s", s_take.sha);
        use_log("ota: restarted for room, taking %.12s at the first check-in", s_take_after);
    }
    s_take.magic = 0;   // once
    nvs_handle_t n;   // app_main: an internal stack, so NVS is fine here
    size_t len = sizeof(s_last);
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_str(n, "ota_last", s_last, &len); nvs_close(n); }
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_app_desc_t *d = esp_app_get_description();
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
    if (bad) snprintf(s_bad_slot, sizeof(s_bad_slot), "%s", bad->label);
    if (bad) use_log("ota: a build in %s didn't stay up and was rolled back", bad->label);
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_VALID) s_state = "good";
    if (st == ESP_OTA_IMG_PENDING_VERIFY) {
        s_state = "checking";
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

static void report_code(const char *state, const char *why, int ms, int code)   // code: an HTTP-style status, 0 none
{
    const esp_app_desc_t *d = esp_app_get_description();
    char elf[65], r[sizeof(s_report)];
    for (int i = 0; i < 32; i++) sprintf(elf + 2 * i, "%02x", d->app_elf_sha256[i]);
    snprintf(r, sizeof(r), "{\"state\":\"%s\",\"why\":\"%.96s\",\"ms\":%d,\"code\":%d,\"version\":\"%.32s\",\"sha\":\"%.64s\",\"elf\":\"%s\"}",
             state, why ? why : "", ms, code, d->version, s_offer, elf);
    taskENTER_CRITICAL(&s_mux);
    memcpy(s_report, r, sizeof(r));
    s_report_seq++;
    s_report_due = true;
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s%s%s", state, why && *why ? ": " : "", why ? why : "");
    use_log("ota: %s%s%s", state, why && *why ? ", " : "", why ? why : "");
}
static void report(const char *state, const char *why, int ms) { report_code(state, why, ms, 0); }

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
    // power-on chimes); if it doesn't within 15 s, restart from here (an internal stack). A camera alert's time doesn't
    // count, 10 minutes at most (main's loop stuck with one up)
    for (int i = 0, all = 0; i < 150 && all < 6000; all++) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (!cam_first()) i++;
    }
    storage_drain(2000);
    esp_restart();
}

static void *piece_get(size_t n) { return bigbuf_get(n, false); }   // a free frame block first, else PSRAM
// From free PSRAM only, a spare left (28 Dec): a frame block the face holds is never taken, and never a failed ask
#define OTA_ROOM_SPARE (256 * 1024)   // what's left for Music's covers, a clip's still, the face's read-ahead
static void *room_get(size_t n) { return bigbuf_get_if_room(n, OTA_ROOM_SPARE); }
static void take_bufs(char **buf, char **buf2, int *chunk)
{
    // two 256 KB pieces, else the biggest that fit, down to one of 4 KB (27 Dec: "no memory" at 128 KB, ota_space_logic.h)
    *chunk = ota_take_pieces(piece_get, bigbuf_drop, buf, buf2);
}

// An install taken (27 Dec, ota_space_logic.h): the room first, before any piece is asked for. What's open closes (main's
// loop, nav_close_extras: never in a call or a talk), the bar's glass copy, Alerts' picture, the call's kept buffers,
// the last-resort block (not taken again while the install runs) and the pool's spares go; the face's frames and
// read-ahead are borrow_frames' (below)
static volatile int s_close;        // 1: main's loop should close the open app (resting), 3: (an install taken); 0 closed; 2 it didn't
static void make_room(void)
{
    unsigned l0 = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
    const char *app = nav_app_name();
    if (app) {
        s_close = 3;
        for (int i = 0; i < OTA_REST_CLOSE_MS / 100 && s_close == 3; i++) vTaskDelay(pdMS_TO_TICKS(100));
        if (s_close != 0) use_log("ota: %s not closed (%s)", app, s_close == 2 ? "in use" : "no answer");
        s_close = 0;
    }
    if (bsp_display_lock(2000) == ESP_OK) {
        ui_frost_drop_copies();
        bsp_display_unlock();
    }
    watch_warm_free();
    bool call = live_keep_free();
    mem_rescue_give();
    bigbuf_trim_all();
    use_log("ota: room made first%s%s, PSRAM largest %u -> %u KB", app ? ", closed " : "", app ? app : "",
            l0, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    if (call) ESP_LOGI(TAG, "the call's kept buffers went too");
}

// No memory while resting (26 Dec, night: Music left open, docked in the Z's, PSRAM's largest block 108 KB): main's
// loop closes the open app as a pull down would (nav_close_extras: the panel's own close, Music's music_hidden; no
// speaker, volume or playback call), the room comes back, and it's tried once more. Never in use (ota_retry_logic.h).
static char s_mem_tried[65];        // the build already given its one retry
bool ota_take_close(void) { return s_close == 1 || s_close == 3; }
bool ota_close_any(void) { return s_close == 3; }
void ota_close_done(bool closed) { s_close = closed ? 0 : 2; }
static unsigned psram_blk_kb(void) { return (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024); }
static bool rest_close_for_room(void)
{
    const char *app = nav_app_name();
    if (!ota_mem_retry_ok(app_screen_awake(), app_idle_ms(), !app_on_battery(), app != NULL, talk_busy(), live_busy(),
                          camplay_busy() || cam_alert_showing(), audio_note_active(), !strcmp(s_mem_tried, s_offer)))
        return false;
    snprintf(s_mem_tried, sizeof(s_mem_tried), "%s", s_offer);
    use_log("ota: no memory while resting, closing %s and trying once more", app);
    s_close = 1;
    for (int i = 0; i < OTA_REST_CLOSE_MS / 100 && s_close == 1; i++) vTaskDelay(pdMS_TO_TICKS(100));
    if (s_close != 0) {   // woken meanwhile (it stays open), or main's loop never came round
        use_log("ota: %s not closed (%s), giving up", app, s_close == 2 ? "in use again" : "no answer");
        s_close = 0;
        return false;
    }
    for (int i = 0; i < OTA_REST_SETTLE_MS / 100 && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < OTA_CHUNK_SMALL + 1; i++) vTaskDelay(pdMS_TO_TICKS(100));
    return true;
}

// The face's frame blocks, borrowed while resting (26 Dec, night: in the Z's the face held both, PSRAM's largest 74 KB,
// "no memory"). The face task lets them go (sprites.c), so this waits up to ~1 s for them; the Z's, the dot or black
// stay as they are (a full black cover over the face). Given back when the pull ends, whatever the end.
static bool borrow_frames(bool all)   // all: an install taken has all of the room (27 Dec), the face too
{
    if (!ota_borrow_frames_ok(app_screen_awake(), app_idle_ms(), bigbuf_fixed_free()) && !(all && bigbuf_fixed_free() < 2))
        return false;
    if (bsp_display_lock(2000) != ESP_OK) return false;   // the holders' bits are kept under the display lock
    arena_lend(SPR_LEND_OTA, true);
    bsp_display_unlock();
    sprites_poke();   // the light dot polls slowly
    for (int i = 0; i < 20 && bigbuf_fixed_free() < 2; i++) vTaskDelay(pdMS_TO_TICKS(50));
    use_log("ota: borrowed the face's frames (free %d)", bigbuf_fixed_free());
    return true;
}
static void give_frames_back(bool borrowed)
{
    if (!borrowed) return;
    if (bsp_display_lock(-1) == ESP_OK) {   // never skipped: the face would stay away
        arena_lend(SPR_LEND_OTA, false);
        bsp_display_unlock();
    }
    sprites_poke();
    use_log("ota: frames given back");
}

// The face held on the frame it shows, its other block lent (28 Dec, sprites_lend_one as a camera still has it): home
// keeps a still face, never an empty one, when free PSRAM has no room for both pieces. Not while a camera still holds it
static bool s_still_all;   // pull_task's: borrowing allowed (an install taken with all of the room)
static bool hold_still(void)
{
    if (sprites_one_state() == 1) return false;   // lent already (a camera alert's still): not ours to give back
    if (bsp_display_lock(2000) != ESP_OK) return false;
    bool asked = arena_lend_one(true, (size_t)OTA_PIECE_BIG + 1);
    bsp_display_unlock();
    if (!asked) return false;
    sprites_poke();   // the light dot polls slowly
    for (int i = 0; i < 20 && sprites_one_state() == 0; i++) vTaskDelay(pdMS_TO_TICKS(50));
    if (sprites_one_state() == 1) return true;
    arena_lend_one(false, 0);   // no answer in ~1 s (or it said no): the ask taken back, the face moves on
    return false;
}
static void *still_get(size_t n) { return bigbuf_get_if_room(n, 0); }   // the lent frame block (a free one first)
static bool borrow_all(void) { return borrow_frames(s_still_all); }
static void make_room_if_all(void) { if (s_still_all) make_room(); }

// The fetch: HTTP only, no flash, so its stack is in PSRAM (19 Dec: "no room for the task")
static void pull_task(void *arg)
{
    (void)arg;
    uint8_t want[32];
    long size = s_offer_size;
    int chunk;
    char *buf, *buf2;
    bool all = ota_take_room_all(s_push, app_screen_awake(), app_idle_ms());
    // 28 Dec: free PSRAM first (the face keeps moving); the room made (all) and tried again; else the face holds a
    // still and lends one block; else smaller pieces; the face's frames borrowed only as the last resort
    s_still_all = all;
    const ota_face_ops_t ops = { room_get, make_room_if_all, hold_still, still_get, borrow_all, piece_get, bigbuf_drop };
    int path;
    bool lent, borrowed;
    s_room_held = true;
    ui_status_updating(true);   // "Updating" in the status pill while it comes in
    chunk = ota_face_take(&ops, &buf, &buf2, &path, &lent, &borrowed);
    use_log("ota: buffers from %s, %s (%d x %d KB)", path == OTA_FACE_BORROWED ? "the face's frames" : path == OTA_FACE_STILL ?
            "a lent frame block" : "free memory", ota_face_path_name(path), buf2 ? 2 : buf ? 1 : 0, chunk / 1024);
    if (!buf && rest_close_for_room()) {   // once: the open app closed, the room back
        unsigned blk = psram_blk_kb();
        take_bufs(&buf, &buf2, &chunk);
        use_log("ota: app closed, PSRAM largest %u KB: %s", blk, buf ? "trying again" : "still no memory");
    }
    // the last step: one restart, the offer taken right after boot (the bridge keeps offering it: not a failure)
    bool cam = cam_first();   // one came while the room was made
    bool restart_room = !buf && !cam && ota_restart_for_room(false, !strcmp(s_take_after, s_offer),
                                                     live_busy() || talk_busy() || audio_note_active());
    use_log("ota: fetching, PSRAM %u KB free, largest %u, with its %d x %d KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), buf2 ? 2 : buf ? 1 : 0, chunk / 1024);
    const char *why = NULL;
    int64_t t0 = esp_timer_get_time(), t_net = 0, t_max = 0;
    int pieces = 0;
    bool writer = false;
    if (!hex32(s_offer, want)) why = "bad sha";
    else if (cam) why = CAM_FIRST;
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
                if (cam_first()) { xQueueSend(s_free, &pc, 0); why = CAM_FIRST; break; }
                int len = size - off < chunk ? (int)(size - off) : chunk, n = -1;
                snprintf(path, sizeof(path), "/ota/image?off=%ld&len=%d", off, len);
                int64_t tn = esp_timer_get_time();
                for (int tries = 0; tries < 3 && n != len && !(tries && cam_first()); tries++) n = watch_request(path, false, pc.p, len + 1, 20000);
                int64_t dt = esp_timer_get_time() - tn;
                t_net += dt;
                if (dt > t_max) t_max = dt;
                if (n != len) { xQueueSend(s_free, &pc, 0); why = cam_first() ? CAM_FIRST : "transfer failed"; break; }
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
    bigbuf_drop(buf2);   // a frame block back to its slot, a heap one freed
    bigbuf_drop(buf);
    if (lent) arena_lend_one(false, 0);   // the face takes its block back and moves again
    give_frames_back(borrowed);   // every end: got, failed, no room, a transfer cut off
    s_room_held = false;
    ui_status_updating(false);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (why && restart_room) {
        snprintf(s_take.sha, sizeof(s_take.sha), "%s", s_offer);
        s_take.magic = OTA_TAKE_MAGIC;
        use_log("ota: no memory even for a %d KB piece (PSRAM largest %u KB): restarting once to take it", OTA_PIECE_MIN / 1024,
                psram_blk_kb());
        report("retrying", "no memory: restarting once, taken right after boot", ms);
        ota_poll();
        s_restart = true;   // main's loop writes battery.log and restarts (s_pulling stays: nothing else starts)
        vTaskDeleteWithCaps(NULL);
        return;
    }
    if (why) {
        if (!strcmp(why, NO_ROOM)) {   // tight internal RAM for a moment: try again at a later check-in
            ESP_LOGW(TAG, "%s: trying again in %d s", why, OTA_RETRY_MS / 1000);
            s_retry_at = esp_timer_get_time() / 1000 + OTA_RETRY_MS;
            s_offer[0] = 0;
        } else if (!strcmp(why, CAM_FIRST)) {   // not a failure: no report, so the bridge offers it again
            use_log("ota: stopped after %d pieces, %s: again once it's gone", pieces, why);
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

void ota_offer(long size, const char *sha, bool now)
{
    // no flash or NVS access here: this runs in mac_status's task, whose stack is in PSRAM
    if (!sha) { s_failed[0] = 0; return; }   // no offer: the bridge has the failure; a restage may try again
    if (s_pulling || !sha || strlen(sha) != 64 || sync_away() || !strcmp(s_last, sha) || !strcmp(s_failed, sha)) return;
    if (!strcmp(s_offer, sha) && s_offer_size == -1) return;   // refused this one already
    if (esp_timer_get_time() / 1000 < s_retry_at) return;   // no room for the tasks a moment ago
    static bool waits;   // said once per wait
    if (cam_first()) {   // offered again at the next check-in
        if (!waits) use_log("ota: a build waits, %s", CAM_FIRST);
        waits = true;
        return;
    }
    waits = false;
    snprintf(s_offer, sizeof(s_offer), "%s", sha);
    power_status_t p = power_read();
    // (resting on battery is fine: main keeps Wi-Fi up while ota_pulling(), 19 Dec)
    if (p.ok && !p.usb && p.percent >= 0 && p.percent < OTA_MIN_BATTERY) {
        s_offer_size = -1;
        report("refused", "battery low: plug in first", 0);
        return;
    }
    // In use (26 Dec): turned down with the reason; the bridge offers a build once, so the tool stops and says why
    // Pushed (the owner said push, 27 Dec): taken though touched a moment ago (what's open closes for it); never in a
    // call, a recording or a clip. A build restarted for (s_take_after) is taken the same way
    const char *app = nav_app_name();
    bool push = now || !strcmp(sha, s_take_after);
    char busy[48];
    if (ota_refuse(busy, sizeof(busy), push, app_idle_ms(), app_screen_awake(), app && !strcmp(app, "Music"), live_busy(),
                   talk_busy(), camplay_busy(), audio_note_active())) {
        report_code("refused", busy, 0, OTA_INUSE_CODE);
        s_offer[0] = 0;   // not s_offer_size = -1: the same build, staged again later, is taken
        return;
    }
    s_offer_size = size;
    s_push = push;
    if (push) use_log("ota: %s, taken at once", now ? "the owner said push" : "restarted for room");
    s_pulling = true;
    if (xTaskCreatePinnedToCoreWithCaps(pull_task, "ota_pull", 6144, NULL, 4, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) {   // HTTP only: PSRAM
        s_pulling = false;   // not a failure of the build (19 Dec: the pill fix never came): again later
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
    char elf[65];
    for (int i = 0; i < 32; i++) sprintf(elf + 2 * i, "%02x", d->app_elf_sha256[i]);
    const char *bad = s_bad_slot;
    char r[320];
    snprintf(r, sizeof(r),
             "{\"slot\":\"%s\",\"state\":\"%s\",\"version\":\"%.32s\",\"elf_sha256\":\"%s\","
             "\"spare\":%s,\"rolled_back_from\":%s%s%s,\"up_s\":%lld}",
             run ? run->label : "?", s_state, d->version, elf,
             esp_ota_get_next_update_partition(NULL) ? "true" : "false",
             *bad ? "\"" : "", *bad ? bad : "null", *bad ? "\"" : "",
             (long long)(esp_timer_get_time() / 1000000));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, r);
}
