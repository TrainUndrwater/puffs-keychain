// sync.c: Wi-Fi + a tiny HTTP API that the Mac companion uses to collect recordings.
// (the header, sync.h, describes how it is used)
#include "sonos_test.h"
#include "ota.h"
#include "sync.h"
#include "live_kit.h"
#include "nav.h"
#include "owner_guard.h"
#include "pwrsleep.h"
#include "upload_guard_logic.h"   // face uploads give way to the owner (27 Dec)
#include "ui_status.h"
#include "wake.h"
#include "talk.h"
#include "src/core/lv_refr_private.h"   // lv_obj_redraw, for the screenshot in strips
#include "src/display/lv_display_private.h"
#include "src/draw/lv_draw_private.h"
#include "test.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include "esp_wifi.h"
#include "esp_sntp.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "fbtrace.h"
#include "perf.h"
#include "esp_crc.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "mdns.h"
#include "cJSON.h"
#include "app.h"
#include "bridge_addr_logic.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "lwip/acd.h"
#include "gallery.h"
#include "draw_logic.h"   // draw_read_chunk: a call's pace
#include "live.h"
#include "camplay.h"
#include "wifi_roam_logic.h"
#include "talk_hold_logic.h"
#include "sonos_find.h"   // sonos_find_busy: the after-stop look waits for a music search
#include "motion.h"   // motion_carried: a look while carried (27 Dec)
#include "audio.h"    // audio_note_active: no look while recording
#include "draw.h"   // draw_test_gif: the screenshot's drawing test
#include "cam_alert.h"
#include "vnotes.h"
#include "watch.h"   // watch_post_bin, watch_is_night: a screenshot sent to the bridge
#include "power.h"
#include "wallclock.h"
#include "storage.h"
#include "sprites.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include "esp_rtc_time.h"   // esp_rtc_get_time_us: since the last home join, through deep sleep
#include "esp_system.h"     // esp_reset_reason: a deep-sleep wake or not, for the boot join
#include "use_log.h"
#include "rest_level.h"
#include "first_room.h"
#include "ui_meas.h"   // ui_meas_busy: no Wi-Fi look over a slide
#include "esp_app_desc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_random.h"
#include "esp_crt_bundle.h"
#include "seal.h"
#include <time.h>
#include "bsp/esp-bsp.h"
#include "board.h"
#include "lvgl.h"
#include "voicechat_pal.h"
#include "voicechat.h"   // voicechat_pal_files_changed
#include <fcntl.h>
#include <unistd.h>

static const char *TAG = "sync";
static httpd_handle_t s_server;
static bool s_enabled, s_connected, s_inited;

// Two networks: home Wi-Fi and an optional away one (the phone hotspot).
// The last one that worked is tried first (kept across deep sleep); after
// NET_TRIES failed joins the other one is tried. While on the away network
// a quiet scan every few minutes moves back to home Wi-Fi when it's in range.
#define NET_TRIES 3
#define HOME_SCAN_US (3 * 60 * 1000000LL)
RTC_DATA_ATTR static int s_last_net;   // 0 = home, 1 = away
static int s_net, s_fails;
static esp_timer_handle_t s_home_scan;
// Home Wi-Fi: the strongest access point at the join, and a move when it stays weak (wifi_roam_logic.h)
RTC_DATA_ATTR static int8_t s_last_rssi;   // the last signal at home (0: unknown)
RTC_DATA_ATTR static uint8_t s_last_ch;    // its channel, while it was strong (0: none)
RTC_DATA_ATTR static uint8_t s_last_bssid[6];   // that access point itself: the fast join targets it (27 Dec)
static int s_full_fails;                   // all-channel joins that failed in a row (2: the plain join again)
static join_kind_t s_join = JOIN_PLAIN;
static roam_t s_roam;
static volatile bool s_roam_scanning, s_roam_bssid, s_roam_moving;
// AP letters (28 Dec): the same access point keeps its letter across restarts (RTC, sealed, and NVS "ap_letters"); one
// access point's addresses that differ only in the last byte share a letter (roam_ap_label). Never logged: letters and counts.
RTC_NOINIT_ATTR static roam_aps_t s_aps_keep;
static roam_aps_t s_aps;
static uint8_t s_ap_bssid[ROAM_AP_MAX][6];   // each letter's address last heard: a join targets that one
static volatile bool s_aps_dirty;            // a new letter or address: NVS at the next roam_tick (esp_timer task)
static inline int ap_n(void) { return s_aps.n; }
static char ap_label(const uint8_t bssid[6])
{
    int changed;
    char l = roam_ap_label(&s_aps, bssid, &changed);
    if (l != '?' && !roam_fast_targets(s_ap_bssid[l - 'A'])) memcpy(s_ap_bssid[l - 'A'], bssid, 6);   // the scans keep the loudest
    if (changed) {
        s_aps_keep = s_aps;
        roam_aps_seal(&s_aps_keep);
        s_aps_dirty = true;
    }
    return l;
}
// one letter's address count (for "AP A (2 addr)")
static uint8_t ap_addrs(char l) { return l >= 'A' && l < 'A' + ROAM_AP_MAX ? s_aps.ntail[l - 'A'] : 0; }
static esp_timer_handle_t s_roam_t;
static const char *JOIN_NAME[] = { "plain", "fast", "strongest", "scan-picked" };
// 28 Dec: the boot join (wifi_roam_logic.h roam_boot_pick): a quick scan of home's channels at each Wi-Fi start, then
// the strongest home AP (the last one only on a quick deep-sleep wake or Wi-Fi restart, within 3 dB of the best).
RTC_DATA_ATTR static uint64_t s_home_seen_rtc;   // RTC us when Puffs was last seen joined at home (0: never)
static bool s_started_once, s_boot_scanning, s_boot_sticky;
static int s_boot_path = -1;    // roam_boot_path_t of this start's join, -1: an older kind (JOIN_NAME)
static int s_boot_scan_ms, s_boot_k;   // the boot scan's time; how many home APs it heard (0: no scan, -1: none)
static char s_boot_lab[ROAM_AP_MAX];
static uint8_t s_boot_ch[ROAM_AP_MAX];
static int8_t s_boot_rs[ROAM_AP_MAX];
// 27 Dec: carried while weak (roam_moving_look), and what each look heard (by label: signal, channel, when)
static roam_mv_t s_mv;
static roam_heard_t s_heard[6];
static int s_look_kind = -1;   // the look under way: roam_mv_kind_t or ROAM_LOOK_*; -1 the routine weak look
static int s_look_rssi, s_look_avg;   // the instant signal and the averaged one (roam_avg_t) when the look began
static int64_t s_look_t0;
// 28 Dec: quick looks on home's channels (kept across naps), a full scan only when they hear no home AP; a switch
// needs two scans (roam_pick2). s_look_stage: 0 the first scan, 1 the full one after a quick one heard nothing,
// 2 the second quick scan. s_scan1/2: what each heard by AP label (0: not heard).
RTC_DATA_ATTR static uint16_t s_home_chans;   // bit c: channel c (.rtc.bss: cleared by any reset but a deep-sleep wake)
RTC_NOINIT_ATTR static roam_chans_keep_t s_chans_keep;   // the same, through a software reset (an install): sealed
static void chans_keep(void) { if (s_home_chans && s_home_chans != s_chans_keep.chans) roam_chans_keep_seal(&s_chans_keep, s_home_chans); }
static roam_avg_t s_avg;
static int s_look_stage, s_look_scans, s_look_scan_ms;
static bool s_look_full, s_look_fell_back;
// 28 Dec: weak after the quick scan (roam_full_wanted): two full passes, stages 3 and 4 (the switch's two scans)
static bool s_look_full2;
static uint16_t s_look_full_ch;   // channels the first full pass heard home on
static int64_t s_scan_t0;
static int8_t s_scan1[6], s_scan2[6];
static char s_move_from, s_move_to;   // the move under way (labels), for "failed" if its join doesn't come
static int64_t s_none_note;
static char s_cur_ap = '?';           // the access point joined (label), for the lost line
static volatile int s_look_soon = -1;  // sync_look_soon's kind, waiting for nothing busy (-1: none)
static void rssi_seen(int rssi);           // the "none better" line, at most every ROAM_NOTE_GAP_MS for moving looks
static roam_guard_t s_rguard;   // after a move: lost and not joined again for 10 min, roaming turns itself off
static bool s_roam_off;         // off until the next install (NVS roam_off: this build's ELF sha256, first 8 bytes)
// 27 Dec: a move happened mid face upload. PUTs to /api/sprites in progress and the last one's time (0: committed):
// an upload is busy (roam_upload_active), no look and no move. s_roam_pre_upload: this look is the one before an upload.
static volatile int s_upload_open;
static volatile int64_t s_upload_ms;
static volatile bool s_roam_pre_upload;
static bool uploading(void) { return roam_upload_active(s_upload_open, s_upload_ms, esp_timer_get_time() / 1000); }
bool sync_face_upload(void) { return uploading(); }

static bool have_away(void) { return CONFIG_PUFFS_WIFI2_SSID[0] != 0; }

static void use_net(int n)
{
    if (n && !have_away()) n = 0;
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, n ? CONFIG_PUFFS_WIFI2_SSID : CONFIG_PUFFS_WIFI_SSID, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, n ? CONFIG_PUFFS_WIFI2_PASSWORD : CONFIG_PUFFS_WIFI_PASSWORD,  // puffs-allow-secret (macro names, no value)
            sizeof(wc.sta.password));
    wc.sta.listen_interval = 3;   // beacons between looks, in WIFI_PS_MAX_MODEM only (the light dot)
    s_join = n || s_roam_off ? JOIN_PLAIN : roam_join_kind(s_last_rssi, s_last_ch, s_full_fails);
    if (s_join == JOIN_ALL_BY_SIGNAL) {   // every channel, the strongest (the default took the first heard)
        wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        wc.sta.failure_retry_cnt = ROAM_JOIN_RETRIES;   // one refuses: the next strongest, not straight to a far one
    } else if (s_join == JOIN_FAST_CHANNEL) {
        wc.sta.channel = s_last_ch;   // the last strong one's channel first (no 1-2 s scan after a nap)
        if (roam_fast_targets(s_last_bssid)) {   // and that one itself: both home access points can share a channel
            wc.sta.bssid_set = true;
            memcpy(wc.sta.bssid, s_last_bssid, 6);
        }
    }
    s_roam_bssid = false;
    s_net = n;
    s_fails = 0;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
}

// The next join goes straight to this access point. A fast scan, from its channel: the config could still hold the every-channel scan
// of the join before it, which ran in full ahead of the join though the channel was known (about 2.5 s of every move and boot)
static void join_at(const uint8_t bssid[6], uint8_t channel)
{
    wifi_config_t wc;
    esp_wifi_get_config(WIFI_IF_STA, &wc);
    wc.sta.bssid_set = true;
    memcpy(wc.sta.bssid, bssid, 6);
    wc.sta.channel = channel;
    wc.sta.scan_method = WIFI_FAST_SCAN;
    wc.sta.failure_retry_cnt = 0;   // (counts in an every-channel scan only)
    esp_wifi_set_config(WIFI_IF_STA, &wc);
}

static bool away_ready(void);
bool sync_away(void) { return s_net == 1; }

#if CONFIG_PUFFS_TEST_HOOKS
static char s_test_bridge[64];   // the Mac's test bridge while tests run (RAM only: a reboot forgets it)
void sync_set_test_bridge(const char *url) { snprintf(s_test_bridge, sizeof(s_test_bridge), "%s", url ? url : ""); }
#endif
// The Mac's address, kept (bridge_addr_logic.h): home only; dropped when Wi-Fi drops or the network changes, or a
// request to it fails; looked up again in the background after a good check-in. Two buffers: a request may still be
// reading the old one while the new one is written. Who the Mac is still comes from the signed exchange, never this.
static char s_mac_url[2][96];
static volatile int s_mac_cur = -1;   // which buffer is good, -1 none
static volatile int s_mac_last = -1;  // the last that worked on this network, kept when a request fails (a talk tries it first)
static int64_t s_mac_got_ms;
void sync_bridge_forget(void) { s_mac_cur = -1; }
void sync_bridge_checkin(bool ok)
{
    if (!ok) { s_mac_cur = -1; return; }
    int64_t now = esp_timer_get_time() / 1000;
    if (!bridge_addr_due(s_net != 1, ok, s_mac_cur >= 0, now, s_mac_got_ms)) return;
    char host[64];
    if (!bridge_url_host(CONFIG_PUFFS_BRIDGE_URL, host, sizeof(host))) return;
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *res = NULL;
    int64_t t0 = esp_timer_get_time();
    int e = getaddrinfo(host, NULL, &hints, &res);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (e || !res) { if (res) freeaddrinfo(res); use_log("mac address: lookup failed (%d) in %d ms", e, ms); return; }
    char ip[16];
    inet_ntoa_r(((struct sockaddr_in *)res->ai_addr)->sin_addr, ip, sizeof(ip));
    freeaddrinfo(res);
    int nb = s_mac_last == 0 ? 1 : 0;   // never the one a request or a talk may be reading
    if (!bridge_url_with_ip(CONFIG_PUFFS_BRIDGE_URL, ip, s_mac_url[nb], sizeof(s_mac_url[nb]))) return;
    bool first = s_mac_cur < 0;
    s_mac_got_ms = now;
    s_mac_last = s_mac_cur = nb;
    if (first) use_log("mac address: kept (looked up in %d ms)", ms);
}

const char *sync_bridge_url(void)
{
#if CONFIG_PUFFS_TEST_HOOKS
    if (s_net != 1 && s_test_bridge[0]) return s_test_bridge;
#endif
    int cur = s_mac_cur;
    if (s_net != 1 && cur >= 0) return s_mac_url[cur];
    if (s_net != 1) return CONFIG_PUFFS_BRIDGE_URL;
    // Away: only the https away address, and only with a signing key. Otherwise
    // nowhere (a closed local port), so the home address and its token are
    // never tried on someone else's network.
    return away_ready() ? CONFIG_PUFFS_BRIDGE_URL_AWAY : "http://127.0.0.1:9";
}
const char *sync_bridge_url_call(int *way)
{
    int last = s_mac_last;
    *way = bridge_addr_way(s_net != 1, s_mac_cur >= 0, last >= 0);
#if CONFIG_PUFFS_TEST_HOOKS
    if (s_test_bridge[0]) *way = BA_KEPT;
#endif
    if (*way == BA_KEPT) return sync_bridge_url();
    if (*way == BA_LAST) return s_mac_url[last];
    // no address yet (just joined, or the Mac not seen since): asked for here with a limit of its own. Only a .local
    // name: any other is a quick ordinary lookup, as before
    char host[64];
    size_t n = bridge_url_host(CONFIG_PUFFS_BRIDGE_URL, host, sizeof(host)) ? strlen(host) : 0;
    if (n <= 6 || strcmp(host + n - 6, ".local")) return CONFIG_PUFFS_BRIDGE_URL;
    host[n - 6] = 0;
    static char url[96];   // (one talk at a time)
    esp_ip4_addr_t at = { 0 };
    char ip[16];
    if (mdns_query_a(host, BRIDGE_LOOKUP_MS, &at) == ESP_OK && at.addr &&
        bridge_url_with_ip(CONFIG_PUFFS_BRIDGE_URL, esp_ip4addr_ntoa(&at, ip, sizeof(ip)), url, sizeof(url))) return url;
    *way = BA_NONE;
    return CONFIG_PUFFS_BRIDGE_URL;
}

void sync_http_tls(esp_http_client_config_t *cfg)
{
    cfg->crt_bundle_attach = esp_crt_bundle_attach;   // only used for https URLs
    // every away request starts with a TLS handshake over the phone's connection
    if (s_net == 1 && cfg->timeout_ms < 8000) cfg->timeout_ms = 8000;
}

// Away settings complete: an https address and a 32+ character key.
static bool away_ready(void)
{
    return strncmp(CONFIG_PUFFS_BRIDGE_URL_AWAY, "https://", 8) == 0 && strlen(CONFIG_PUFFS_AWAY_KEY) >= 32;
}

struct sync_seal {
    seal_t s;
    uint8_t rec[4 + SEAL_REC + 16], plain[SEAL_REC];
    int have, pos;
    bool rx_started, bad;
};

