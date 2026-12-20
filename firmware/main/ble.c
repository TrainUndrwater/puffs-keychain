// Bluetooth LE nudges from the Mac (owner, 19 Dec 11:30 AM; docs/BLE.md). The keychain is a
// NimBLE peripheral with one write-only characteristic; PuffsBar on the Mac is the central and
// writes signed 20-byte nudges (ble_logic.h). Nothing else crosses Bluetooth: what a nudge is
// about is fetched over Wi-Fi with the usual signed, sealed requests.
#include "ble.h"

#if !PUFFS_BLE_ON

void ble_run(bool want) { (void)want; }
bool ble_mac_linked(void) { return false; }
bool ble_take_nudge(int *kind, bool *merged) { (void)kind; (void)merged; return false; }
const char *ble_state_name(void) { return "off"; }

#else

#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "mbedtls/md.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "ble_logic.h"
#include "storage.h"
#include "use_log.h"
#include "esp_heap_caps.h"
#include "sync.h"

static const char *TAG = "ble";

// a4fc14b0-e5c5-4d37-8030-ec4826fd6a6b (service), 913802d7-c8a7-4043-86cf-a67aa8028f54 (nudge):
// the same strings as mac/PuffsBar/Sources/PuffsBar/KeychainLink.swift. Bytes are little-endian.
static const ble_uuid128_t SVC_UUID = BLE_UUID128_INIT(0x6b, 0x6a, 0xfd, 0x26, 0x48, 0xec, 0x30, 0x80,
                                                       0x37, 0x4d, 0xc5, 0xe5, 0xb0, 0x14, 0xfc, 0xa4);
static const ble_uuid128_t NUDGE_UUID = BLE_UUID128_INIT(0x54, 0x8f, 0x02, 0xa8, 0x7a, 0xa6, 0xcf, 0x86,
                                                         0x43, 0x40, 0xa7, 0xc8, 0xd7, 0x02, 0x38, 0x91);

#define FAST_ADV_MS   1022      // Apple's suggested interval after a start or a drop (units below)
#define SLOW_ADV_MS   2045      // after FAST_FOR_MS with nobody connecting
#define FAST_FOR_MS   120000
#define OFF_AFTER_MS  10000     // not wanted this long (awake or on the charger): Bluetooth off, its memory back

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static ble_state_t s_st;
static volatile bool s_running, s_synced, s_connected, s_fast;
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile int64_t s_conn_at, s_adv_since;
static volatile int s_pending_kind;
static volatile bool s_pending_merged;
static uint8_t s_own_addr;
static uint8_t s_key[32];
static bool s_key_ok;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// One line to battery.log (via use_log, copied to the Mac) and events.log, with internal RAM now,
// its lowest since boot and largest block, and PSRAM free (KB): if the Bluetooth build ever runs
// out, the lines before the reset say where it stood (owner, 19 Dec 12:05 PM: "good logging").
// events.log only from the main loop: the NimBLE host task's 4 KB stack never writes the card
// (two stack-overflow panics on 17 Dec came from card writes in a small task).
static void note_in(const char *what, int code, bool card)
{
    unsigned f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024;
    unsigned lo = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024;
    unsigned blk = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024;
    unsigned ps = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024;
    use_log("bluetooth %s %d iram %u low %u blk %u psram %u", what, code, f, lo, blk, ps);
    if (card) storage_event("bluetooth %s %d: internal %u KB (low %u, block %u), PSRAM %u KB", what, code, f, lo, blk, ps);
}
#define note(w, c) note_in(w, c, true)          // main loop (start, stop)
#define note_gap(w, c) note_in(w, c, false)     // NimBLE host task (connect, drop)

static void make_key(void)
{
    if (s_key_ok) return;
    const char *home = sync_home_key();   // 64 hex characters, made from the sync token
    if (!home || !home[0]) return;
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    s_key_ok = mbedtls_md_hmac(md, (const uint8_t *)home, strlen(home), (const uint8_t *)BLE_KEY_LABEL,
                               strlen(BLE_KEY_LABEL), s_key) == 0;
}

