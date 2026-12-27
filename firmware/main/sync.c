// sync.c: Wi-Fi + a tiny HTTP API that the Mac companion uses to collect recordings.
// (the header, sync.h, describes how it is used)
#include "ota.h"
#include "sync.h"
#include "nav.h"
#include "owner_guard.h"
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
#include "use_log.h"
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

static bool have_away(void) { return CONFIG_PUFFS_WIFI2_SSID[0] != 0; }

static void use_net(int n)
{
    if (n && !have_away()) n = 0;
    wifi_config_t wc = { 0 };
    strlcpy((char *)wc.sta.ssid, n ? CONFIG_PUFFS_WIFI2_SSID : CONFIG_PUFFS_WIFI_SSID, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, n ? CONFIG_PUFFS_WIFI2_PASSWORD : CONFIG_PUFFS_WIFI_PASSWORD,  // puffs-allow-secret (macro names, no value)
            sizeof(wc.sta.password));
    wc.sta.listen_interval = 3;   // beacons between looks, in WIFI_PS_MAX_MODEM only (the light dot)
    s_net = n;
    s_fails = 0;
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
    int nb = s_mac_cur == 0 ? 1 : 0;
    if (!bridge_url_with_ip(CONFIG_PUFFS_BRIDGE_URL, ip, s_mac_url[nb], sizeof(s_mac_url[nb]))) return;
    bool first = s_mac_cur < 0;
    s_mac_got_ms = now;
    s_mac_cur = nb;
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
// A key handed over the link (the password swap, owner 22 Dec 6:02 PM; /api/homekey) wins over the built-in token's: NVS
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

static void home_scan_tick(void *arg)
{
    if (!s_enabled || s_net != 1) return;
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
static int body_recv(httpd_req_t *req, char *buf, size_t n)
{
    int got = httpd_req_recv(req, buf, n);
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
#define SEEN_N 256   // (32 until the 22 Dec review: a burst of 32 requests pushed a captured one out; 8 KB of PSRAM)
EXT_RAM_BSS_ATTR static char s_seen[SEEN_N][33];   // PSRAM (19 Dec: internal RAM)
static int s_seen_at;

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
        for (int i = 0; ok && i < SEEN_N; i++) ok = strcmp(s_seen[i], nonce) != 0;   // used before
        if (ok) {
            strcpy(s_seen[s_seen_at], nonce);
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

static const char *name_from_uri(httpd_req_t *req)
{
    const char *prefix = "/api/files/";
    if (strncmp(req->uri, prefix, strlen(prefix)) != 0) return NULL;
    const char *n = req->uri + strlen(prefix);
    if (!strcmp(n, "events.log") || !strcmp(n, "events.old")) return n;   // the card's event log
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
                  !strcmp(name, "battery.log") || !strcmp(name, "battery.log.old");   // logs in /puffs, as text
    if (events) snprintf(path, sizeof(path), "%s/puffs/%s", STORAGE_ROOT, name);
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
    size_t cap = 16384;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) { cap = 4096; buf = heap_caps_malloc(cap, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL); }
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

// POST /api/homekey?nonce=<32 hex>&key=<64 hex, masked: seal_rekey_unmask>: the link password swap (owner, 22 Dec 6:02 PM).
// Signed with the current key (the query is in the signature). The new key waits (home_key_new) until a request signed
// with it comes; till then both work. Never logged.
static esp_err_t h_homekey(httpd_req_t *req)
{
    if (!sync_authorized_signed_only(req)) return ESP_OK;
    // its own query buffer: "nonce=<32>&key=<64>" is 107 characters, past query_value's 96 (22 Dec 8:56 PM: a 400)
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

static esp_err_t h_sprite_put(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char pal[32], file[32], dir[96], path[128], part[136];
    if (!sprite_uri(req, pal, file) || !strcmp(file, "commit"))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    if (req->content_len == 0 || req->content_len > 64 * 1024 * 1024)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad size");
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
    // the pal pauses so the card is ours; big DMA-capable chunks
    sprites_hold(HOLD_SYNC, true);
    radio_fast(true);
    size_t cap = 16384;
    char *buf = heap_caps_malloc(cap, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) { cap = 4096; buf = heap_caps_malloc(cap, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL); }
    int64_t t0 = esp_timer_get_time();
    size_t left = req->content_len, have = 0;
    bool ok = buf != NULL;
    while (ok && left > 0) {
        int n = body_recv(req, buf + have, cap - have < left ? cap - have : left);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) { ok = false; break; }
        have += n;
        left -= n;
        if (have == cap || left == 0) {
            ok = write(fd, buf, have) == (ssize_t)have;
            have = 0;
        }
    }
    close(fd);
    free(buf);
    radio_fast(false);
    sprites_hold(HOLD_SYNC, false);
    if (!ok) {
        unlink(part);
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
            snprintf(line, sizeof(line), "%s%.40s\t%d files\t%.1f MB%s\n", r ? "retired/" : "", e->d_name, files,
                     bytes / 1048576.0, !r && !strcmp(e->d_name, sprites_pal()) ? "\tcurrent" : "");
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
    bool current = !strcmp(name, sprites_pal());
    // 23 Dec 7:01 PM: the face on screen was hidden from under it, and home was left with none. The face showing
    // stays until another is picked (?force=1 for the Mac's tools that know better)
    char force[4] = "";
    if (current && (httpd_query_key_value(q, "force", force, sizeof(force)) != ESP_OK || strcmp(force, "1")))
        return httpd_resp_set_status(req, "409 Conflict"), httpd_resp_sendstr(req, "it's the face showing: pick another first");
    sprites_hold(HOLD_SYNC, true);
    sprites_release_files(1000);
    vcpal_release(1000);   // Voice chat (beta)'s moving-pal maker lets go of the pal's files too
    bool ok = rename(from, to) == 0;
    voicechat_pal_files_changed(name);
    if (ok && current) sprites_set_pal("moss");   // the pal you had is gone: Moss
    sprites_reload();
    sprites_hold(HOLD_SYNC, false);
    ESP_LOGI(TAG, "pal folder %s %s%s", name, ok ? "moved to sprites-retired" : "NOT moved", ok && current ? " (was current: now Moss)" : "");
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

// POST /api/show with a screen name: opens it quietly (the guide's screenshots)
static esp_err_t h_show(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_OK;
    char what[160] = "";  // room for "m3000:stroke 400 233 70 233 220" and "drawgif:<a 4-line prompt>"
    int n = req->content_len > 0 && req->content_len < (int)sizeof(what) ? body_recv(req, what, req->content_len) : 0;
    what[n > 0 ? n : 0] = 0;
    // a real camera alert ("camera <id>", the Mac's poke) always goes through; everything else is a remote test step
    if (strncmp(what, "camera ", 7) && owner_guard_refuse(what)) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "the owner is using Puffs");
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

// Each strip is drawn on LVGL's own task, the one that draws the same objects every frame, never on the asking task
//. The asker
// holds no display lock while it waits. false: LVGL didn't get to it in time (buf is then never freed: it may still
// be drawn into)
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
    if (stuck || xSemaphoreTake(one, pdMS_TO_TICKS(STRIP_WAIT_MS)) != pdTRUE) return false;
    j = (strip_job_t){ scr, buf, w, y0, rows, done };
    xSemaphoreTake(done, 0);
    bsp_display_lock(-1);
    lv_result_t r = lv_async_call(strip_on_lvgl, &j);
    bsp_display_unlock();
    bool ok = r == LV_RESULT_OK && xSemaphoreTake(done, pdMS_TO_TICKS(STRIP_WAIT_MS)) == pdTRUE;
    if (r == LV_RESULT_OK && !ok) stuck = true;
    xSemaphoreGive(one);
    return ok;
}

// The same picture, sent to the bridge (owner, 23 Dec 10:57 AM: "Do you have the ability to look at the screen
// yourself"): the Mac can't open a connection to the keychain, so a screenshot asked for there rides on the
// /status check-in ({"shot": id}, like a staged build) and goes back as POST /shot/part, SHOT_PART_ROWS at a time.
// Only when asked, once per id, never at night.
#define SHOT_PART_ROWS 60
#define SHOT_STACK 6144   // nothing is built or drawn on it now (both on LVGL's task): measured in the log line
// owner, 23 Dec 11:25 AM: "if we push out an update, you should give me a screenshot of that specific screen": the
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
    sprites_hold(SPRITES_HOLD_SHOT, true);   // one face frame for every strip (released below)
    vTaskDelay(pdMS_TO_TICKS(120));   // the frame in flight lands first
    lv_draw_buf_t *buf = lv_draw_buf_create(w, SHOT_PART_ROWS, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    int64_t t0 = esp_timer_get_time();
    bool ok = buf != NULL;
    char path[112], out[64];
    bool drawn = true;
    for (int32_t y = 0; ok && y < h; y += SHOT_PART_ROWS) {
        int32_t rows = h - y < SHOT_PART_ROWS ? h - y : SHOT_PART_ROWS;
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
    bsp_display_lock(-1);
    lv_obj_t *scr = lv_screen_active();
    int32_t w = lv_obj_get_width(scr), h = lv_obj_get_height(scr);
    bsp_display_unlock();
    int32_t step = h;
    lv_draw_buf_t *buf = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    if (!buf) {
        step = SHOT_ROWS;
        buf = lv_draw_buf_create(w, SHOT_ROWS, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    }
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
    for (int32_t y = 0; y < h && r == ESP_OK; y += step) {
        int32_t rows = h - y < step ? h - y : step;
        if (!shot_strip_lvgl(scr, buf, w, y, rows)) { r = ESP_FAIL; buf = NULL; break; }   // one strip at a time
        r = httpd_resp_send_chunk(req, (const char *)buf->data, (ssize_t)buf->header.stride * rows);
    }
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, NULL, 0);
    if (buf) lv_draw_buf_destroy(buf);
    ESP_LOGI(TAG, "screenshot: %dx%d in %d ms (%s)", (int)w, (int)h, (int)((esp_timer_get_time() - t0) / 1000), step == h ? "whole" : "strips");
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
        { .uri = "/api/screen",    .method = HTTP_GET,  .handler = h_screen },
        { .uri = "/api/card",      .method = HTTP_POST, .handler = h_card },
        { .uri = "/api/show",      .method = HTTP_POST, .handler = h_show },
#if CONFIG_PUFFS_VOICE_NOTES
        { .uri = "/api/vnote",     .method = HTTP_POST, .handler = h_vnote },
#endif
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

int sync_rssi(void)
{
    wifi_ap_record_t ap;
    return s_connected && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_connected) storage_event("wifi: lost (reason %d)", ((wifi_event_sta_disconnected_t *)data)->reason);
        sync_bridge_forget();   // a new join may be another network, or the Mac on another address
        s_connected = false;
        ui_status_wifi(false);
        stop_server();
        if (have_away() && ++s_fails >= NET_TRIES) {
            use_net(!s_net);
            storage_event("wifi: trying the %s network", s_net ? "away" : "home");
        }
        if (s_enabled) esp_wifi_connect();   // keep trying while enabled
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        uint16_t n = 0;
        esp_wifi_scan_get_ap_num(&n);
        esp_wifi_clear_ap_list();
        if (n > 0 && s_net == 1 && s_enabled && !talk_busy()) {   // home is back (never mid-conversation)
            storage_event("wifi: home network in range, moving back");
            use_net(0);
            esp_wifi_disconnect();   // the DISCONNECTED event reconnects, now to home
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        storage_event("wifi: joined %s, IP " IPSTR, s_net ? "away network" : "home", IP2STR(&e->ip_info.ip));
        s_connected = true;
        ui_status_wifi(true);
        s_fails = 0;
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
    if (strlen(CONFIG_PUFFS_WIFI_SSID) == 0) {
        ESP_LOGW(TAG, "no Wi-Fi configured (config/secrets.cfg); sync disabled");
        return ESP_ERR_INVALID_STATE;
    }
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);

    esp_wifi_set_mode(WIFI_MODE_STA);
    use_net(s_last_net);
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