void sync_http_done(sync_seal_t **seal)
{
    if (!seal || !*seal) return;
    seal_free(&(*seal)->s);
    memset((*seal)->plain, 0, sizeof((*seal)->plain));
    heap_caps_free(*seal);
    *seal = NULL;
}

// The home key (seal_home_key of the sync token), made once. NULL without a real token.
// A key handed over the link (the password swap, 22 Dec; /api/homekey) wins over the built-in token's: NVS
// "home_key" once confirmed. A new one waits as "home_key_new" (s_key_new) and is taken alongside the old until the
// first request signed with it: then it's the key and the old one stops working. Neither key is ever logged.
static char s_key[65], s_key_new[65];
static const char *home_key(void)
{
    static bool tried;
    if (!tried) {
        tried = true;
        nvs_handle_t n;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
            size_t l = sizeof(s_key);
            if (nvs_get_str(n, "home_key", s_key, &l) != ESP_OK || strlen(s_key) != 64) s_key[0] = 0;
            l = sizeof(s_key_new);
            if (nvs_get_str(n, "home_key_new", s_key_new, &l) != ESP_OK || strlen(s_key_new) != 64) s_key_new[0] = 0;
            nvs_close(n);
        }
        if (s_key[0]) ESP_LOGI(TAG, "home key: the one handed over (%s)", s_key_new[0] ? "a newer one waits" : "settled");
        if (!s_key[0] && strcmp(CONFIG_PUFFS_SYNC_TOKEN, "change-me") != 0) seal_home_key(CONFIG_PUFFS_SYNC_TOKEN, s_key);
    }
    return s_key[0] ? s_key : NULL;
}
static void home_key_store(const char *name, const char *v)   // v NULL: erased
{
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) != ESP_OK) return;
    if (v) nvs_set_str(n, name, v); else nvs_erase_key(n, name);
    nvs_commit(n);
    nvs_close(n);
}
static void home_key_confirm(void)   // the first request signed with the new key: it's the key now
{
    home_key_store("home_key", s_key_new);
    home_key_store("home_key_new", NULL);
    strcpy(s_key, s_key_new);
    memset(s_key_new, 0, sizeof(s_key_new));
    ESP_LOGI(TAG, "home key: the new one confirmed; the old one no longer works");
}

void sync_http_auth(esp_http_client_handle_t c, esp_http_client_method_t m, const char *url,
                    bool body, sync_seal_t **seal)
{
    if (!c) return;
    // The token itself is never sent, at home or away: every request is signed
    // and its body sealed, with the away key when away and the home key at home.
    esp_http_client_delete_header(c, "X-Puffs-Token");
    esp_http_client_delete_header(c, "X-Puffs-Auth");
    const char *key = s_net == 1 ? (away_ready() ? CONFIG_PUFFS_AWAY_KEY : NULL) : home_key();  // puffs-allow-secret (setting name only)
    if (!seal) return;   // unsigned: the bridge will refuse it
    if (!key) {
        sync_http_done(seal);
        return;
    }
    sync_seal_t *sl = *seal;
    if (sl) seal_free(&sl->s);
    else sl = *seal = heap_caps_malloc(sizeof(*sl), MALLOC_CAP_SPIRAM);
    if (!sl) return;
    sl->have = sl->pos = 0;
    sl->rx_started = sl->bad = false;
    const char *path = strstr(url, "://");
    path = path ? strchr(path + 3, '/') : NULL;
    if (!path) path = "/";
    uint8_t rnd[16];
    char hdr[128];
    esp_fill_random(rnd, sizeof(rnd));
    if (seal_begin(&sl->s, key, m == HTTP_METHOD_POST ? "POST" : "GET", path, body,
                   (long long)time(NULL), rnd, hdr, sizeof(hdr))) {
        esp_http_client_set_header(c, "X-Puffs-Auth", hdr);
    } else {
        sl->bad = true;
    }
}

int sync_http_len(sync_seal_t *seal, int n)
{
    return seal && n > 0 ? (int)seal_sealed_len(n) : n;
}

static bool write_all(esp_http_client_handle_t c, const void *data, int n)
{
    for (int off = 0; off < n;) {
        int k = esp_http_client_write(c, (const char *)data + off, n - off > 4096 ? 4096 : n - off);
        if (k <= 0) return false;
        off += k;
    }
    return true;
}

int sync_http_record(sync_seal_t *seal, const void *data, int n, bool last, const uint8_t **out)
{
    if (!seal || seal->bad) return 0;
    *out = seal->rec;
    return (int)seal_record(&seal->s, data, n, last, seal->rec);
}

bool sync_http_write(esp_http_client_handle_t c, sync_seal_t *seal, const void *data, int n, bool last)
{
    if (n <= 0) return true;
    if (!seal) return false;   // nothing goes out unsealed, at home or away
    for (int off = 0; off < n;) {
        int part = n - off > SEAL_REC ? SEAL_REC : n - off;
        const uint8_t *rec;
        int k = sync_http_record(seal, (const uint8_t *)data + off, part, last && off + part == n, &rec);
        if (!k || !write_all(c, rec, k)) return false;
        off += part;
    }
    return true;
}

static bool read_all(esp_http_client_handle_t c, uint8_t *buf, int n)
{
    int got = 0, k;
    while (got < n && (k = esp_http_client_read(c, (char *)buf + got, n - got)) > 0) got += k;
    return got == n;
}

int sync_http_read(esp_http_client_handle_t c, sync_seal_t *seal, char *buf, int len)
{
    if (!seal) return -1;   // nothing is read unsealed, at home or away
    if (seal->bad) return -1;
    while (seal->pos == seal->have) {
        if (seal_rx_complete(&seal->s)) return 0;
        if (!seal->rx_started) {
            uint8_t ns[SEAL_NS];
            if (!read_all(c, ns, sizeof(ns)) || !seal_rx_begin(&seal->s, ns, esp_http_client_get_status_code(c))) goto bad;
            seal->rx_started = true;
        }
        int n;
        if (!read_all(c, seal->rec, 4) || (n = seal_rx_len(seal->rec)) < 0 ||
            !read_all(c, seal->rec + 4, n + 16) ||
            !seal_rx_record(&seal->s, seal->rec, seal->rec + 4, seal->plain, NULL)) goto bad;
        seal->have = n;
        seal->pos = 0;
    }
    int k = seal->have - seal->pos;
    if (k > len) k = len;
    memcpy(buf, seal->plain + seal->pos, k);
    seal->pos += k;
    return k;
bad:
    if (!seal->bad) ESP_LOGW(TAG, "away: an answer was cut short or failed its check; dropped");
    seal->bad = true;
    return -1;
}

bool sync_http_complete(sync_seal_t *seal)
{
    return seal ? !seal->bad && seal_rx_complete(&seal->s) && seal->pos == seal->have : s_net != 1;
}

// one scan of a look: chans, the known channels only (active, ROAM_QUICK_DWELL_MS each); 0: every channel (~2.8 s).
// Every network (no SSID filter): home's access points and how loud the others are; SCAN_DONE keeps home's.
static bool roam_scan(uint16_t chans)
{
    wifi_scan_config_t sc = { .ssid = NULL, .show_hidden = false };
    if (chans) {
        sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
        sc.scan_time.active.min = ROAM_QUICK_DWELL_MS / 2;
        sc.scan_time.active.max = ROAM_QUICK_DWELL_MS;
        sc.channel_bitmap.ghz_2_channels = chans;
    }
    s_scan_t0 = esp_timer_get_time() / 1000;
    return esp_wifi_scan_start(&sc, false) == ESP_OK;
}

// one full pass of a weak look: every channel, active, ROAM_FULL_DWELL_MS each (~1.6 s)
static bool roam_scan_full(void)
{
    wifi_scan_config_t sc = { .ssid = NULL, .show_hidden = false, .scan_type = WIFI_SCAN_TYPE_ACTIVE,
                              .scan_time.active = { .min = ROAM_FULL_DWELL_MS * 5 / 6, .max = ROAM_FULL_DWELL_MS } };
    s_scan_t0 = esp_timer_get_time() / 1000;
    return esp_wifi_scan_start(&sc, false) == ESP_OK;
}

// a call, a recording or a music search: no full pass (the off-channel time would cut into it)
static bool look_busy(void) { return talk_busy() || live_busy() || audio_note_active() || sonos_find_busy(); }

static uint16_t roam_known_chans(void) { return s_home_chans | roam_heard_channels(s_heard, ap_n()); }

// "wifi: look (moving) at -79 dBm (avg -77), channel-only, 2 scans 290 ms, 310 ms, result: moved AP A→B"
static void roam_look_line(const char *result)
{
    char line[200];
    const char *mode = s_look_full ? "full" : s_look_full2 ? "channel-only, then full x2"
                     : s_look_fell_back ? "channel-only, then full" : "channel-only";
    roam_look_text(line, sizeof(line), roam_look_name(s_look_kind), s_look_rssi, s_look_avg, mode, s_look_scans,
                   s_look_scan_ms, (int)(esp_timer_get_time() / 1000 - s_look_t0), result);
    use_log("%s", line);   // labels and dBm only
}

// one look for a better access point, home's network only (the answers: WIFI_EVENT_SCAN_DONE). kind: roam_mv_kind_t,
// ROAM_LOOK_*, or -1 the routine weak look; each look is logged with its result (roam_look_line)
static void roam_look_start(int kind, int rssi, int avg)
{
    s_look_kind = kind;
    s_look_rssi = rssi;
    s_look_avg = avg;
    s_look_t0 = esp_timer_get_time() / 1000;
    s_look_stage = s_look_scans = s_look_scan_ms = 0;
    memset(s_scan1, 0, sizeof(s_scan1));
    memset(s_scan2, 0, sizeof(s_scan2));
    uint16_t ch = roam_known_chans();
    s_look_full = !ch;   // nothing known yet: every channel
    s_look_fell_back = s_look_full2 = false;
    s_roam_scanning = roam_scan(ch);
    if (!s_roam_scanning) roam_look_line("failed");
}

// a finger on the glass, or something sliding (only what's safe to read off LVGL's task)
static int64_t s_hold_since;
static bool roam_in_hand(void)
{
    return lv_display_get_inactive_time(NULL) <= 1500 || nav_sheet_busy() || nav_music_sliding() || ui_meas_busy();
}

// every 5 s at home: the signal; weak for a minute while nothing is going on, one look for a better access point
static void roam_tick(void *arg)
{
    if (roam_guard_tick(&s_rguard, 5000, s_enabled, s_connected)) {
        s_roam_off = true;   // the next failed join takes the plain one (use_net); no more moves
        nvs_handle_t h;      // the esp_timer task: an internal stack, so NVS is fine here
        if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_blob(h, "roam_off", esp_app_get_description()->app_elf_sha256, ROAM_OFF_ID);
            nvs_commit(h);
            nvs_close(h);
        }
        use_log("wifi: lost after a move, no join for 10 min: roaming off until the next install");
    }
    if (s_enabled && s_net == 0 && s_connected) s_home_seen_rtc = esp_rtc_get_time_us();   // the boot join's "how long ago"
    chans_keep();   // home's channels through an install too
    if (s_aps_dirty) {   // a new AP letter or address (rare): kept in NVS so letters survive a power-off
        s_aps_dirty = false;
        static roam_aps_t t;
        t = s_aps_keep;
        nvs_handle_t h;
        if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_blob(h, "ap_letters", &t, sizeof(t));
            nvs_commit(h);
            nvs_close(h);
        }
        use_log("wifi: AP letters kept (%d known)", t.n);
    }
    if (s_roam_off || !s_enabled || s_net != 0 || !s_connected || s_roam_scanning || s_roam_moving) return;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return;
    s_last_rssi = ap.rssi;
    rssi_seen(ap.rssi);
    int64_t carry_end = 0;   // carried (a steady walk): a look every tick while weak, and one 5 s after it stops
    bool carried = motion_carried(&carry_end);
    if (carried) roam_avg_add(&s_avg, 0);   // on the move each reading stands alone: the last ones were somewhere else
    int avg = roam_avg_add(&s_avg, ap.rssi);   // 28 Dec: the weak gates go by the last 3 readings, not one
    if (ap.rssi < ROAM_GOOD_RSSI) s_last_ch = 0;   // the next join looks at every channel
    bool idle = !audio_note_active() && !talk_busy() && !live_busy() && !camplay_busy() && !draw_busy() && !ota_pulling() && !uploading() && !sonos_find_busy();
    int64_t now = esp_timer_get_time() / 1000;
    bool settled = !ota_settling();
    const bool hold = roam_hold(&s_hold_since, roam_in_hand(), ap.rssi, now);   // (the next tick, then)
    if (s_look_soon >= 0 && idle && !hold && avg < ROAM_CALL_WEAK_RSSI) {   // asked for (a call nobody heard): now
        int k = s_look_soon;
        s_look_soon = -1;
        s_roam.last_look = now;
        roam_look_start(k, ap.rssi, avg);
        return;
    }
    if (s_look_soon >= 0 && avg >= ROAM_CALL_WEAK_RSSI) s_look_soon = -1;   // strong again: nothing to look for
    // the look after a stop waits only for a call, a recording or a music search (28 Dec)
    bool after_busy = live_busy() || talk_busy() || audio_note_active() || sonos_find_busy();
    roam_mv_kind_t mk = roam_moving_look(&s_mv, carried, carry_end, avg, now, idle && !hold, after_busy || hold);
    if (mk != LOOK_NONE) {
        s_roam.last_look = now;   // the routine look counts its 10 minutes from here
        roam_look_start(mk, ap.rssi, avg);
        return;
    }
    if (hold) return;
    if (!roam_should_look(&s_roam, avg, now, idle, settled)) {
        static int64_t held_note;   // at most one line per 10 min (26 Dec: a weak signal and no look said nothing)
        if (roam_held_note(&s_roam, avg, now, idle, settled, &held_note))
            use_log("wifi: weak (%d dBm) but %s, no look", ap.rssi, !idle ? "busy" : "settling");
        return;
    }
    roam_look_start(-1, ap.rssi, avg);
}

// 27 Dec: the first PUT of a face upload on a weak signal: one look first (whatever the 10-minute gap), and the PUT
// waits for it and a move, at most ROAM_UPLOAD_WAIT_MS; then the upload goes on, and no look or move until it's done.
// Called from the PUT before it counts itself (first: no upload was active).
static void roam_before_upload(bool first)
{
    if (!first || s_roam_off || !s_enabled || s_net != 0 || !s_connected || s_roam_scanning || s_roam_moving) return;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return;
    bool idle = !talk_busy() && !live_busy() && !camplay_busy() && !draw_busy() && !ota_pulling();
    int avg = roam_avg_add(&s_avg, ap.rssi);
    if (!roam_look_before_upload(&s_roam, false, avg, esp_timer_get_time() / 1000, idle, !ota_settling())) return;
    use_log("wifi: weak (%d dBm, avg %d) before a face upload: one look first", ap.rssi, avg);
    s_roam_pre_upload = true;
    roam_look_start(-1, ap.rssi, avg);   // quick on home's channels (a full scan only if they hear nothing)
    if (!s_roam_scanning) { s_roam_pre_upload = false; return; }
    int64_t t0 = esp_timer_get_time();   // never longer than ROAM_UPLOAD_WAIT_MS: then the upload goes on regardless
    while ((s_roam_scanning || s_roam_moving || !s_connected) && esp_timer_get_time() - t0 < ROAM_UPLOAD_WAIT_MS * 1000LL)
        vTaskDelay(pdMS_TO_TICKS(50));
    s_roam_pre_upload = false;
}

// A talk starts: Wi-Fi stays as it is until it's over. 31 Dec: a move to a better access point before the call took 4044 ms
// and cost the call; of 11 such looks since 27 Dec it was the only one that moved. A look under way is dropped here; a move
// under way is waited for (sync_moving, run_call). Later looks and moves wait for the end (roam_tick, SCAN_DONE)
void sync_talk_first(void)
{
    if (!s_roam_scanning) return;
    s_roam_scanning = false;   // its answers are thrown away (SCAN_DONE)
    esp_wifi_scan_stop();
    roam_look_line("stopped (a talk)");
}
bool sync_moving(void) { return s_roam_moving; }