static bool tag_ok(const uint8_t *f)
{
    if (!s_key_ok) return false;
    uint8_t mac[32];
    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), s_key, sizeof(s_key), f,
                        BLE_NUDGE_SIGNED, mac) != 0) return false;
    uint8_t diff = 0;   // constant time
    for (int i = 0; i < BLE_NUDGE_TAG; i++) diff |= mac[i] ^ f[BLE_NUDGE_SIGNED + i];
    return diff == 0;
}

static int nudge_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    if (OS_MBUF_PKTLEN(ctxt->om) != BLE_NUDGE_LEN) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint8_t f[BLE_NUDGE_LEN];
    uint16_t n = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, f, sizeof(f), &n) != 0 || n != BLE_NUDGE_LEN) return BLE_ATT_ERR_UNLIKELY;
    bool ok = tag_ok(f);
    time_t t = time(NULL);
    int kind = 0;
    taskENTER_CRITICAL(&s_mux);
    ble_verdict_t v = ble_nudge_accept(&s_st, f, n, ok, now_ms(), t > 1700000000 ? (int64_t)t : 0, &kind);
    if (v == BLE_WAKE || (v == BLE_MERGED && !s_pending_kind)) {
        s_pending_kind = kind;
        s_pending_merged = v == BLE_MERGED;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (v == BLE_BAD) ESP_LOGW(TAG, "nudge refused (bad signature or format)");
    return v == BLE_BAD ? BLE_ATT_ERR_UNLIKELY : 0;
}

static const struct ble_gatt_svc_def SVCS[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SVC_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = &NUDGE_UUID.u, .access_cb = nudge_access, .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP },
            { 0 },
        },
    },
    { 0 },
};

static int gap_event(struct ble_gap_event *ev, void *arg);

static void advertise(bool fast)
{
    struct ble_hs_adv_fields f = { 0 };
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids128 = (ble_uuid128_t *)&SVC_UUID;
    f.num_uuids128 = 1;
    f.uuids128_is_complete = 1;
    if (ble_gap_adv_set_fields(&f) != 0) return;
    struct ble_hs_adv_fields rsp = { 0 };
    rsp.name = (uint8_t *)"Puffs";
    rsp.name_len = 5;
    rsp.name_is_complete = 1;
    ble_gap_adv_rsp_set_fields(&rsp);
    struct ble_gap_adv_params p = { 0 };
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    p.itvl_min = p.itvl_max = BLE_GAP_ADV_ITVL_MS(fast ? FAST_ADV_MS : SLOW_ADV_MS);
    if (ble_gap_adv_start(s_own_addr, NULL, BLE_HS_FOREVER, &p, gap_event, NULL) == 0) {
        s_fast = fast;
        if (fast) s_adv_since = now_ms();
    }
}

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status == 0) {
            taskENTER_CRITICAL(&s_mux);
            ble_new_link(&s_st);
            s_conn = ev->connect.conn_handle;
            s_conn_at = now_ms();
            s_connected = true;
            taskEXIT_CRITICAL(&s_mux);
            // Ask for a slow, cheap link inside Apple's rules: 480-500 ms, 2 skipped, 6 s timeout
            // (a nudge waits at most about 1.5 s; Accessory Design Guidelines, connection parameters)
            struct ble_gap_upd_params u = {
                .itvl_min = BLE_GAP_CONN_ITVL_MS(480), .itvl_max = BLE_GAP_CONN_ITVL_MS(500),
                .latency = 2, .supervision_timeout = 600,   // units of 10 ms
            };
            ble_gap_update_params(ev->connect.conn_handle, &u);
            note_gap("connected", 0);
        } else {
            note_gap("connect failed", ev->connect.status);
            advertise(true);
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        note_gap("disconnected", ev->disconnect.reason);   // 0x213 = the Mac ended it, 0x208 = out of range (timeout)
        taskENTER_CRITICAL(&s_mux);
        s_connected = false;
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        ble_new_link(&s_st);
        taskEXIT_CRITICAL(&s_mux);
        advertise(true);
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (!s_connected) advertise(true);
        return 0;
    default:
        return 0;
    }
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0 || ble_hs_id_infer_auto(0, &s_own_addr) != 0) {
        ESP_LOGE(TAG, "no Bluetooth address");
        return;
    }
    s_synced = true;
    advertise(true);
}