void sync_look_soon(int kind) { s_look_soon = kind; }

static int s_boot_stage;          // ROAM_BOOT_QUICK, ROAM_BOOT_FULL, ROAM_BOOT_CONFIRM
static int8_t s_boot_m[ROAM_AP_MAX];   // what the boot scans heard by letter, the stronger of the passes (0: not heard)
static uint16_t s_boot_full_ch;   // channels the full pass (and its confirm) heard home on

// ---- in a talk (talk_link.c): a quick look on the channel it is on, and a move when one is clearly better. Wi-Fi really lost: home's
// channels first (0.12 s each), every channel (2.5 s) only when they hear nothing
static volatile bool s_talk_on, s_talk_scanning;
static volatile int s_talk_to = -1;      // a better one found (its index), waiting for a moment when nobody speaks
static int64_t s_talk_found, s_talk_last;
static int64_t s_moved_at;               // the last move (roam_pick_moving stays with it a while)
static volatile int64_t s_drop_until;    // a practice drop: no join before this (0: none)
static void move_to(int best, int rssi);
static bool boot_scan(uint16_t chans, int dwell);

// lost: a quick scan of home's channels, and its answer joins the strongest (boot_scan_done). false: join as usual
static bool talk_rejoin(void)
{
    const uint16_t ch = roam_known_chans();
    if (!s_talk_on || !ch || s_net != 0 || s_roam_off || s_full_fails >= ROAM_FULL_FAILS) return false;
    s_boot_stage = ROAM_BOOT_QUICK;
    s_boot_sticky = false;
    s_boot_scan_ms = 0;
    s_boot_full_ch = 0;
    memset(s_boot_m, 0, sizeof(s_boot_m));
    return boot_scan(ch, ROAM_QUICK_DWELL_MS);
}

void sync_talk_on(bool on)
{
    s_talk_last = 0;
    s_talk_to = -1;
    s_talk_on = on;
    if (on) return;
    if (s_drop_until) { s_drop_until = 0; if (s_enabled && !s_connected) esp_wifi_connect(); }
    if (!s_connected) ui_status_wifi(false);   // (held back while the talk was)
}

bool sync_practice_drop(int ms)
{
    if (!s_connected || s_net != 0) return false;
    s_drop_until = esp_timer_get_time() / 1000 + ms;
    return esp_wifi_disconnect() == ESP_OK;
}

void sync_talk_tick(int rssi, int64_t sound_ms, bool carried, bool hold, bool began, bool speaking)
{
    const int64_t now = esp_timer_get_time() / 1000;
    if (s_drop_until && now >= s_drop_until) {
        s_drop_until = 0;
        if (s_enabled && !talk_rejoin()) esp_wifi_connect();
        return;
    }
    if (!s_talk_on || !s_connected || s_net != 0 || s_roam_off || s_talk_scanning || s_roam_scanning || s_roam_moving) { s_talk_to = -1; return; }
    if (audio_note_active() || uploading() || ota_pulling()) return;
    if (s_talk_to >= 0) {
        const talk_move_t w = talk_move_when(rssi, hold, speaking, s_talk_found, now);
        if (w == TALK_MOVE_WAIT) return;
        const int to = s_talk_to;
        s_talk_to = -1;
        if (w == TALK_MOVE_GO) move_to(to, rssi);
        else roam_look_line("stayed (speaking)");
        return;
    }
    if (!talk_look_due(rssi, sound_ms, carried, hold, began, s_talk_last, now)) return;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return;
    const uint16_t ch = talk_look_chans(ap.primary, roam_known_chans(), hold);
    if (!ch) return;
    s_talk_last = now;
    s_look_kind = ROAM_LOOK_TALK;
    s_look_rssi = s_look_avg = rssi;
    s_look_t0 = now;
    s_look_stage = s_look_scans = s_look_scan_ms = 0;
    s_look_full = s_look_fell_back = s_look_full2 = false;
    s_talk_scanning = roam_scan(ch);
}

// the talk's look is in (the event task)
static void __attribute__((noinline)) talk_look_done(void)
{
    s_talk_scanning = false;
    static EXT_RAM_BSS_ATTR wifi_ap_record_t rec[12];
    uint16_t k = sizeof(rec) / sizeof(rec[0]);
    if (esp_wifi_scan_get_ap_records(&k, rec) != ESP_OK) k = 0;
    esp_wifi_clear_ap_list();
    wifi_ap_record_t *cur = &rec[11];
    if (k > 11) k = 11;
    if (!s_talk_on || !s_connected || s_net != 0 || s_roam_moving || esp_wifi_sta_get_ap_info(cur) != ESP_OK) return;
    const int64_t now = esp_timer_get_time() / 1000;
    s_look_scans = 1;
    s_look_scan_ms = (int)(now - s_scan_t0);
    int8_t m[ROAM_AP_MAX] = { 0 };
    for (int i = 0; i < k; i++) {
        if (strcmp((const char *)rec[i].ssid, CONFIG_PUFFS_WIFI_SSID)) continue;
        const char l = ap_label(rec[i].bssid);
        if (l == '?' || (m[l - 'A'] && m[l - 'A'] >= rec[i].rssi)) continue;
        m[l - 'A'] = rec[i].rssi;
        s_heard[l - 'A'] = (roam_heard_t){ .rssi = rec[i].rssi, .ch = rec[i].primary, .at = now };
        memcpy(s_ap_bssid[l - 'A'], rec[i].bssid, 6);
    }
    const char a = ap_label(cur->bssid);
    const int best = roam_pick_moving(m, m, ap_n(), a == '?' ? -1 : a - 'A', cur->rssi, s_moved_at, now);
    if (best < 0) { roam_look_line("stayed"); return; }
    s_talk_found = now;
    s_talk_to = best;   // sync_talk_tick moves, at the right moment
}

static void home_scan_tick(void *arg)
{
    if (!s_enabled || s_net != 1) return;
    if (live_busy() || talk_busy()) return;   // never off-channel in a call (27 Dec): the next tick
    wifi_scan_config_t sc = { .ssid = (uint8_t *)CONFIG_PUFFS_WIFI_SSID, .show_hidden = false };
    esp_wifi_scan_start(&sc, false);   // answer arrives as WIFI_EVENT_SCAN_DONE
}

// ------------------------------------------------------------------ helpers

// Compare without leaking how many characters matched.
static bool __attribute__((unused)) same_secret(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    unsigned char diff = la != lb;
    for (size_t i = 0; i < lb; i++) diff |= (unsigned char)(i < la ? a[i] : 0) ^ (unsigned char)b[i];
    return diff == 0;
}

// The signed body (X-Puffs-Body): every read of it below goes through body_recv, which hashes it; the last
// piece read gives -1 if the whole doesn't match, so a handler fails as on a dropped connection. One request
// at a time (the server's one task), so one context.
static mbedtls_sha256_context s_body_sha;
static char s_body_want[65];
static size_t s_body_left;
static bool s_body_on;
static void body_expect(const char *digest, size_t len)
{
    if (s_body_on) mbedtls_sha256_free(&s_body_sha);
    s_body_on = digest != NULL;
    s_body_left = len;
    if (!s_body_on) return;
    strlcpy(s_body_want, digest, sizeof(s_body_want));
    mbedtls_sha256_init(&s_body_sha);
    mbedtls_sha256_starts(&s_body_sha, 0);
}
#define BODY_WAITS 6
static int body_recv(httpd_req_t *req, char *buf, size_t n)
{
    static int waits;   // (one server task) in a row, 5 s each: a sender that vanished never comes back, and nobody else is answered meanwhile
    int got = httpd_req_recv(req, buf, n);
    waits = got == HTTPD_SOCK_ERR_TIMEOUT ? waits + 1 : 0;
    if (waits >= BODY_WAITS) { waits = 0; return -1; }
    if (got <= 0 || !s_body_on) return got;
    mbedtls_sha256_update(&s_body_sha, (const unsigned char *)buf, got);
    s_body_left = (size_t)got >= s_body_left ? 0 : s_body_left - got;
    if (s_body_left) return got;
    unsigned char h[32];
    char hx[65];
    mbedtls_sha256_finish(&s_body_sha, h);
    mbedtls_sha256_free(&s_body_sha);
    s_body_on = false;
    for (int i = 0; i < 32; i++) snprintf(hx + 2 * i, 3, "%02x", h[i]);
    unsigned char diff = 0;
    for (int i = 0; i < 64; i++) diff |= (unsigned char)(hx[i] ^ s_body_want[i]);
    if (diff) { ESP_LOGW(TAG, "request body doesn't match its signature: refused"); return -1; }
    return got;
}

// A signed request is good once: its nonce is kept until newer ones push it out.
#define SEEN_N 256   // (32 until the 22 Dec review: a burst of 32 requests pushed a captured one out)
// Kept as 64-bit hashes, 2 KB, not the 33-byte nonces, 8 KB (27 Dec memory batch). The same nonce always gives the
// same hash, so a replay is still caught; two different nonces sharing one (about 1 in 2^56 with 256 kept) only
// turns a good request away once, and the Mac asks again. The nonce is under the signature: nobody can pick one to
// collide. 0 is the empty slot's, so no hash is 0.
EXT_RAM_BSS_ATTR static uint64_t s_seen[SEEN_N];   // PSRAM (19 Dec: internal RAM)
static int s_seen_at;
static uint64_t nonce_hash(const char *n)   // FNV-1a
{
    uint64_t h = 1469598103934665603ULL;
    for (; *n; n++) h = (h ^ (unsigned char)*n) * 1099511628211ULL;
    return h ? h : 1;
}

// Requests from the Mac (docs/AWAY.md, "At home"): signed with the home key,
// X-Puffs-Auth, so the token isn't on the Wi-Fi. any_time = accept it whatever
// the clock says (only for setting the clock). The plain token is still taken
// unless CONFIG_PUFFS_HOME_SIGNED_ONLY, for Mac tools older than this build.
static bool authorized_how(httpd_req_t *req, bool any_time, bool signed_only)
{
    char token[80] = "", hdr[128] = "", nonce[33];
    long long ts = 0;
    const char *key = home_key();
    if (!key) {
        ESP_LOGE(TAG, "refusing requests: set a random CONFIG_PUFFS_SYNC_TOKEN (16+ chars) in secrets.cfg");
        goto no;
    }
    if (httpd_req_get_hdr_value_str(req, "X-Puffs-Auth", hdr, sizeof(hdr)) == ESP_OK) {
        long long now = (long long)time(NULL), off = 0;
        char digest[65] = "";   // a body is signed by its SHA-256 (review, 22 Dec): none given, refused
        bool body = req->content_len > 0;
        bool ok = !body || (httpd_req_get_hdr_value_str(req, "X-Puffs-Body", digest, sizeof(digest)) == ESP_OK && strlen(digest) == 64);
        bool with_new = false;
        const char *meth = http_method_str((enum http_method)req->method);
        if (ok && !seal_verify(key, meth, req->uri, body, body ? digest : NULL, hdr, &ts, nonce)) {
            with_new = s_key_new[0] && seal_verify(s_key_new, meth, req->uri, body, body ? digest : NULL, hdr, &ts, nonce);
            ok = with_new;   // the old key's still taken until the new one is used (the swap's overlap)
        }
        if (ok) body_expect(body ? digest : NULL, req->content_len);
        if (ok) off = now > ts ? now - ts : ts - now;
        if (ok && !any_time && !wallclock_valid()) ok = false;   // no clock yet: nothing but setting it (review, 22 Dec)
        if (ok && !any_time && off > 120) ok = false;   // stale, or the clocks disagree
        uint64_t nh = ok ? nonce_hash(nonce) : 0;
        for (int i = 0; ok && i < SEEN_N; i++) ok = s_seen[i] != nh;   // used before
        if (ok) {
            s_seen[s_seen_at] = nh;
            s_seen_at = (s_seen_at + 1) % SEEN_N;
            if (with_new) home_key_confirm();
            return true;
        }
    }
#if !CONFIG_PUFFS_HOME_SIGNED_ONLY
    if (!signed_only && httpd_req_get_hdr_value_str(req, "X-Puffs-Token", token, sizeof(token)) == ESP_OK &&
        same_secret(token, CONFIG_PUFFS_SYNC_TOKEN)) return true;
#endif
no:
    (void)token; (void)signed_only;
    httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "bad token");
    return false;
}

static bool authorized_at(httpd_req_t *req, bool any_time) { return authorized_how(req, any_time, false); }
static bool authorized(httpd_req_t *req) { return authorized_at(req, false); }
// flashing over Wi-Fi (ota.c): a signed request only, never the plain token, whatever the config
bool sync_authorized_signed_only(httpd_req_t *req) { return authorized_how(req, false, true); }

// Accept only plain file names like 20261208T171503Z_note.wav
static bool safe_name(const char *n)
{
    size_t len = strlen(n);
    if (len < 5 || len > 64 || strcasecmp(n + len - 4, ".wav") != 0) return false;
    for (const char *p = n; *p; p++) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '_' || *p == '-' || *p == '.')) return false;
    }
    return strstr(n, "..") == NULL;
}

// Every press's whole touch maps, numbers only (touch_sig.c)
static bool press_maps(const char *n)
{
    return !strcmp(n, "maps.at") || (strlen(n) == 13 && !strncmp(n, "map-", 4) && strspn(n + 4, "0123456789") == 5 && !strcmp(n + 9, ".bin"));
}

static const char *name_from_uri(httpd_req_t *req)
{
    const char *prefix = "/api/files/";
    if (strncmp(req->uri, prefix, strlen(prefix)) != 0) return NULL;
    const char *n = req->uri + strlen(prefix);
    if (!strcmp(n, "events.log") || !strcmp(n, "events.old")) return n;   // the card's event log
    if (press_maps(n)) return n;
    if (!strcmp(n, "force.log") || !strcmp(n, "force.old") || !strcmp(n, "sig.log") || !strcmp(n, "sig.old") || !strcmp(n, "try.log") || !strcmp(n, "try.old") || !strcmp(n, "teach.log") || !strcmp(n, "teach.old") || !strcmp(n, "train.log") || !strcmp(n, "train.old")) return n;   // Force's presses, and the touch chip's signal (29 Dec)
    if (!strcmp(n, "battery.log") || !strcmp(n, "battery.log.old")) return n;   // the battery test's log (18 Dec)
    return safe_name(n) ? n : NULL;
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, s ? s : "{}");
    free(s);
    return r;
}

// ----------------------------------------------------------------- handlers

static esp_err_t h_status(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    power_status_t p = power_read();
    cJSON *r = cJSON_CreateObject();
    cJSON_AddStringToObject(r, "firmware", PUFFS_FW_VERSION);
    cJSON_AddNumberToObject(r, "milestone", MILESTONE);
    cJSON_AddBoolToObject(r, "time_valid", wallclock_valid());
    cJSON_AddNumberToObject(r, "battery_percent", p.percent);
    cJSON_AddBoolToObject(r, "charging", p.charging);
    cJSON_AddNumberToObject(r, "sd_free_mb", (double)(storage_free_bytes() >> 20));
    cJSON_AddNumberToObject(r, "files_waiting", storage_count_inbox());
    return send_json(req, r);
}

static esp_err_t h_list(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    cJSON *arr = cJSON_CreateArray();
    DIR *d = opendir(STORAGE_INBOX);
    if (d) {
        struct dirent *e;
        char path[300];
        while ((e = readdir(d)) != NULL) {
            if (!safe_name(e->d_name)) continue;   // also skips *.part
            snprintf(path, sizeof(path), "%s/%s", STORAGE_INBOX, e->d_name);
            struct stat st;
            if (stat(path, &st) != 0) continue;
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", e->d_name);
            cJSON_AddNumberToObject(o, "size", st.st_size);
            cJSON_AddItemToArray(arr, o);
        }
        closedir(d);
    }
    cJSON *r = cJSON_CreateObject();
    cJSON_AddItemToObject(r, "files", arr);
    return send_json(req, r);
}

// While a file moves, keep the radio fully awake: in modem sleep every TCP
// ACK waits for the next beacon, which held card downloads near 40 KB/s.
static void radio_fast(bool on) { esp_wifi_set_ps(on ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM); }