static void on_reset(int reason) { s_synced = false; ESP_LOGW(TAG, "host reset (%d)", reason); }

static void host_task(void *arg)
{
    nimble_port_run();   // returns after nimble_port_stop()
    nimble_port_freertos_deinit();
}

static void start(void)
{
    make_key();
    if (!s_key_ok) {   // no real sync token: nothing could be checked, so don't listen at all
        ESP_LOGW(TAG, "no home key: Bluetooth stays off");
        return;
    }
    note("starting", 0);   // the RAM just before the controller takes its buffers
    esp_err_t e = nimble_port_init();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed");
        note("start failed", e);
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("Puffs");
    if (ble_gatts_count_cfg(SVCS) != 0 || ble_gatts_add_svcs(SVCS) != 0) {
        ESP_LOGE(TAG, "GATT setup failed");
        note("GATT setup failed", 0);
        nimble_port_deinit();
        return;
    }
    nimble_port_freertos_init(host_task);
    s_running = true;
    note("on", 0);   // minus "starting" = what Bluetooth took
}

static void stop(void)
{
    if (!s_running) return;
    if (nimble_port_stop() == 0) nimble_port_deinit();   // the controller's memory comes back too
    s_running = s_synced = s_connected = false;
    s_conn = BLE_HS_CONN_HANDLE_NONE;
    taskENTER_CRITICAL(&s_mux);
    ble_new_link(&s_st);
    s_pending_kind = 0;
    taskEXIT_CRITICAL(&s_mux);
    note("off", 0);
}

void ble_run(bool want)
{
    static int64_t unwanted_since;
    if (want) {
        unwanted_since = 0;
        if (!s_running) start();
    } else {
        if (!unwanted_since) unwanted_since = now_ms();
        if (s_running && now_ms() - unwanted_since >= OFF_AFTER_MS) stop();
    }
    if (!s_running || !s_synced) return;
    if (s_connected) {
        bool stranger;
        taskENTER_CRITICAL(&s_mux);
        stranger = !s_st.last_hello_ms && now_ms() - s_conn_at > BLE_STRANGER_MS;
        taskEXIT_CRITICAL(&s_mux);
        if (stranger) {   // never signed in: let the Mac have the one connection
            ESP_LOGW(TAG, "dropping a connection that sent no signed hello");
            ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
        }
    } else if (s_fast && now_ms() - s_adv_since > FAST_FOR_MS) {
        ble_gap_adv_stop();
        advertise(false);
    }
}

bool ble_mac_linked(void)
{
    if (!s_running) return false;
    taskENTER_CRITICAL(&s_mux);
    bool l = ble_linked(&s_st, s_connected, now_ms());
    taskEXIT_CRITICAL(&s_mux);
    return l;
}

bool ble_take_nudge(int *kind, bool *merged)
{
    taskENTER_CRITICAL(&s_mux);
    int k = s_pending_kind;
    bool m = s_pending_merged;
    s_pending_kind = 0;
    taskEXIT_CRITICAL(&s_mux);
    if (kind) *kind = k;
    if (merged) *merged = m;
    return k != 0;
}

const char *ble_state_name(void)
{
    if (!s_running) return "off";
    if (!s_connected) return "advertising";
    return ble_mac_linked() ? "linked" : "connected";
}

#endif