static esp_err_t h_get(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    const char *name = name_from_uri(req);
    if (!name) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    char path[300];
    // the card's event log (boots, crashes, power, Wi-Fi) is readable too
    bool events = !strcmp(name, "events.log") || !strcmp(name, "events.old") ||
                  !strcmp(name, "force.log") || !strcmp(name, "force.old") || !strcmp(name, "sig.log") || !strcmp(name, "sig.old") || !strcmp(name, "try.log") || !strcmp(name, "try.old") || !strcmp(name, "teach.log") || !strcmp(name, "teach.old") || !strcmp(name, "train.log") || !strcmp(name, "train.old") || !strcmp(name, "battery.log") || !strcmp(name, "battery.log.old");   // logs in /puffs, as text
    if (press_maps(name)) { events = true; snprintf(path, sizeof(path), "%s/puffs/maps/%s", STORAGE_ROOT, name); }
    else if (events) snprintf(path, sizeof(path), "%s/puffs/%s", STORAGE_ROOT, name);
    else snprintf(path, sizeof(path), "%s/%s", STORAGE_INBOX, name);
    FILE *f = fopen(path, "rb");
    if (!f) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such file");
    httpd_resp_set_type(req, events ? "text/plain" : "audio/wav");
    fclose(f);
    // While a file goes out the pal pauses (no card reads competing), and the
    // card is read in big multi-sector chunks straight into a DMA buffer.
    sprites_hold(HOLD_SYNC, true);
    radio_fast(true);
    int fd = open(path, O_RDONLY);
    size_t cap = 4096;   // 8 sectors, DMA straight to the card; 16 KB took internal RAM to a 7 KB low in a face upload (26 Dec)
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) { cap = 8192; buf = malloc(cap); }
    int64_t t0 = esp_timer_get_time(), t_read = 0;
    size_t total = 0;
    ssize_t n;
    esp_err_t r = ESP_OK;
    while (buf && fd >= 0) {
        int64_t t = esp_timer_get_time();
        n = read(fd, buf, cap);
        t_read += esp_timer_get_time() - t;
        if (n <= 0) break;
        if ((r = httpd_resp_send_chunk(req, buf, n)) != ESP_OK) break;
        total += n;
    }
    if (fd >= 0) close(fd);
    free(buf);
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, NULL, 0);
    radio_fast(false);
    sprites_hold(HOLD_SYNC, false);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    ESP_LOGI(TAG, "sent %s: %u B in %d ms = %d KB/s (card %d ms, %u B chunks)", name, (unsigned)total, ms,
             ms ? (int)(total / ms * 1000 / 1024) : 0, (int)(t_read / 1000), (unsigned)cap);
    return r;
}

// Pictures by email (25 Dec): the Mac asks what there is, then for one drawing's file. Usually during a
// call, when internal RAM is down to ~10 KB: a small PSRAM buffer (never h_get's 16 KB internal one), and the call's
// sound first (the same pace as a drawing coming in)
#define PICTURES_MOST 60
static esp_err_t h_pictures(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    cJSON *r = gallery_list(PICTURES_MOST);
    if (!r) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no card");
    cJSON_AddBoolToObject(r, "drawing", draw_busy());
    return send_json(req, r);
}
static esp_err_t h_picture(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    const char *s = req->uri + strlen("/api/pictures/");
    char *end = NULL, p[80];
    unsigned long id = *s >= '1' && *s <= '9' ? strtoul(s, &end, 10) : 0;
    bool gif = end && !strcmp(end, ".gif");
    if (!id || id > 99999999 || !(gif || !strcmp(end, ".jpg"))) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    FILE *f = gallery_file((uint32_t)id, gif, p, sizeof(p)) ? fopen(p, "rb") : NULL;
    if (!f) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such picture");
    httpd_resp_set_type(req, gif ? "image/gif" : "image/jpeg");
    const int cap = 4096;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    int64_t t0 = esp_timer_get_time();
    size_t total = 0, n;
    esp_err_t r = buf ? ESP_OK : ESP_FAIL;
    bool call = false;
    while (r == ESP_OK && (n = fread(buf, 1, draw_read_chunk((call = live_busy()), cap), f)) > 0) {
        r = httpd_resp_send_chunk(req, buf, n);
        total += n;
        if (call) vTaskDelay(pdMS_TO_TICKS(draw_read_gap_ms(true)));
    }
    if (ferror(f)) r = ESP_FAIL;   // cut short: no closing chunk, so the Mac sees it wasn't whole
    fclose(f);
    heap_caps_free(buf);
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, NULL, 0);
    use_log("picture %lu to the Mac: %s, %u KB in %d ms%s", id, r == ESP_OK ? "whole" : "cut short", (unsigned)(total / 1024),
            (int)((esp_timer_get_time() - t0) / 1000), call ? " (in a call)" : "");
    return r;
}

static esp_err_t h_delete(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    const char *name = name_from_uri(req);
    if (!name) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    char path[300];
    snprintf(path, sizeof(path), "%s/%s", STORAGE_INBOX, name);
    bool note = vnotes_keep_audio(name);   // a voice note's sound stays, to play back here (vnotes.c)
    if (!note && remove(path) != 0) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such file");
    ESP_LOGI(TAG, "collected and removed %s", name);
    if (note) vnotes_recount();   // only a note changes the count: hundreds of always-on clips never rescan the inbox
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static bool query_value(httpd_req_t *req, const char *key, char *out, size_t len)
{
    char q[96];
    return httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
           httpd_query_key_value(q, key, out, len) == ESP_OK;
}

static esp_err_t h_time(httpd_req_t *req)
{
    if (!authorized_at(req, true)) return ESP_OK;   // a wrong clock mustn't lock out its own fix
    char v[24];
    if (!query_value(req, "epoch", v, sizeof(v))) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "epoch?");
    time_t t = (time_t)strtoll(v, NULL, 10);
    if (t < 1735689600) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "epoch too old");
    wallclock_set(t);
    ESP_LOGI(TAG, "clock set to %lld", (long long)t);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// POST /api/homekey?nonce=<32 hex>&key=<64 hex, masked: seal_rekey_unmask>: the link password swap (22 Dec).
// Signed with the current key (the query is in the signature). The new key waits (home_key_new) until a request signed
// with it comes; till then both work. Never logged.
static esp_err_t h_homekey(httpd_req_t *req)
{
    if (!sync_authorized_signed_only(req)) return ESP_OK;
    // its own query buffer: "nonce=<32>&key=<64>" is 107 characters, past query_value's 96 (22 Dec: a 400)
    char q[160], nonce[40], masked[72], nk[65];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "nonce", nonce, sizeof(nonce)) != ESP_OK || httpd_query_key_value(q, "key", masked, sizeof(masked)) != ESP_OK ||
        !seal_rekey_unmask(home_key(), nonce, masked, nk) || !strcmp(nk, home_key()))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "key?");
    strcpy(s_key_new, nk);
    home_key_store("home_key_new", nk);
    memset(nk, 0, sizeof(nk));
    memset(masked, 0, sizeof(masked));
    memset(q, 0, sizeof(q));
    ESP_LOGI(TAG, "home key: a new one handed over, waiting for its first use");
    return httpd_resp_sendstr(req, "{\"ok\":true,\"pending\":true}");
}

static esp_err_t h_sync(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char v[12];
    if (!query_value(req, "state", v, sizeof(v))) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "state?");
    app_post(strcmp(v, "begin") == 0 ? EV_SYNC_ACTIVE : EV_SYNC_IDLE, 0);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

// ------------------------------------------------------- pal upload
//
// PUT  /api/sprites/<pal>/<state>.bin   one file into puffs/sprites/<pal>.new/
// POST /api/sprites/<pal>/commit        <pal> -> <pal>.old-N, <pal>.new -> <pal>
// Names are lowercase letters, digits, '-' and '_' only. Nothing is deleted.

#define SPRITES_ROOT STORAGE_ROOT "/puffs/sprites"

static bool safe_word(const char *s, size_t n)
{
    if (n < 1 || n > 24) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return true;
}

// "/api/sprites/<pal>/<rest>": copies pal and rest; false if either is unsafe
static bool sprite_uri(httpd_req_t *req, char *pal, char *rest)
{
    const char *p = req->uri + strlen("/api/sprites/");
    const char *slash = strchr(p, '/');
    if (!slash || !safe_word(p, slash - p)) return false;
    memcpy(pal, p, slash - p);
    pal[slash - p] = 0;
    const char *r = slash + 1;
    size_t n = strlen(r);
    if (n > 4 && !strcmp(r + n - 4, ".bin") && safe_word(r, n - 4)) { strcpy(rest, r); return true; }
    if (!strcmp(r, "commit")) { strcpy(rest, r); return true; }
    return false;
}

// 27 Dec: a face upload held the home face still for about a minute while the owner used Puffs. Now an upload
// gives way: refused (409 "in use: ...") within 3 min of a touch, and stopped between receive blocks when one comes
// mid-file (the .part goes, the socket closes so the rest isn't read); tools/puffs_upload_pals.py waits and resumes
// at that file. NULL: free, else why (in buf).
static const char *upload_busy(char *buf, size_t n)
{
    const char *what = "touch";
    int64_t last = owner_last_ms(&what);
    return upload_in_use(buf, n, esp_timer_get_time() / 1000, last, what);
}
static esp_err_t upload_refuse(httpd_req_t *req, const char *why)
{
    httpd_resp_set_status(req, "409 Conflict");
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_sendstr(req, why);
    return ESP_FAIL;   // the socket closes: the body left unread isn't drained (a face is ~16 MB)
}

// The pal plays while the network brings the file (27 Dec): a PUT receives into a 64 KB PSRAM stash and holds the
// face only while the stash goes to the card (4 KB DMA pieces, ~50 ms a stash), not for the whole minute. Between
// stashes the player may take its 8 KB internal read buffer back: only with IRAM_BOUNCE_FLOOR left over, as always.
#define UP_STASH (64 * 1024)
static bool stash_write(int fd, const char *stash, size_t n, char *dma, size_t cap)
{
    bool ok = true;
    sprites_hold(HOLD_SYNC, true);
    for (size_t o = 0; ok && o < n; o += cap) {
        size_t k = n - o < cap ? n - o : cap;
        if (dma != stash) memcpy(dma, stash + o, k);
        ok = write(fd, dma, k) == (ssize_t)k;
    }
    sprites_hold(HOLD_SYNC, false);
    return ok;
}

static esp_err_t h_sprite_put(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char pal[32], file[32], dir[96], path[128], part[136], why[48];
    if (!sprite_uri(req, pal, file) || !strcmp(file, "commit"))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    if (req->content_len == 0 || req->content_len > 64 * 1024 * 1024)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad size");
    if (upload_busy(why, sizeof(why))) {   // the owner is here: nothing written, the uploader waits
        static int64_t said;   // the uploader asks every 30 s: one line in 5 min
        if (!said || esp_timer_get_time() - said > 300000000LL) { said = esp_timer_get_time(); use_log("face upload %s/%s: refused (%s)", pal, file, why); }
        return upload_refuse(req, why);
    }
    // never fill the card: recordings always keep at least 512 MB
    if (storage_free_bytes() < (uint64_t)req->content_len + 512ull * 1024 * 1024)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "card nearly full");
    mkdir(SPRITES_ROOT, 0775);
    snprintf(dir, sizeof(dir), SPRITES_ROOT "/%s.new", pal);
    mkdir(dir, 0775);
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    snprintf(part, sizeof(part), "%s.part", path);
    int fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0664);
    if (fd < 0) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "can't write");
    roam_before_upload(!uploading());   // 27 Dec: weak at the first PUT: one look (and move) first, a few s at most
    s_upload_open++;                    // busy from here to the commit (or 10 s with no PUT): no look, no move
    s_upload_ms = esp_timer_get_time() / 1000;
    radio_fast(true);
    size_t cap = 4096;   // 8 sectors, DMA straight to the card; 16 KB took internal RAM to a 7 KB low in a face upload (26 Dec)
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    char *stash = heap_caps_malloc(UP_STASH, MALLOC_CAP_SPIRAM);   // no room: the 4 KB buffer is the stash (held per piece)
    char *in = stash ? stash : buf;
    size_t in_cap = stash ? UP_STASH : cap;
    int64_t t0 = esp_timer_get_time();
    size_t left = req->content_len, have = 0;
    bool ok = buf != NULL, busy = false;
    while (ok && left > 0) {
        if (upload_busy(why, sizeof(why))) { ok = false; busy = true; break; }   // a touch mid-file: stop here
        int n = body_recv(req, in + have, in_cap - have < left ? in_cap - have : left);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { ok = false; break; }
        have += n;
        left -= n;
        if (have == in_cap || left == 0) {
            ok = stash_write(fd, in, have, buf, cap);
            have = 0;
        }
    }
    close(fd);
    free(buf);
    heap_caps_free(stash);
    radio_fast(false);
    s_upload_ms = esp_timer_get_time() / 1000;   // the quiet 10 s count from the end of the last PUT
    s_upload_open--;
    if (!ok) {
        unlink(part);
        if (busy) {
            use_log("face upload %s/%s: stopped at %u KB of %u (%s)", pal, file, (unsigned)((req->content_len - left) / 1024),
                    (unsigned)(req->content_len / 1024), why);
            return upload_refuse(req, why);
        }
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload failed");
    }
    unlink(path);
    rename(part, path);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    ESP_LOGI(TAG, "received %s/%s: %u B in %d ms = %d KB/s", pal, file, (unsigned)req->content_len, ms,
             ms ? (int)(req->content_len / ms * 1000 / 1024) : 0);
    return httpd_resp_sendstr(req, "ok");
}

// PUT /api/wake/hey_puffs.tflite or hey_puffs.json: the "Hey Puffs" model on
// the card (puffs/wake). The file it replaces is kept as <name>.old.
static esp_err_t h_wake_put(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    const char *f = req->uri + strlen("/api/wake/");
    if (strcmp(f, "hey_puffs.tflite") && strcmp(f, "hey_puffs.json"))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    if (req->content_len == 0 || req->content_len > 512 * 1024)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad size");
    char path[96], part[104], old[104];
    mkdir(STORAGE_ROOT "/puffs/wake", 0775);
    snprintf(path, sizeof(path), STORAGE_ROOT "/puffs/wake/%s", f);
    snprintf(part, sizeof(part), "%s.part", path);
    snprintf(old, sizeof(old), "%s.old", path);
    FILE *o = fopen(part, "wb");
    if (!o) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "can't write");
    char buf[2048];
    size_t left = req->content_len;
    bool ok = true;
    while (ok && left > 0) {
        int n = body_recv(req, buf, left < sizeof(buf) ? left : sizeof(buf));
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { ok = false; break; }
        ok = fwrite(buf, 1, n, o) == (size_t)n;
        left -= n;
    }
    fclose(o);
    struct stat st;
    if (ok && stat(path, &st) == 0) { unlink(old); rename(path, old); }
    if (ok) ok = rename(part, path) == 0;
    if (!ok) {
        unlink(part);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "upload failed");
    }
    ESP_LOGI(TAG, "wake word file %s: %u bytes (used from the next start)", f, (unsigned)req->content_len);
    httpd_resp_sendstr(req, "ok");
    return ESP_OK;
}

// POST /api/wake/choice with "0" (off), "1" (Hey Muse) or "2" (Hey Puffs)
static esp_err_t h_wake_choice(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char b[4] = {0};
    if (req->content_len < 1 || req->content_len > 2 || body_recv(req, b, req->content_len) <= 0 ||
        b[0] < '0' || b[0] > '2')
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "0, 1 or 2");
    wake_set_choice(b[0] - '0');
    char out[8];
    snprintf(out, sizeof(out), "%d", wake_choice());
    httpd_resp_sendstr(req, out);
    return ESP_OK;
}

static esp_err_t h_sprite_commit(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char pal[32], what[32], cur[96], nw[96], old[112];
    if (!sprite_uri(req, pal, what) || strcmp(what, "commit"))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    snprintf(cur, sizeof(cur), SPRITES_ROOT "/%s", pal);
    snprintf(nw, sizeof(nw), SPRITES_ROOT "/%s.new", pal);
    if (!s_upload_open) s_upload_ms = 0;   // 27 Dec: the upload is done: roaming may look again
    struct stat st;
    if (stat(nw, &st) != 0) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "nothing uploaded");
    sprites_hold(HOLD_SYNC, true);
    sprites_release_files(1000);
    vcpal_release(1000);   // Voice chat (beta)'s moving-pal maker lets go of the pal's files too
    bool ok = true;
    if (stat(cur, &st) == 0) {   // keep the old set beside it: <pal>.old-1, -2, ...
        int i = 1;
        for (; i <= 5; i++) {   // at most 5 old sets are kept
            snprintf(old, sizeof(old), "%s.old-%d", cur, i);
            if (stat(old, &st) != 0) break;
        }
        if (i > 5) {
            sprites_reload();
            sprites_hold(HOLD_SYNC, false);
            ESP_LOGW(TAG, "pal %s: 5 old sets already kept; not swapped", pal);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "5 old sets kept already: remove some on the card");
        }
        ok = rename(cur, old) == 0;
    }
    if (ok) ok = rename(nw, cur) == 0;
    voicechat_pal_files_changed(pal);   // the home face measures the new set, not the old one
    sprites_reload();
    sprites_hold(HOLD_SYNC, false);
    ESP_LOGI(TAG, "pal %s: new files %s", pal, ok ? "in place" : "NOT swapped");
    return ok ? httpd_resp_sendstr(req, "ok") : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "swap failed");
}

// GET  /api/sprites                      every folder in puffs/sprites with its size
// POST /api/sprites-retire?name=<folder>  moves it to puffs/sprites-retired/ (nothing
//                                          is deleted; it can be moved back)
#define RETIRED_ROOT STORAGE_ROOT "/puffs/sprites-retired"
static bool safe_folder(const char *s)
{
    size_t n = strlen(s);
    if (n < 1 || n > 30 || s[0] == '.') return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) return false;
    }
    return !strstr(s, "..");
}
static esp_err_t h_sprite_list(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    httpd_resp_set_type(req, "text/plain");
    const char *roots[2] = { SPRITES_ROOT, RETIRED_ROOT };
    char line[160], path[192];
    for (int r = 0; r < 2; r++) {
        DIR *d = opendir(roots[r]);
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            snprintf(path, sizeof(path), "%s/%.40s", roots[r], e->d_name);
            DIR *f = opendir(path);
            if (!f) continue;
            uint64_t bytes = 0;
            int files = 0;
            struct dirent *g;
            struct stat st;
            char fp[256];
            while ((g = readdir(f))) {
                snprintf(fp, sizeof(fp), "%.190s/%.60s", path, g->d_name);
                if (stat(fp, &st) == 0 && S_ISREG(st.st_mode)) { bytes += st.st_size; files++; }
            }
            closedir(f);
            // 27 Dec: the exact byte count too, for the check of the card from the Mac
            snprintf(line, sizeof(line), "%s%.40s\t%d files\t%.1f MB\t%llu bytes%s\n", r ? "retired/" : "", e->d_name, files,
                     bytes / 1048576.0, (unsigned long long)bytes, !r && !strcmp(e->d_name, sprites_pal()) ? "\tcurrent" : "");
            httpd_resp_sendstr_chunk(req, line);
        }
        if (d) closedir(d);
    }
    return httpd_resp_sendstr_chunk(req, NULL);
}
static esp_err_t h_sprite_retire(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char name[40] = "", from[96], to[128];
    char q[64];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK || httpd_query_key_value(q, "name", name, sizeof(name)) != ESP_OK ||
        !safe_folder(name))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    snprintf(from, sizeof(from), SPRITES_ROOT "/%s", name);
    struct stat st;
    if (stat(from, &st) != 0) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such folder");
    mkdir(RETIRED_ROOT, 0775);
    snprintf(to, sizeof(to), RETIRED_ROOT "/%s", name);
    for (int i = 2; stat(to, &st) == 0 && i < 50; i++) snprintf(to, sizeof(to), RETIRED_ROOT "/%s~%d", name, i);
    char why[48];
    if (upload_busy(why, sizeof(why))) {   // 27 Dec: the face list changes under Faces: not while the owner is here
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, why);
    }
    bool current = !strcmp(name, sprites_pal()) || !strcmp(name, sprites_face());   // (or the one behind a drawing)
    // 23 Dec: the face on screen was hidden from under it, and home was left with none. The face showing
    // stays until another is picked (?force=1 for the Mac's tools that know better)
    char force[4] = "";
    if (current && (httpd_query_key_value(q, "force", force, sizeof(force)) != ESP_OK || strcmp(force, "1")))
        return httpd_resp_set_status(req, "409 Conflict"), httpd_resp_sendstr(req, "it's the face showing: pick another first");
    sprites_hold(HOLD_SYNC, true);
    sprites_release_files(1000);
    vcpal_release(1000);   // Voice chat (beta)'s moving-pal maker lets go of the pal's files too
    bool ok = rename(from, to) == 0;
    voicechat_pal_files_changed(name);
    // the pal you had is gone: the boot's fallback face (27 Dec: this was Moss, hidden since, so home could end faceless)
    char next[24] = "";
    if (ok && current && sprites_fallback_pal(next, sizeof(next))) sprites_set_pal(next);
    sprites_reload();
    sprites_hold(HOLD_SYNC, false);
    ESP_LOGI(TAG, "pal folder %s %s", name, ok ? "moved to sprites-retired" : "NOT moved");
    if (ok && current) use_log("pal: %s hidden while showing: now %s", name, next[0] ? next : "none (no face on the card)");
    return ok ? httpd_resp_sendstr(req, "ok") : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "move failed");
}

// ----------------------------------------------------------- server, wi-fi

// The Messages history (puffs/chat.txt) is the one thing that lives only on
// the card: the Mac backs it up on each sync (GET) and puts it back on a fresh
// card (PUT, refused when the card already has one unless ?replace=1).
#define CHAT_PATH STORAGE_ROOT "/puffs/chat.txt"
#define CHAT_MAX  (256 * 1024)
static esp_err_t h_chat_get(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    FILE *f = fopen(CHAT_PATH, "rb");
    if (!f) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no chat history");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    char *buf = malloc(4096);
    size_t n;
    esp_err_t r = ESP_OK;
    while (buf && (n = fread(buf, 1, 4096, f)) > 0)
        if ((r = httpd_resp_send_chunk(req, buf, n)) != ESP_OK) break;
    fclose(f);
    free(buf);
    return r == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : r;
}

static esp_err_t h_chat_put(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    if (!storage_ready()) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no card");
    if (req->content_len > CHAT_MAX) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "too big");
    char v[4] = "";
    struct stat st;
    if (stat(CHAT_PATH, &st) == 0 && st.st_size > 0 && !(query_value(req, "replace", v, sizeof(v)) && v[0] == '1'))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "the card already has chat history (add ?replace=1)");
    FILE *f = fopen(CHAT_PATH ".part", "wb");
    if (!f) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "can't write");
    char *buf = malloc(4096);
    size_t left = req->content_len;
    bool ok = buf != NULL;
    while (ok && left) {
        int n = body_recv(req, buf, left < 4096 ? left : 4096);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0 || fwrite(buf, 1, n, f) != (size_t)n) ok = false;
        else left -= n;
    }
    free(buf);
    fclose(f);
    if (ok) { remove(CHAT_PATH); ok = rename(CHAT_PATH ".part", CHAT_PATH) == 0; }
    else remove(CHAT_PATH ".part");
    ESP_LOGI(TAG, "chat history %s (%u B)", ok ? "restored" : "NOT restored", (unsigned)req->content_len);
    return ok ? httpd_resp_sendstr(req, "{\"ok\":true}") : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write failed");
}

// POST /api/card: a weather card straight into the chat (the JSON of frame
// 'F'), to check how it looks without asking (tools/puffs_card.py).
static char *body_text(httpd_req_t *req, size_t max)   // the whole body, yours to free; NULL: answered with what's wrong
{
    if (req->content_len <= 0 || req->content_len > max) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "size"); return NULL; }
    char *b = heap_caps_malloc(req->content_len + 1, MALLOC_CAP_SPIRAM);
    if (!b) { httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "memory"); return NULL; }
    size_t got = 0;
    while (got < req->content_len) {
        int n = body_recv(req, b + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) break;
        got += n;
    }
    b[got] = 0;
    if (got == req->content_len) return b;
    heap_caps_free(b);
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "short");
    return NULL;
}
static esp_err_t h_card(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char *json = body_text(req, 8192);
    if (!json) return ESP_OK;
    nav_chat_card_preview(json);
    heap_caps_free(json);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}
#if CONFIG_PUFFS_VOICE_NOTES
// POST /api/vnote: what the Mac made of a voice note (vnotes.h). Signed only: it's someone's own words
static esp_err_t h_vnote(httpd_req_t *req)
{
    if (!sync_authorized_signed_only(req)) return ESP_OK;
    char *json = body_text(req, 20 * 1024);
    if (!json) return ESP_OK;
    bool ok = vnotes_from_mac(json);
    heap_caps_free(json);
    return ok ? httpd_resp_sendstr(req, "{\"ok\":true}") : httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "not a note");
}
#endif

// POST /api/musictest: one silent test of a music request, now (sonos_test.h). Signed only, and a signature works once
static esp_err_t h_musictest(httpd_req_t *req)
{
    if (!sync_authorized_signed_only(req)) return ESP_OK;
    char *msg = body_text(req, 1500), why[80], out[128];
    if (!msg) return ESP_OK;
    bool ok = sonos_test_begin(msg, why, sizeof(why));
    heap_caps_free(msg);
    snprintf(out, sizeof(out), "{\"ok\":%s,\"why\":\"%s\"}", ok ? "true" : "false", why);
    return httpd_resp_sendstr(req, out);
}
// POST /api/show with a screen name: opens it quietly (the guide's screenshots)
static esp_err_t h_show(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char what[160] = "";  // room for "m3000:stroke 400 233 70 233 220" and "drawgif:<a 4-line prompt>"
    int n = req->content_len > 0 && req->content_len < (int)sizeof(what) ? body_recv(req, what, req->content_len) : 0;
    what[n > 0 ? n : 0] = 0;
    // a setting, no test step: neither held back while someone uses Puffs nor counted as ours (that would hide a real slider move)
    if (!strncmp(what, REST_LEVEL_CMD, sizeof(REST_LEVEL_CMD) - 1))
        return nav_show(what) ? httpd_resp_sendstr(req, "{\"ok\":true}") : httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "day or night, 3 to 40");
    if (!strncmp(what, FIRST_ROOM_CMD, sizeof(FIRST_ROOM_CMD) - 1)) {   // a setting too
        bool kept;
        const char *no = first_room_cmd(what + sizeof(FIRST_ROOM_CMD) - 1, &kept);
        return no ? httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, no) : kept ? httpd_resp_sendstr(req, "{\"ok\":true}") :
               httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "in use, but not saved yet: tried again");
    }
    if (strstr(what, FIRST_ROOM_CMD)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "unknown screen");   // (inside another one: its name would be logged)
#if CONFIG_PUFFS_LIVE_VOICE
    if (!strcmp(what, "ownway 1") || !strcmp(what, "ownway 0")) {   // a setting too (live_kit.h)
        live_own_set(what[7] == '1');
        return httpd_resp_sendstr(req, "{\"ok\":true}");
    }
#endif
    // a real camera alert ("camera <id>", the Mac's poke) always goes through; everything else is a remote test step
    if (strncmp(what, "camera ", 7) && owner_guard_refuse(what)) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "the owner is using Puffs");
    if (strncmp(what, "camera ", 7)) use_log_test();   // (real use can be told from ours: 29 Dec)
    return nav_show(what) ? httpd_resp_sendstr(req, "{\"ok\":true}") : httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "unknown screen");
}

// GET /api/perf: the perf meter's result lines so far, one JSON object a line (perf.h);
// ?clear=1 empties the list after reading
static esp_err_t h_perf(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char v[4] = "";
    // ?probe=1 / ?probe=0: the margin rows in probe colours, to photograph (bottom line, 13 Dec)
    if (query_value(req, "probe", v, sizeof(v)) && (v[0] == '0' || v[0] == '1')) {
        bsp_display_lock(-1);
        board_margin_probe(v[0] == '1');
        bsp_display_unlock();
        ESP_LOGI(TAG, "margin probe %s", v[0] == '1' ? "on" : "off");
        v[0] = 0;
    }
    char *t = perf_take(query_value(req, "clear", v, sizeof(v)) && v[0] == '1');
    httpd_resp_set_type(req, "text/plain");
    esp_err_t r = httpd_resp_sendstr(req, t ? t : "");
    free(t);
    return r;
}

#if CONFIG_PUFFS_TEST_HOOKS
// POST /api/test: one command ("boot", "swipe up", "tap 233 233", "wake",
// "mics fake", "wifi_off 10", "show chat", ...), see test.c
static esp_err_t h_test(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char cmd[64] = "", reply[512];   // 512: "haptic info" (about 400 since the chip features)
    int n = req->content_len > 0 && req->content_len < (int)sizeof(cmd) ? body_recv(req, cmd, req->content_len) : 0;
    cmd[n > 0 ? n : 0] = 0;
    bool ok = test_command(cmd, reply, sizeof(reply));
    httpd_resp_set_type(req, "application/json");
    if (!ok) httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, reply);
}
// PUT /api/test/audio: 16 kHz mono 16-bit PCM, fed in place of the mics now
static esp_err_t h_test_audio(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    int16_t *buf = test_pcm_buffer();
    if (!buf) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    size_t want = req->content_len;
    if (want > TEST_PCM_MAX * 2) want = TEST_PCM_MAX * 2;
    size_t got = 0;
    while (got < want) {
        int k = body_recv(req, (char *)buf + got, want - got > 8192 ? 8192 : want - got);
        if (k == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (k <= 0) return ESP_FAIL;
        got += k;
    }
    test_pcm_start(got / 2);
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}
// PUT /api/test/play: 16 kHz mono PCM played on the speaker as it comes, the
// real mics recorded meanwhile; GET /api/test/record returns that recording
static esp_err_t h_test_play(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    int16_t *buf = test_play_buffer();
    if (!buf) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    size_t want = req->content_len, got = 0;
    if (want > test_play_max() * 2) want = test_play_max() * 2;
    while (got < want) {
        int k = body_recv(req, (char *)buf + got, want - got > 8192 ? 8192 : want - got);
        if (k == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (k <= 0) return ESP_FAIL;
        got += k;
    }
    if (!test_play_start(got / 2)) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}
static esp_err_t h_test_record(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    size_t n;
    const int16_t *r = test_record(&n);
    httpd_resp_set_type(req, "application/octet-stream");
    return httpd_resp_send(req, r ? (const char *)r : "", r ? n * 2 : 0);
}
// GET /api/test/state: what it's doing, as JSON
static esp_err_t h_test_state(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char *j = test_state_json();
    if (!j) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    httpd_resp_set_type(req, "application/json");
    esp_err_t e = httpd_resp_sendstr(req, j);
    free(j);
    return e;
}
#endif

// GET /api/screen: what's on the display now, as raw RGB565 (466x466,
// little-endian; X-Width / X-Height headers). tools/puffs_screen.py makes a PNG.
// The screen is drawn in one go when 434 KB fits in one block, else in strips
// of 120 rows, sent as it goes (10 Dec): an open chat often didn't leave that
// much ("no memory for the snapshot"). Strips can show a faint seam where a
// scaled image crosses one, so whole is better when it fits. Each strip is the screen and
// then the top layer (the Watching badge, the listening arc, the green dot)
// drawn into the same small buffer, so LVGL blends them itself.
#define SHOT_ROWS 120
static void shot_strip(lv_obj_t *scr, lv_draw_buf_t *buf, int32_t w, int32_t y0, int32_t rows)
{
    lv_area_t a = { 0, y0, w - 1, y0 + rows - 1 };
    lv_draw_buf_clear(buf, NULL);
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = buf;
    layer.buf_area = a;
    layer.color_format = LV_COLOR_FORMAT_RGB565;
    layer._clip_area = a;
    layer.phy_clip_area = a;
    lv_display_t *disp_old = lv_refr_get_disp_refreshing();
    lv_display_t *disp = lv_obj_get_display(scr);
    lv_layer_t *layer_old = disp->layer_head;
    disp->layer_head = &layer;
    lv_refr_set_disp_refreshing(disp);
    lv_obj_redraw(&layer, scr);
    lv_obj_redraw(&layer, lv_layer_top());
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    disp->layer_head = layer_old;
    lv_refr_set_disp_refreshing(disp_old);
}

// Each strip is drawn on LVGL's own task, the one that draws the same objects every frame, never on the asking task.
//The asker
// holds no display lock while it waits. false: LVGL didn't get to it in time (buf is no longer the caller's: it may
// still be drawn into)
typedef struct { lv_obj_t *scr; lv_draw_buf_t *buf; int32_t w, y, rows; SemaphoreHandle_t done; } strip_job_t;
static void strip_on_lvgl(void *arg)
{
    strip_job_t *j = arg;
    shot_strip(j->scr, j->buf, j->w, j->y, j->rows);
    xSemaphoreGive(j->done);
}
#define STRIP_WAIT_MS 10000
static bool shot_strip_lvgl(lv_obj_t *scr, lv_draw_buf_t *buf, int32_t w, int32_t y0, int32_t rows)
{
    static SemaphoreHandle_t done, one;   // one: a single strip job at a time (the shot, GET /api/screen, the CRC)
    static strip_job_t j;
    static volatile bool stuck;           // a strip that never came back: no more until a restart (j may still be read)
    if (!one && !(one = xSemaphoreCreateMutex())) return false;
    if (!done && !(done = xSemaphoreCreateBinary())) return false;
    // on false the buffer is never the caller's again: freed here, or once the late strip is done (29 Dec: the first shot of
    // a dark, napping screen timed out, no shot came till the next restart, and each try left its 112 KB)
    if (stuck && xSemaphoreTake(done, 0) == pdTRUE) { stuck = false; lv_draw_buf_destroy(j.buf); }
    if (stuck || xSemaphoreTake(one, pdMS_TO_TICKS(STRIP_WAIT_MS)) != pdTRUE) { lv_draw_buf_destroy(buf); return false; }
    j = (strip_job_t){ scr, buf, w, y0, rows, done };
    xSemaphoreTake(done, 0);
    bsp_display_lock(-1);
    lv_result_t r = lv_async_call(strip_on_lvgl, &j);
    bsp_display_unlock();
    bool ok = r == LV_RESULT_OK && xSemaphoreTake(done, pdMS_TO_TICKS(STRIP_WAIT_MS)) == pdTRUE;
    if (r == LV_RESULT_OK && !ok) { stuck = true; use_log("screenshot: a strip not drawn in %d s", STRIP_WAIT_MS / 1000); }
    else if (!ok) lv_draw_buf_destroy(buf);
    xSemaphoreGive(one);
    return ok;
}

// The same picture, sent to the bridge (23 Dec):
// the Mac can't open a connection to the keychain, so a screenshot asked for there rides on the
// /status check-in ({"shot": id}, like a staged build) and goes back as POST /shot/part, SHOT_PART_ROWS at a time.
// Only when asked, once per id, never at night.
#define SHOT_PART_ROWS 60
#define SHOT_STACK 6144   // nothing is built or drawn on it now (both on LVGL's task): measured in the log line
// 23 Dec: an update shows a screenshot of the screen it changed: the
// ask can name a screen; Puffs wakes (as a touch would: no sound, no buzz), opens it, takes the picture, goes home.
// Only these screens: never a perf command, a drawing, or the sound tests nav_show also takes. "drawtest" is the one
// drawing, and never a paid one: the sample GIF the Mac holds made into an animated drawing (draw_test_gif), its full
// screen loop taken once it's up, then closed (23 Dec, animated drawings: the bubble and the tile after, as "chat"
// and "gallery")
static const char *const SHOT_SCREENS[] = { "home", "pals", "gallery", "music", "chat", "settings", "apps", "alerts",
                                            "guide", "watching", "notes", "drawtest" };   // notes: voice notes' list only
// the last id taken, kept through a reset (RTC memory, not cleared at boot): an id is taken once, before its picture,
// and never again after a crash
#define SHOT_TAKEN_MAGIC 0x5307A4E1u
static RTC_NOINIT_ATTR long s_shot_done;
static RTC_NOINIT_ATTR uint32_t s_shot_magic;
static volatile bool s_shot_busy;
static char s_shot_screen[12];
static bool shot_screen_ok(const char *s)
{
    for (size_t i = 0; i < sizeof(SHOT_SCREENS) / sizeof(SHOT_SCREENS[0]); i++)
        if (!strcmp(s, SHOT_SCREENS[i])) return true;
    return false;
}
// A screen opened on LVGL's own task, as a tap opens it, and waited for (no display lock held here meanwhile)
typedef struct { const char *what; bool ok; SemaphoreHandle_t done; } nav_job_t;
static void nav_on_lvgl(void *arg)
{
    nav_job_t *j = arg;
    j->ok = nav_show(j->what);
    xSemaphoreGive(j->done);
}
static bool nav_show_lvgl(const char *what)
{
    static nav_job_t j;
    static volatile bool stuck;           // never came back: j may still be read, so no more until a restart
    if (stuck || (!j.done && !(j.done = xSemaphoreCreateBinary()))) return false;
    j.what = what;
    j.ok = false;
    xSemaphoreTake(j.done, 0);
    bsp_display_lock(-1);
    lv_result_t r = lv_async_call(nav_on_lvgl, &j);
    bsp_display_unlock();
    if (r != LV_RESULT_OK) return false;
    if (xSemaphoreTake(j.done, pdMS_TO_TICKS(STRIP_WAIT_MS)) != pdTRUE) { stuck = true; return false; }
    return j.ok;
}

static void shot_task(void *arg)
{
    long id = (long)(intptr_t)arg;
    bool moved = false;
    bool drawtest = !strcmp(s_shot_screen, "drawtest");
    if (drawtest) {
        nav_show("awake");
        bool up = false;
        if (draw_test_gif("a dancing fox"))
            for (int t = 0; t < 200 && !(up = cam_alert_showing()); t++) vTaskDelay(pdMS_TO_TICKS(1000));   // drawn, then revealed (23 Dec: the fox's 9 frames took 84 s)
        if (up) vTaskDelay(pdMS_TO_TICKS(2500));   // its frames looping
        ESP_LOGI(TAG, "screenshot: the drawing test %s", up ? "is full screen" : "never came up");
    } else if (s_shot_screen[0]) {
        nav_show("awake");                    // the screen on, as a touch (it stays a while)
        vTaskDelay(pdMS_TO_TICKS(1500));      // out of rest: the home face is back
        // always opened, home too (woken, it showed the Music page, not the face); settled after. Opened on
        // LVGL's task, as a tap opens it: building Settings on this small stack is what overflowed it
        moved = nav_show_lvgl(s_shot_screen) && strcmp(s_shot_screen, "home");
        vTaskDelay(pdMS_TO_TICKS(1200));
    }
    bsp_display_lock(-1);
    lv_obj_t *scr = lv_screen_active();
    int32_t w = lv_obj_get_width(scr), h = lv_obj_get_height(scr);
    bsp_display_unlock();
    sprites_hold(SPRITES_HOLD_SHOT, true);   // one face frame for every strip, the Faces preview's too (released below)
    vTaskDelay(pdMS_TO_TICKS(120));   // the frame in flight lands first
    lv_draw_buf_t *buf = lv_draw_buf_create(w, SHOT_PART_ROWS, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    int64_t t0 = esp_timer_get_time();
    bool ok = buf != NULL;
    char path[112], out[64];
    bool drawn = true;
    for (int32_t y = 0; ok && y < h; y += SHOT_PART_ROWS) {
        int32_t rows = h - y < SHOT_PART_ROWS ? h - y : SHOT_PART_ROWS;
        sprites_hold(SPRITES_HOLD_SHOT, true);   // re-armed per strip: the hold ends by itself 3 s after the last (shot_hold_logic.h)
        if (!(ok = drawn = shot_strip_lvgl(scr, buf, w, y, rows))) break;   // one strip at a time: the screen keeps drawing in between
        snprintf(path, sizeof(path), "/shot/part?id=%ld&y=%d&rows=%d&w=%d&h=%d&stride=%d", id, (int)y, (int)rows,
                 (int)w, (int)h, (int)buf->header.stride);
        ok = watch_post_bin(path, buf->data, (int)(buf->header.stride * rows), out, sizeof(out), 8000) >= 0;
    }
    if (buf && drawn) lv_draw_buf_destroy(buf);
    sprites_hold(SPRITES_HOLD_SHOT, false);
    if (moved) nav_show_lvgl("home");
    if (drawtest) {   // the loop seen: closed, as a swipe would
        bsp_display_lock(-1);
        cam_alert_close();
        bsp_display_unlock();
    }
    ESP_LOGI(TAG, "screenshot %ld to the Mac: %s in %d ms", id, ok ? "sent" : buf ? "not sent" : "no memory",
             (int)((esp_timer_get_time() - t0) / 1000));
    use_log("screenshot: %s, shot stack left %u of %d", ok ? "sent" : "not sent", (unsigned)uxTaskGetStackHighWaterMark(NULL), SHOT_STACK);
    s_shot_busy = false;
    vTaskDelete(NULL);
}

void sync_shot_wanted(long id, const char *screen)
{
    if (s_shot_magic != SHOT_TAKEN_MAGIC) { s_shot_done = -1; s_shot_magic = SHOT_TAKEN_MAGIC; }   // first boot after power-up
    if (id == s_shot_done || s_shot_busy || watch_is_night()) return;
    s_shot_done = id;   // taken now, before anything is drawn
    snprintf(s_shot_screen, sizeof(s_shot_screen), "%s", screen && shot_screen_ok(screen) ? screen : "");
    s_shot_busy = true;
    if (xTaskCreate(shot_task, "shot", SHOT_STACK, (void *)(intptr_t)id, 3, NULL) != pdPASS) s_shot_busy = false;
}

static esp_err_t h_screen(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char fbq[4];
    if (query_value(req, "fb", fbq, sizeof(fbq)) && fbq[0] == '1') {   // what was flushed (fbtrace.h)
        const uint16_t *fb = fbtrace_buf();
        if (!fb) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "fbtrace is off");
        httpd_resp_set_type(req, "application/octet-stream");
        httpd_resp_set_hdr(req, "X-Width", "466");
        httpd_resp_set_hdr(req, "X-Height", "466");
        httpd_resp_set_hdr(req, "X-Stride", "932");
        httpd_resp_set_hdr(req, "X-Source", "flushed");
        esp_err_t r = ESP_OK;
        for (int y = 0; y < 466 && r == ESP_OK; y += 64) {   // sent as it is: it's only ever written by the flush
            int rows = 466 - y < 64 ? 466 - y : 64;
            r = httpd_resp_send_chunk(req, (const char *)(fb + (size_t)y * 466), (ssize_t)rows * 932);
        }
        return r == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : r;
    }
    if (pwrsleep_light_on()) {   // dark and napping, nothing is drawn: the screen on first, as a touch
        nav_show("awake");
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
    bsp_display_lock(-1);
    lv_obj_t *scr = lv_screen_active();
    int32_t w = lv_obj_get_width(scr), h = lv_obj_get_height(scr);
    bsp_display_unlock();
    // Always in strips (29 Dec: the whole screen in one piece was asked for first; refused, it gave the memory reserve away)
    lv_draw_buf_t *buf = lv_draw_buf_create(w, SHOT_ROWS, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    if (!buf) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory for the snapshot");
    char ws[8], hs[8], st[8];
    snprintf(ws, sizeof(ws), "%d", (int)w);
    snprintf(hs, sizeof(hs), "%d", (int)h);
    snprintf(st, sizeof(st), "%d", (int)buf->header.stride);
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "X-Width", ws);
    httpd_resp_set_hdr(req, "X-Height", hs);
    httpd_resp_set_hdr(req, "X-Stride", st);
    int64_t t0 = esp_timer_get_time();
    esp_err_t r = ESP_OK;
    sprites_hold(SPRITES_HOLD_SHOT, true);   // one face frame for every strip, as the check-in's screenshot
    vTaskDelay(pdMS_TO_TICKS(120));          // the frame in flight lands first
    for (int32_t y = 0; y < h && r == ESP_OK; y += SHOT_ROWS) {
        int32_t rows = h - y < SHOT_ROWS ? h - y : SHOT_ROWS;
        sprites_hold(SPRITES_HOLD_SHOT, true);
        if (!shot_strip_lvgl(scr, buf, w, y, rows)) { r = ESP_FAIL; buf = NULL; break; }   // one strip at a time
        r = httpd_resp_send_chunk(req, (const char *)buf->data, (ssize_t)buf->header.stride * rows);
    }
    sprites_hold(SPRITES_HOLD_SHOT, false);
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, NULL, 0);
    if (buf) lv_draw_buf_destroy(buf);
    ESP_LOGI(TAG, "screenshot: %dx%d in %d ms", (int)w, (int)h, (int)((esp_timer_get_time() - t0) / 1000));
    return r;
}

// Perf runs over USB: the screen as GET /api/screen draws it, 120 rows at a time, as a
// CRC-32 of its pixels (two builds that draw the same picture give the same number); row,
// when given, also gets each row's bytes (y, 2 bytes a pixel).
uint32_t sync_screen_crc(void (*row)(const uint8_t *px, int y, int bytes), int *wo, int *ho)
{
    bsp_display_lock(-1);
    lv_obj_t *scr = lv_screen_active();
    int32_t w = lv_obj_get_width(scr), h = lv_obj_get_height(scr);
    bsp_display_unlock();
    if (wo) *wo = w;
    if (ho) *ho = h;
    lv_draw_buf_t *buf = lv_draw_buf_create(w, SHOT_ROWS, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    if (!buf) return 0;
    uint32_t crc = 0;
    for (int32_t y = 0; y < h; y += SHOT_ROWS) {
        int32_t rows = h - y < SHOT_ROWS ? h - y : SHOT_ROWS;
        if (!shot_strip_lvgl(scr, buf, w, y, rows)) return 0;   // buf kept: it may still be drawn into
        for (int32_t r = 0; r < rows; r++) {
            const uint8_t *px = buf->data + (size_t)r * buf->header.stride;
            crc = esp_crc32_le(crc, px, (uint32_t)w * 2);
            if (row) row(px, y + r, w * 2);
        }
    }
    lv_draw_buf_destroy(buf);
    return crc;
}

static void start_server(void)
{
    if (s_server) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;   // its stack in PSRAM: internal RAM is tight
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.stack_size = 10240;   // the screenshot renders the screen in this task: the weather card's gradients overflowed 6 KB (10 Dec)
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 32;   // (+ /api/homekey, 22 Dec)
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "http server failed to start");
        return;
    }
    const httpd_uri_t uris[] = {
        { .uri = "/api/status",  .method = HTTP_GET,    .handler = h_status },
        { .uri = "/api/files",   .method = HTTP_GET,    .handler = h_list },
        { .uri = "/api/files/*", .method = HTTP_GET,    .handler = h_get },
        { .uri = "/api/files/*", .method = HTTP_DELETE, .handler = h_delete },
        { .uri = "/api/time",    .method = HTTP_POST,   .handler = h_time },
        { .uri = "/api/sync",    .method = HTTP_POST,   .handler = h_sync },
        { .uri = "/api/homekey", .method = HTTP_POST,   .handler = h_homekey },
        { .uri = "/api/chat",    .method = HTTP_GET,    .handler = h_chat_get },
        { .uri = "/api/chat",    .method = HTTP_PUT,    .handler = h_chat_put },
        { .uri = "/api/sprites",   .method = HTTP_GET,  .handler = h_sprite_list },
        { .uri = "/api/sprites-retire", .method = HTTP_POST, .handler = h_sprite_retire },
        { .uri = "/api/sprites/*", .method = HTTP_PUT,  .handler = h_sprite_put },
        { .uri = "/api/sprites/*", .method = HTTP_POST, .handler = h_sprite_commit },
        { .uri = "/api/wake/choice", .method = HTTP_POST, .handler = h_wake_choice },
        { .uri = "/api/wake/*",    .method = HTTP_PUT,  .handler = h_wake_put },
        { .uri = "/api/pictures",   .method = HTTP_GET, .handler = h_pictures },
        { .uri = "/api/pictures/*", .method = HTTP_GET, .handler = h_picture },
        { .uri = "/api/screen",    .method = HTTP_GET,  .handler = h_screen },
        { .uri = "/api/card",      .method = HTTP_POST, .handler = h_card },
        { .uri = "/api/show",      .method = HTTP_POST, .handler = h_show },
#if CONFIG_PUFFS_VOICE_NOTES
        { .uri = "/api/vnote",     .method = HTTP_POST, .handler = h_vnote },
#endif
        { .uri = "/api/musictest", .method = HTTP_POST, .handler = h_musictest },
        { .uri = "/api/perf",      .method = HTTP_GET,  .handler = h_perf },
        { .uri = "/api/ota",       .method = HTTP_GET,  .handler = ota_get_handler },   // what runs (flashing is fetched: ota.c)
#if CONFIG_PUFFS_TEST_HOOKS
        { .uri = "/api/test",       .method = HTTP_POST, .handler = h_test },
        { .uri = "/api/test/audio", .method = HTTP_PUT,  .handler = h_test_audio },
        { .uri = "/api/test/state", .method = HTTP_GET,  .handler = h_test_state },
        { .uri = "/api/test/play",  .method = HTTP_PUT,  .handler = h_test_play },
        { .uri = "/api/test/record", .method = HTTP_GET, .handler = h_test_record },
#endif
    };
    for (int i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) httpd_register_uri_handler(s_server, &uris[i]);
    ESP_LOGI(TAG, "sync server up at http://%s.local", CONFIG_PUFFS_HOSTNAME);
}

static void stop_server(void)
{
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
    }
}

// Internet time whenever Wi-Fi is up; it also sets the RTC for next boot.
static void sntp_synced(struct timeval *tv)
{
    wallclock_set(tv->tv_sec);
    ESP_LOGI(TAG, "time set from the internet");
}
static void start_sntp(void)
{
    static bool started;
    if (started) return;
    started = true;
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    sntp_set_time_sync_notification_cb(sntp_synced);
    esp_sntp_init();
}

static volatile int s_rssi_min;
static void rssi_seen(int rssi) { if (rssi && (!s_rssi_min || rssi < s_rssi_min)) s_rssi_min = rssi; }
void sync_rssi_min_begin(void) { s_rssi_min = 0; }
int sync_rssi_min(void) { return s_rssi_min; }

char sync_ap(void)
{
    wifi_ap_record_t ap;
    return s_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap_label(ap.bssid) : '-';
}
int sync_rssi(void)
{
    wifi_ap_record_t ap;
    int r = s_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
    rssi_seen(r);
    return r;
}

// The boot join's quick scan (28 Dec): home's known channels only, before the first connect of this Wi-Fi start.
// True: started (SCAN_DONE joins); false: join as before (away, roaming off, plain fallback, no channels known).
// Weak or nothing heard (roam_full_wanted): one full all-channel pass, then a confirm scan of only the channels it
// heard home on, merged best-of-two (roam_boot_next; was two full passes, ~2.2 s each).

static bool boot_scan(uint16_t chans, int dwell)
{
    wifi_scan_config_t sc = { .ssid = (uint8_t *)CONFIG_PUFFS_WIFI_SSID, .show_hidden = false,
                              .scan_type = WIFI_SCAN_TYPE_ACTIVE,
                              .scan_time.active = { .min = dwell * 5 / 6, .max = dwell },
                              .channel_bitmap.ghz_2_channels = chans };   // 0: every channel
    s_scan_t0 = esp_timer_get_time() / 1000;
    s_boot_scanning = esp_wifi_scan_start(&sc, false) == ESP_OK;
    return s_boot_scanning;
}

static bool boot_scan_start(bool first)
{
    s_boot_path = -1;
    s_boot_k = 0;
    s_boot_scan_ms = 0;
    s_boot_stage = 0;
    s_boot_full_ch = 0;
    memset(s_boot_m, 0, sizeof(s_boot_m));
    s_boot_scanning = false;
    if (s_net != 0 || s_roam_off || s_full_fails >= ROAM_FULL_FAILS) return false;
    s_home_chans = roam_chans_restore(s_home_chans, &s_chans_keep);   // after an install: the no-init copy
    uint16_t chans = roam_known_chans();
    uint64_t now_rtc = esp_rtc_get_time_us();
    int64_t gap = s_home_seen_rtc && now_rtc >= s_home_seen_rtc ? (int64_t)((now_rtc - s_home_seen_rtc) / 1000) : -1;
    s_boot_sticky = roam_boot_sticky(first, esp_reset_reason() == ESP_RST_DEEPSLEEP, gap);
    s_boot_stage = roam_boot_first_stage(chans);   // none known (a power-on): straight to the full pass
    bool ok = s_boot_stage ? boot_scan(0, ROAM_FULL_DWELL_MS) : boot_scan(chans, ROAM_QUICK_DWELL_MS);
    if (!ok) use_log("wifi: boot scan didn't start (%s): the every-channel join", s_boot_stage ? "full" : "quick");
    return ok;
}

// Its answers: join the strongest home AP heard (or the last one, sticky and within ROAM_BOOT_KEEP_DB), straight to
// its address and channel; nothing heard by any pass: the every-channel join by signal.
// The event task's long log lines, built one at a time: that task alone runs wifi_event. In PSRAM and not on its stack,
// which had 656 of 3584 bytes left (28 Dec: the boot join's lines had grown it). boot_scan_done stays out of line, or
// its locals sit on the stack under every other event too.
static EXT_RAM_BSS_ATTR char s_evt_line[240];

static void __attribute__((noinline)) boot_scan_done(void)
{
    s_boot_scanning = false;
    int64_t now = esp_timer_get_time() / 1000;
    s_boot_scan_ms += (int)(now - s_scan_t0);
    static EXT_RAM_BSS_ATTR wifi_ap_record_t rec[8];   // (PSRAM: no internal RAM)
    uint16_t total = 0;
    esp_wifi_scan_get_ap_num(&total);
    uint16_t k = sizeof(rec) / sizeof(rec[0]);
    esp_err_t err = esp_wifi_scan_get_ap_records(&k, rec);
    if (err != ESP_OK) k = 0;
    esp_wifi_clear_ap_list();
    uint16_t heard_ch = 0;
    char pl[8];
    uint8_t pc[8], pa[8];
    int8_t pr[8];
    int pk = 0;
    for (int i = 0; i < k; i++) {
        if (strcmp((const char *)rec[i].ssid, CONFIG_PUFFS_WIFI_SSID)) continue;
        char l = ap_label(rec[i].bssid);
        if (l == '?') continue;
        int x = l - 'A';
        pl[pk] = l; pc[pk] = rec[i].primary; pr[pk] = rec[i].rssi; pa[pk++] = ap_addrs(l);
        if (!s_boot_m[x] || rec[i].rssi > s_boot_m[x]) {
            s_boot_m[x] = rec[i].rssi;
            s_heard[x] = (roam_heard_t){ .rssi = rec[i].rssi, .ch = rec[i].primary, .at = now };
            memcpy(s_ap_bssid[x], rec[i].bssid, 6);   // the loudest address of that access point: the one joined
        }
        if (rec[i].primary >= 1 && rec[i].primary <= 14) heard_ch |= (uint16_t)(1u << rec[i].primary);
    }
    {   // each pass, always (28 Dec: a boot with no heard list told nothing)
        roam_boot_pass_text(s_evt_line, sizeof(s_evt_line), s_boot_stage, (int)(now - s_scan_t0), pl, pc, pr, pa, pk, (int)err, total);
        use_log("%s", s_evt_line);
    }
    if (s_boot_stage == 0) s_home_chans = roam_chans_learn(s_home_chans, heard_ch, false);
    else s_boot_full_ch |= heard_ch;
    if (s_enabled && s_net == 0) {
        bool weak = !s_talk_on && s_boot_stage == ROAM_BOOT_QUICK && roam_full_wanted(s_boot_m, ap_n(), 0, ROAM_LOOK_BOOT);
        uint16_t chans = 0;
        int dwell = 0;
        int next = roam_boot_next(s_boot_stage, weak, s_boot_full_ch, &chans, &dwell);
        if (next > 0) {
            s_boot_stage = next;
            if (boot_scan(chans, dwell)) return;   // the full pass, or its confirm (SCAN_DONE comes back here)
        }
    }
    // one full pass can miss a beacon: the boot only adds channels now (the looks' two full passes still replace them)
    if (s_boot_stage > ROAM_BOOT_QUICK) s_home_chans = roam_chans_learn(s_home_chans, s_boot_full_ch, false);
    chans_keep();
    int last = roam_fast_targets(s_last_bssid) ? roam_ap_find(&s_aps, s_last_bssid) : -1;
    roam_boot_path_t path;
    int best = roam_boot_pick(s_boot_m, ap_n(), last, s_boot_sticky, &path);
    if (best >= 0 && s_boot_stage > 0 && path != BOOT_PATH_FAST_LAST) path = BOOT_PATH_FULL_SCAN;
    s_boot_k = 0;
    for (int x = 0; x < ap_n() && x < ROAM_AP_MAX; x++)
        if (s_boot_m[x]) { s_boot_lab[s_boot_k] = (char)('A' + x); s_boot_ch[s_boot_k] = s_heard[x].ch; s_boot_rs[s_boot_k++] = s_boot_m[x]; }
    if (best < 0) {   // nothing heard: every channel, the strongest (the join as before)
        s_boot_k = -1;
        s_boot_path = BOOT_PATH_ALL_CHANNEL;
        s_last_ch = 0;
        use_net(0);
    } else {
        join_at(s_ap_bssid[best], s_heard[best].ch);
        s_join = JOIN_BOOT_PICK;
        s_boot_path = path;
    }
    if (s_enabled) esp_wifi_connect();
}

// A join's split times, in battery.log on its line: from when Wi-Fi was let go (by us, or lost) to off the old one, joined, address
static int64_t s_let_go, s_off_at, s_on_at;   // ms; 0: not yet
static void let_go_now(void) { s_let_go = esp_timer_get_time() / 1000; }

// From the one it is on (rssi: now) to the one a look found: its line, then the disconnect whose event joins that one. In a talk this runs
// on the esp_timer task (3.5 KB of stack): nothing here may write the card
static void __attribute__((noinline)) move_to(int best, int rssi)
{
    const int64_t now = esp_timer_get_time() / 1000;
    wifi_ap_record_t ap;
    const char a = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap_label(ap.bssid) : '?', b = (char)('A' + best);
    char res[24];
    snprintf(res, sizeof(res), "moved AP %c\u2192%c", a, b);
    roam_look_line(res);
    s_move_from = a;
    s_move_to = b;
    static EXT_RAM_BSS_ATTR int64_t moves[ROAM_MOVES_N];
    use_log("wifi: moving from AP %c (%d dBm) to AP %c (%d dBm, channel %d), %d in the last hour", a, rssi, b, s_heard[best].rssi,
            s_heard[best].ch, roam_moves_hour(moves, now));   // to battery.log too (labels and dBm only)
    join_at(s_ap_bssid[best], s_heard[best].ch);
    s_roam_bssid = true;   // cleared at the next disconnect: later joins go by signal again
    s_roam_moving = true;
    roam_guard_moved(&s_rguard);
    s_moved_at = now;
    let_go_now();
    esp_wifi_disconnect();   // DISCONNECTED reconnects, to that one
}

// lwIP's task, as the router has confirmed an address: two questions to the network, 1 s in all, whether someone else uses it. Not when it
// is the one Puffs had here moments ago: a talk would be silent meanwhile
static volatile uint32_t s_my_addr, s_my_addr_lost;   // on home's Wi-Fi (0: none); ms, when its join was lost
int64_t sync_lost_at(void) { return s_my_addr_lost; }   // (one 32-bit read: 49 days)
err_t __real_acd_start(struct netif *netif, struct acd *acd, ip4_addr_t ip);
err_t __wrap_acd_start(struct netif *netif, struct acd *acd, ip4_addr_t ip)
{
    if (!acd->acd_conflict_callback || !roam_same_address(s_net == 0, s_my_addr, ip.addr, s_my_addr_lost, (uint32_t)(esp_timer_get_time() / 1000)))
        return __real_acd_start(netif, acd, ip);
    acd->acd_conflict_callback(netif, ACD_IP_OK);
    return ERR_OK;
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    static int64_t join_t0;   // Wi-Fi start, until the first IP: the boot join's time in battery.log
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        join_t0 = esp_timer_get_time() / 1000;
        bool first = !s_started_once;
        s_started_once = true;
        if (boot_scan_start(first)) return;   // SCAN_DONE joins (boot_scan_done)
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *de = data;
        if (s_connected) {
            storage_event("wifi: lost (reason %d)", de->reason);
            s_off_at = esp_timer_get_time() / 1000;
            s_my_addr_lost = (uint32_t)s_off_at;
            s_on_at = 0;
            if (!s_roam_moving || !s_let_go) s_let_go = s_off_at;
            // why, how strong and which one (a label): a loss used to leave no reason in battery.log
            use_log("wifi: off AP %c, %d dBm (reason %d%s)", ap_label(de->bssid), de->rssi, de->reason, s_roam_moving ? ", our move" : "");
        }
        else if (s_net == 0 && !s_roam_moving) {   // a join that failed: which one and why (labels, reason codes only)
            static int64_t join_note;
            static int join_fails;
            join_fails++;
            char l = ap_label(de->bssid);
            storage_event("wifi: join failed at AP %c, %d dBm (reason %d, %s join)", l, de->rssi, de->reason, JOIN_NAME[s_join]);
            if (roam_note_due(&join_note, esp_timer_get_time() / 1000)) {   // battery.log: every 2 min at most, with a count
                use_log("wifi: join failed at AP %c, %d dBm (reason %d, %s join; %d failed since the last line)", l, de->rssi,
                        de->reason, JOIN_NAME[s_join], join_fails);
                join_fails = 0;
            }
        }
        sync_bridge_forget();   // a new join may be another network, or the Mac on another address
        s_mac_last = -1;
        bool was = s_connected;
        const bool ours = s_roam_moving;
        if (!was) s_boot_path = -1;   // the boot scan's pick didn't answer: the boot line names the join that does
        s_connected = false;
        if (s_roam_moving) {
            s_roam_moving = false;   // our own disconnect for the move: join the chosen one (its config is set)
        } else if (s_net == 0 && (s_roam_bssid || (!was && s_join != JOIN_PLAIN))) {
            // a move done or failed, or a join of the new kind that failed: the next join is chosen again
            if (s_roam_bssid && !was && s_move_to)   // the chosen one never answered: back by signal (most likely the old one)
                use_log("wifi: the move AP %c\u2192%c failed: joining the strongest again", s_move_from, s_move_to);
            if (s_roam_bssid) s_move_to = 0;
            if (!was && s_join == JOIN_ALL_BY_SIGNAL && ++s_full_fails == ROAM_FULL_FAILS)
                storage_event("wifi: the strongest-first join failed twice: the plain join");
            if (!was && s_join == JOIN_FAST_CHANNEL) s_last_ch = 0;   // its channel didn't answer: every channel
            if (!was && s_join == JOIN_BOOT_PICK) s_last_ch = 0;      // the boot scan's pick didn't answer: likewise
            int f = s_fails;
            use_net(0);
            s_fails = f;
        } else if (s_net == 0 && roam_rejoin_by_signal(was, s_last_rssi, s_join, s_roam_off, s_full_fails)) {
            // lost on a weak signal: the strongest over every channel, not the old one's channel (27 Dec)
            use_log("wifi: lost at AP %c (%d dBm): rejoining the strongest", s_cur_ap, s_last_rssi);
            s_last_ch = 0;
            int f = s_fails;
            use_net(0);
            s_fails = f;
        }
        if (!s_talk_on) ui_status_wifi(false);
        stop_server();
        if (have_away() && ++s_fails >= NET_TRIES) {
            use_net(!s_net);
            storage_event("wifi: trying the %s network", s_net ? "away" : "home");
        }
        if (s_drop_until) return;                 // (a practice drop: sync_talk_tick joins again)
        if (was && !ours && s_enabled && talk_rejoin()) return;   // lost in a talk: its scan joins
        if (s_enabled) esp_wifi_connect();   // keep trying while enabled
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        s_on_at = esp_timer_get_time() / 1000;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        uint16_t n = 0;
        esp_wifi_scan_get_ap_num(&n);
        if (s_boot_scanning) { boot_scan_done(); return; }   // the boot join's quick scan
        if (s_talk_scanning) { talk_look_done(); return; }
        if (s_roam_scanning) {   // the weak-signal look (roam_tick): move to one ROAM_BETTER_DB stronger, else stay
            if (look_busy() || ota_pulling() || draw_busy() || camplay_busy()) {   // something started meanwhile: no second scan and no move
                s_roam_scanning = false;
                esp_wifi_clear_ap_list();
                roam_look_line("stopped (busy)");
                return;
            }
            int64_t now = esp_timer_get_time() / 1000;
            bool full = s_look_full || s_look_stage == 1;   // this scan: every channel
            s_look_scans++;
            s_look_scan_ms += (int)(now - s_scan_t0);
            static wifi_ap_record_t rec[6];       // home's, strongest first
            static EXT_RAM_BSS_ATTR wifi_ap_record_t all[20];   // everything heard (PSRAM: no internal RAM)
            uint16_t ka = sizeof(all) / sizeof(all[0]);
            if (esp_wifi_scan_get_ap_records(&ka, all) != ESP_OK) ka = 0;
            esp_wifi_clear_ap_list();   // (past 20: let go)
            uint16_t k = 0;
            int others = 0, best_other = 0;
            for (int i = 0; i < ka; i++) {
                if (!strcmp((const char *)all[i].ssid, CONFIG_PUFFS_WIFI_SSID)) {
                    if (k < sizeof(rec) / sizeof(rec[0])) rec[k++] = all[i];
                } else {
                    if (!others || all[i].rssi > best_other) best_other = all[i].rssi;
                    others++;
                }
            }
            if (s_look_stage != 2 || s_look_kind != LOOK_MOVING) {   // what it heard: home's by label, channel and dBm, the others as a count and the loudest (no names)
                char lab[6];
                uint8_t ch[6];
                int8_t rs[6];
                uint8_t na[6];
                for (int i = 0; i < k; i++) { lab[i] = ap_label(rec[i].bssid); ch[i] = rec[i].primary; rs[i] = rec[i].rssi; na[i] = ap_addrs(lab[i]); }
                roam_heard_line2(s_evt_line, sizeof(s_evt_line), lab, ch, rs, na, k, others, best_other);
                use_log("%s", s_evt_line);
            }
            int8_t *ps = s_look_stage == 2 || s_look_stage == 4 ? s_scan2 : s_scan1;
            uint16_t heard_ch = 0;
            for (int i = 0; i < k; i++) {
                char l = ap_label(rec[i].bssid);   // what each one sounds like, and where
                if (rec[i].primary >= 1 && rec[i].primary <= 14) heard_ch |= (uint16_t)(1u << rec[i].primary);
                if (l == '?') continue;
                s_heard[l - 'A'] = (roam_heard_t){ .rssi = rec[i].rssi, .ch = rec[i].primary, .at = now };
                if (!ps[l - 'A'] || rec[i].rssi > ps[l - 'A']) { ps[l - 'A'] = rec[i].rssi; memcpy(s_ap_bssid[l - 'A'], rec[i].bssid, 6); }
            }
            if (s_look_stage == 3) s_look_full_ch = heard_ch;   // the two full passes together replace the known ones
            else if (s_look_stage == 4) s_home_chans = roam_chans_learn(s_home_chans, s_look_full_ch | heard_ch, true);
            else s_home_chans = roam_chans_learn(s_home_chans, heard_ch, full);
            if (s_look_stage == 0 && !full && s_net == 0 && s_connected && !look_busy() &&
                roam_full_wanted(s_scan1, ap_n(), roam_avg_get(&s_avg), s_look_kind)) {
                // weak (or nothing) on home's known channels, after a stop: two full passes
                s_look_stage = 3;
                s_look_full2 = true;
                s_look_full_ch = 0;
                memset(s_scan1, 0, sizeof(s_scan1));
                memset(s_scan2, 0, sizeof(s_scan2));
                if (roam_scan_full()) return;   // s_roam_scanning stays set
                s_roam_scanning = false;
                roam_look_line("failed");
                return;
            }
            if (s_look_stage == 3) {   // the second full pass, unless something started meanwhile
                if (s_net == 0 && s_connected && !look_busy()) {
                    s_look_stage = 4;
                    if (roam_scan_full()) return;
                }
                s_roam_scanning = false;
                roam_look_line("stopped (busy)");
                return;
            }
            if (s_look_stage == 0 && !full && !k) {   // home's channels heard no home AP: every channel, once
                if (s_look_kind == LOOK_MOVING) {   // carried it asks again in 5 s: never every channel
                    s_roam_scanning = false;
                    roam_look_line("none heard");
                    return;
                }
                s_look_stage = 1;
                s_look_fell_back = true;
                memset(s_scan1, 0, sizeof(s_scan1));
                if (s_net == 0 && s_connected && roam_scan(0)) return;   // s_roam_scanning stays set
                s_roam_scanning = false;
                roam_look_line("failed");
                return;
            }
            wifi_ap_record_t cur;
            if (s_net != 0 || !s_connected || esp_wifi_sta_get_ap_info(&cur) != ESP_OK) { s_roam_scanning = false; roam_look_line("failed"); return; }
            int avg = roam_avg_get(&s_avg);
            if (!avg) avg = cur.rssi;
            char a = ap_label(cur.bssid);
            int ci = a == '?' ? -1 : a - 'A';
            const bool mv = s_look_kind == LOOK_MOVING;   // carried: against the signal right now, 5 dB
            // staying put: two scans averaged, 5 dB (28 Dec; since 31 Dec the routine look too: at -76 it stayed beside one at -67,
            // 8 dB in the first scan and a little less in the second)
            const bool still = !mv;
            if (s_look_stage != 2 && s_look_stage != 4) {   // the second quick scan: after a stop always, else when this one shows one better
                bool again = still ? k > 0 : (mv ? roam_pick_moving(s_scan1, s_scan1, ap_n(), ci, cur.rssi, s_moved_at, now) : roam_pick2(s_scan1, s_scan1, ap_n(), ci, avg, false)) >= 0;
                if (again) {
                    s_look_stage = 2;
                    if (roam_scan(roam_known_chans())) return;   // s_roam_scanning stays set
                }
            }
            s_roam_scanning = false;
            int best = mv ? roam_pick_moving(s_scan1, s_scan2, ap_n(), ci, cur.rssi, s_moved_at, now) : roam_pick2(s_scan1, s_scan2, ap_n(), ci, avg, still);
            if (best >= 0 && uploading() && !s_roam_pre_upload) {   // 27 Dec: never a move mid face upload
                use_log("wifi: weak at AP %c (%d dBm), a face upload in progress: no move", a, cur.rssi);
                char res[32];
                snprintf(res, sizeof(res), "stayed AP %c (upload)", a);
                roam_look_line(res);
                return;
            }
            if (best >= 0 && !mv && s_look_kind != LOOK_AFTER_MOVING && !roam_rest_move_ok(s_moved_at, now)) {
                char res[40];
                snprintf(res, sizeof(res), "stayed AP %c (moved %d min ago)", a, (int)((now - s_moved_at) / 60000));
                roam_look_line(res);
                return;
            }
            int64_t since = s_hold_since;
            if (best >= 0 && !s_roam_pre_upload && roam_hold(&since, roam_in_hand(), cur.rssi, now)) {   // touched meanwhile: asked again at the next tick
                char res[32];
                snprintf(res, sizeof(res), "stayed AP %c (in use)", a);
                roam_look_line(res);
                if (s_look_kind == LOOK_AFTER_MOVING) s_mv.after_done = 0;
                return;
            }
            if (best < 0) {
                char res[24];
                snprintf(res, sizeof(res), "stayed AP %c", a);
                roam_look_line(res);
                // a look every 5 s while carried: its "none better" line at most every ROAM_NOTE_GAP_MS
                if ((s_look_kind == LOOK_MOVING || s_look_kind == LOOK_AFTER_MOVING) && !roam_note_due(&s_none_note, now)) return;
                int bar = mv ? roam_moving_bar(s_moved_at, now) : roam_bar_db(s_scan1, s_scan2, ap_n(), ci, avg, still);
                storage_event("wifi: weak at AP %c (%d dBm), %d heard, none %d dB better", a, cur.rssi, k, bar);
                use_log("wifi: weak at AP %c (%d dBm), %d heard, none %d dB better", a, cur.rssi, k, bar);   // to battery.log too (the threshold this look used)
                return;
            }
            storage_event("wifi: moving from AP %c (%d dBm) to AP %c (%d dBm, channel %d)", a, cur.rssi, 'A' + best, s_heard[best].rssi, s_heard[best].ch);
            move_to(best, cur.rssi);
            return;
        }
        esp_wifi_clear_ap_list();
        if (n > 0 && s_net == 1 && s_enabled && !talk_busy()) {   // home is back (never mid-conversation)
            storage_event("wifi: home network in range, moving back");
            use_net(0);
            esp_wifi_disconnect();   // the DISCONNECTED event reconnects, now to home
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        s_my_addr = s_net == 0 ? e->ip_info.ip.addr : 0;
        storage_event("wifi: joined %s, IP " IPSTR, s_net ? "away network" : "home", IP2STR(&e->ip_info.ip));
        s_connected = true;
        ui_status_wifi(true);
        s_fails = 0;
        const bool said = join_t0 != 0;
        if (join_t0) {   // which AP, how strong, which path, and what the boot scan heard (labels and dBm only)
            wifi_ap_record_t ap;
            bool have = s_net == 0 && esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
            int path = s_net ? -1 : s_boot_path >= 0 ? s_boot_path
                     : s_join == JOIN_ALL_BY_SIGNAL ? BOOT_PATH_ALL_CHANNEL : s_join == JOIN_FAST_CHANNEL ? BOOT_PATH_FAST_LAST : -1;
            roam_boot_text(s_evt_line, sizeof(s_evt_line), (int)(esp_timer_get_time() / 1000 - join_t0), s_net ? "away network" : "home",
                           have ? ap_label(ap.bssid) : '?', have ? ap.rssi : 0, path,
                           s_roam_bssid ? "moved" : JOIN_NAME[s_join], s_boot_scan_ms, s_boot_lab, s_boot_ch, s_boot_rs, s_boot_k);
            use_log("%s", s_evt_line);
            join_t0 = 0;
        }
        if (s_net == 0) {
            wifi_ap_record_t ap;
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
                // every join has its line (29 Dec: on B at 5:14:54 PM, on A at 5:15:39, and nothing said so)
                if (!said) {
                    const int64_t t = esp_timer_get_time() / 1000;
                    use_log("wifi: joined AP %c, %d dBm; off %d, joined %d, address %d ms", ap_label(ap.bssid), ap.rssi,
                            (int)(s_off_at - s_let_go), (int)(s_on_at - s_let_go), (int)(t - s_let_go));
                }
                s_last_rssi = ap.rssi;
                roam_avg_add(&s_avg, 0);   // a new join: its own readings
                roam_avg_add(&s_avg, ap.rssi);
                if (ap.primary >= 1 && ap.primary <= 14) s_home_chans |= (uint16_t)(1u << ap.primary);
                s_last_ch = ap.rssi >= ROAM_GOOD_RSSI ? ap.primary : 0;
                if (s_last_ch) memcpy(s_last_bssid, ap.bssid, 6);
                else memset(s_last_bssid, 0, 6);
                char l = ap_label(ap.bssid);
                if (l != '?') s_heard[l - 'A'] = (roam_heard_t){ .rssi = ap.rssi, .ch = ap.primary, .at = esp_timer_get_time() / 1000 };
                s_cur_ap = l;
                s_home_seen_rtc = esp_rtc_get_time_us();
                storage_event("wifi: home at AP %c, channel %d, %d dBm (%s join)", ap_label(ap.bssid),
                              ap.primary, ap.rssi, s_roam_bssid ? "moved" : JOIN_NAME[s_join]);
            }
            if (s_full_fails >= ROAM_FULL_FAILS) use_log("wifi: joined: the strongest-first join again next time");
            s_full_fails = roam_full_fails_after_join();   // any good join (27 Dec: the plain one stayed until a reboot)
        }
        s_move_to = 0;   // a move's join came (or a join of its own): nothing pending
        roam_guard_up(&s_rguard, s_roam_bssid);
        s_last_net = s_net;
        // The recordings API is for the Mac at home: never offered on a hotspot.
        if (s_net == 0) start_server();
        start_sntp();
        if (s_home_scan) {
            esp_timer_stop(s_home_scan);
            if (s_net == 1) esp_timer_start_periodic(s_home_scan, HOME_SCAN_US);
        }
    }
}

esp_err_t sync_init(void)
{
    // read here, on the main task at boot, so no task with its stack in PSRAM (livetools, sonoskit, httpd) is ever the
    // first to read NVS for it (24 Dec). Safe either way while flash ops leave the cache on (test_psram_stacks)
    (void)home_key();
    if (strlen(CONFIG_PUFFS_WIFI_SSID) == 0) {
        ESP_LOGW(TAG, "no Wi-Fi configured (config/secrets.cfg); sync disabled");
        return ESP_ERR_INVALID_STATE;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *sta = esp_netif_create_default_wifi_sta();
    if (sta) esp_netif_set_hostname(sta, CONFIG_PUFFS_HOSTNAME);   // the router's DHCP list shows Puffs, not "espressif"
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);

    esp_wifi_set_mode(WIFI_MODE_STA);
    {   // roaming turned itself off on this build (roam_guard_tick): still off; a new build turns it back on
        nvs_handle_t h;
        uint8_t id[ROAM_OFF_ID];
        size_t len = sizeof(id);
        if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) {
            if (nvs_get_blob(h, "roam_off", id, &len) == ESP_OK) {
                s_roam_off = roam_off_this_build(id, (int)len, esp_app_get_description()->app_elf_sha256);
                if (!s_roam_off) { nvs_erase_key(h, "roam_off"); nvs_commit(h); }
                use_log(s_roam_off ? "wifi: roaming still off (it turned itself off on this build)"
                                   : "wifi: roaming back on (a new build)");
            }
            if (roam_aps_ok(&s_aps_keep)) {   // the AP letters: RTC (a soft reset, deep sleep), else NVS (power-on)
                s_aps = s_aps_keep;
            } else {
                static roam_aps_t t;
                size_t tl = sizeof(t);
                memset(&t, 0, sizeof(t));
                if (nvs_get_blob(h, "ap_letters", &t, &tl) == ESP_OK && tl == sizeof(t) && roam_aps_ok(&t)) s_aps = t;
                s_aps_keep = s_aps;
                roam_aps_seal(&s_aps_keep);
            }
            nvs_close(h);
        }
    }
    use_net(s_last_net);
    const esp_timer_create_args_t rt = { .callback = roam_tick, .name = "roam" };
    if (esp_timer_create(&rt, &s_roam_t) == ESP_OK) esp_timer_start_periodic(s_roam_t, 5 * 1000000LL);
    if (have_away()) {
        const esp_timer_create_args_t ta = { .callback = home_scan_tick, .name = "home_scan" };
        esp_timer_create(&ta, &s_home_scan);
    }
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

    if (mdns_init() == ESP_OK) {
        mdns_hostname_set(CONFIG_PUFFS_HOSTNAME);
        mdns_instance_name_set("Puffs keychain recorder");
        mdns_service_add(NULL, "_puffs", "_tcp", 80, NULL, 0);
    }
    s_inited = true;
    return ESP_OK;
}

void sync_enable(bool on)
{
    if (!s_inited || on == s_enabled) return;
    s_enabled = on;
    if (on) {
        ESP_LOGI(TAG, "Wi-Fi on");
        esp_wifi_start();
    } else {
        ESP_LOGI(TAG, "Wi-Fi off");
        stop_server();
        s_connected = false;
        if (s_home_scan) esp_timer_stop(s_home_scan);
        esp_wifi_stop();
    }
}

bool sync_connected(void) { return s_connected; }
const char *sync_home_key(void) { return home_key(); }   // Bluetooth nudges are signed with a key made from it (ble.c)
bool sync_enabled(void) { return s_enabled; }
