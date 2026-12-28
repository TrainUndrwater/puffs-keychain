// sonos_direct.c: see sonos_direct.h. The XML side is sonos_parse.c (host-tested).
#include "sonos_direct.h"
#include "sonos_parse.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "cJSON.h"
#include "storage.h"
#include "live.h"
#include "bigbuf.h"     // bigbuf_trim_all: the frame pool's spares, before giving up on the buffers
#include "psram_top.h"  // the buffers from PSRAM's top (27 Dec)
#include "lazy_buf_logic.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "sonos";

// internal RAM is tight (Wi-Fi needs its headroom; 11 Dec crashes were memory running
// out): under this much free, no new socket opens and the app waits for the Mac's answers
#define HEAP_FLOOR (24 * 1024)
#define HEAP_FLOOR_CALL (10 * 1024)   // in a call the low is ~15 KB (21 Dec), and these are plain sockets with their buffers in PSRAM: a guess, watch "live mem"
// PSRAM is short too (11 Dec 9:37: 2 KB free with Music open, so speaker requests couldn't
// start and every tap went the Mac's way): ~44 KB here in all, sized to what Sonos sends
#define RX_CAP     (32 * 1024)    // GetZoneGroupState for 9 speakers is ~15 KB
#define TX_CAP     (6 * 1024)     // a Recent entry's metadata (~0.7 KB), escaped twice, fits
#define META_CAP   (3 * 1024)
#define CACHE_PATH STORAGE_ROOT "/puffs/music.json"
#define TOPO_MS    30000          // rooms and groups: asked again after this
#define STATE_MS   12000          // every room's playing / idle line
#define MAX_HOSTS  16

// PSRAM, one block (rx, tx, args, meta). 27 Dec: no longer held from the first Wi-Fi all day; taken at the first
// request (bufs) and let go after SD_BUFS_IDLE_MS unused (sd_bufs_idle, the worker's every pass). No room: the Mac's way
static char *s_rx, *s_tx, *s_args, *s_meta;
#define SD_BUFS_BYTES   (RX_CAP + 2 * TX_CAP + META_CAP)
#define SD_BUFS_IDLE_MS 10000   // Music's polls (every 3 s) keep them; home's 15 s look takes them again
static uint32_t s_bufs_used;
static sp_zone_t s_z[SP_MAX_ZONES];
static int s_nz;
static int64_t s_topo_at, s_state_at;
static int64_t s_quiet_until;   // the speakers didn't answer: ask the Mac until then, no waiting on them
#define QUIET_MS   30000
#define MAX_TRIES  3              // speakers asked per refresh (each can take a timeout)
static char s_hosts[MAX_HOSTS][16];
static int s_nh;
static char s_room[40];                             // the room the keychain controls
static struct { char coord[32]; bool playing; char line[64]; } s_g[SP_MAX_ZONES];
static int s_ng;
static esp_http_client_handle_t s_http;            // one socket, kept open per speaker
static char s_err[8];                               // the last refusal's UPnP code ("701"...)
static bool s_empty;                                // the last Play found nothing loaded
static int s_apple_sn = -1;                         // Apple Music's account number in use now (from a track)
static char s_http_ip[16];

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static size_t lz_largest(void *c) { (void)c; return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM); }
static void *lz_alloc(void *c, size_t n) { (void)c; return psram_top_alloc(n); }
static void lz_trim(void *c) { (void)c; bigbuf_trim_all(); }
// the worker's buffers, taken now if they went: false = no room (the Mac's way)
static bool bufs(void)
{
    s_bufs_used = (uint32_t)now_ms();
    if (s_rx) return true;
    lazy_take_ops_t o = { lz_largest, lz_alloc, lz_trim, NULL };
    char *b = lazy_take(&o, SD_BUFS_BYTES, PSRAM_ROOM_SPARE);
    if (!b) {
        ESP_LOGW(TAG, "no room for the speaker buffers (PSRAM largest %u KB): the Mac's way", (unsigned)(lz_largest(NULL) / 1024));
        return false;
    }
    s_rx = b; s_tx = b + RX_CAP; s_args = s_tx + TX_CAP; s_meta = s_args + TX_CAP;
    ESP_LOGI(TAG, "speaker buffers taken (%d KB)", SD_BUFS_BYTES / 1024);
    return true;
}
void sd_bufs_idle(void)   // the worker, every pass: unused a while, the buffers go (taken again at the next request)
{
    if (!lazy_idle_due(s_rx != NULL, (uint32_t)now_ms(), s_bufs_used, SD_BUFS_IDLE_MS)) return;
    heap_caps_free(s_rx);
    s_rx = s_tx = s_args = s_meta = NULL;
    ESP_LOGI(TAG, "speaker buffers freed (%d KB)", SD_BUFS_BYTES / 1024);
}

bool sd_heap_ok(void)
{
    size_t free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (free_int < (live_busy() ? HEAP_FLOOR_CALL : HEAP_FLOOR)) {
        ESP_LOGW(TAG, "internal RAM low (%u bytes): no speaker request", (unsigned)free_int);
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ cache on the card
static void cache_save(void)
{
    if (!storage_ready()) return;
    cJSON *j = cJSON_CreateObject(), *h = cJSON_AddArrayToObject(j, "hosts");
    cJSON_AddStringToObject(j, "room", s_room);
    for (int i = 0; i < s_nh; i++) cJSON_AddItemToArray(h, cJSON_CreateString(s_hosts[i]));
    char *txt = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    if (!txt) return;
    FILE *f = fopen(CACHE_PATH, "w");
    if (f) { fputs(txt, f); fclose(f); }
    cJSON_free(txt);
}

static void add_host(const char *ip)
{
    if (!sp_is_ip(ip)) return;
    for (int i = 0; i < s_nh; i++) if (!strcmp(s_hosts[i], ip)) return;
    if (s_nh < MAX_HOSTS) snprintf(s_hosts[s_nh++], sizeof(s_hosts[0]), "%s", ip);
}

void sd_setup(void)
{
    if (!storage_ready()) return;
    FILE *f = fopen(CACHE_PATH, "r");
    if (!f) return;
    #define CACHE_CAP 2048   // a room and 16 addresses (~400 bytes); its own small piece, not the speaker buffers
    char *t = heap_caps_malloc(CACHE_CAP, MALLOC_CAP_SPIRAM);
    if (!t) { fclose(f); return; }
    size_t n = fread(t, 1, CACHE_CAP - 1, f);
    fclose(f);
    t[n] = 0;
    cJSON *j = cJSON_Parse(t), *it;
    heap_caps_free(t);
    if (!j) return;
    if (cJSON_IsString(cJSON_GetObjectItem(j, "room")))
        snprintf(s_room, sizeof(s_room), "%s", cJSON_GetObjectItem(j, "room")->valuestring);
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "hosts")) if (cJSON_IsString(it)) add_host(it->valuestring);
    cJSON_Delete(j);
    ESP_LOGI(TAG, "%d speakers remembered", s_nh);
}

void sd_learn(const char *const *ips, int n)
{
    int before = s_nh;
    for (int i = 0; i < n; i++) add_host(ips[i]);
    if (s_nh != before) {
        ESP_LOGI(TAG, "%d speakers from the Mac", s_nh - before);
        cache_save();
        s_quiet_until = 0;   // new addresses: try them now
    }
}

// ------------------------------------------------------------------ one SOAP request
typedef struct { const char *path, *urn; } svc_t;
static const svc_t AVT = { "/MediaRenderer/AVTransport/Control", "urn:schemas-upnp-org:service:AVTransport:1" };
static const svc_t RC  = { "/MediaRenderer/RenderingControl/Control", "urn:schemas-upnp-org:service:RenderingControl:1" };
static const svc_t GRC = { "/MediaRenderer/GroupRenderingControl/Control", "urn:schemas-upnp-org:service:GroupRenderingControl:1" };
static const svc_t ZGT = { "/ZoneGroupTopology/Control", "urn:schemas-upnp-org:service:ZoneGroupTopology:1" };

static const svc_t DP  = { "/DeviceProperties/Control", "urn:schemas-upnp-org:service:DeviceProperties:1" };

static bool known_ip(const char *ip)   // port 1400 only to speakers found or remembered
{
    for (int i = 0; i < s_nh; i++) if (!strcmp(s_hosts[i], ip)) return true;
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].ip, ip)) return true;
    return false;
}

static void http_drop(void)
{
    if (s_http) { esp_http_client_cleanup(s_http); s_http = NULL; }
    s_http_ip[0] = 0;
}

static char s_miss[64];   // why the last question had no good answer: the question, what went wrong, how long (never a name)
static void miss(const char *action, const char *what, int64_t t0) { snprintf(s_miss, sizeof(s_miss), "%s %s, %d ms", action, what, (int)(now_ms() - t0)); }
const char *sd_miss(void) { return s_miss; }
void sd_miss_clear(void) { s_miss[0] = 0; }
// The answer's body in s_rx; false if the speaker didn't answer 200.
static bool soap(const char *ip, const svc_t *svc, const char *action, const char *args, int timeout_ms)
{
    int64_t asked = now_ms();
    if (!known_ip(ip) || !sd_heap_ok() || !bufs()) { miss(action, "not asked: memory or address", asked); return false; }   // (its buffers made on first use)
    s_rx[0] = 0;
    if (sp_soap_body(s_tx, TX_CAP, svc->urn, action, args) < 0) { ESP_LOGW(TAG, "%s: too long", action); return false; }
    char url[96], hdr[160];
    snprintf(url, sizeof(url), "http://%s:1400%s", ip, svc->path);
    if (!s_http) {
        esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = timeout_ms,
                                         .buffer_size = 2048, .buffer_size_tx = 2048, .keep_alive_enable = true };
        s_http = esp_http_client_init(&cfg);
        if (!s_http) { ESP_LOGW(TAG, "%s: no memory for a connection", action); miss(action, "no memory", asked); return false; }
    } else {
        esp_http_client_set_url(s_http, url);   // another speaker: the old connection closes
        esp_http_client_set_timeout_ms(s_http, timeout_ms);
        esp_http_client_set_method(s_http, HTTP_METHOD_POST);
    }
    snprintf(s_http_ip, sizeof(s_http_ip), "%s", ip);
    snprintf(hdr, sizeof(hdr), "\"%s#%s\"", svc->urn, action);
    esp_http_client_set_header(s_http, "Content-Type", "text/xml; charset=\"utf-8\"");
    esp_http_client_set_header(s_http, "SOAPACTION", hdr);
    int len = (int)strlen(s_tx);
    bool ok = false, answered = false, sent = false;
    s_err[0] = 0;
    // Twice at most: the speakers close a kept-open connection after an answer, and the next
    // request on it then fails at once (11 Dec 9:51: every second request "no answer", GetTransportInfo
    // fine, GetPositionInfo right after it not). A failed send gets a fresh connection, once.
    for (int attempt = 0; attempt < 2 && !answered; attempt++) {
        if (attempt) esp_http_client_close(s_http);   // drop the dead socket; the next open reconnects
        int64_t t0 = now_ms();
        if (esp_http_client_open(s_http, len) != ESP_OK || esp_http_client_write(s_http, s_tx, len) != len) continue;
        sent = true;
        if (esp_http_client_fetch_headers(s_http) < 0) {
            // closed under us = fails at once: send again. A slow failure (a timeout) may have
            // reached the speaker, so a Next isn't sent twice: no retry.
            if (now_ms() - t0 > 400) break;
            continue;
        }
        answered = true;
        int got = 0, k;
        while (got < RX_CAP - 1 && (k = esp_http_client_read(s_http, s_rx + got, RX_CAP - 1 - got)) > 0) got += k;
        s_rx[got] = 0;
        ok = esp_http_client_get_status_code(s_http) == 200;
        if (got >= RX_CAP - 1) ESP_LOGW(TAG, "%s: answer bigger than %d bytes, cut", action, RX_CAP);
        if (!esp_http_client_is_complete_data_received(s_http)) esp_http_client_close(s_http);
    }
    if (!answered) http_drop();   // a fresh connection next time
    if (!ok) miss(action, !sent ? "couldn't connect" : !answered ? "no answer" : !s_rx[0] ? "empty" : "error", asked);
    if (!ok && s_rx[0]) {   // the speaker said no: why (its UPnP code)
        sp_fault(s_rx, s_err, sizeof(s_err));
        ESP_LOGW(TAG, "%s: speaker said no (UPnP %s)", action, *s_err ? s_err : "?");
    } else if (!ok) ESP_LOGW(TAG, "%s: no answer", action);
    return ok;
}

static bool avt(const char *ip, const char *action, const char *extra)
{
    if (!bufs()) return false;
    snprintf(s_args, TX_CAP, "<InstanceID>0</InstanceID>%s", extra ? extra : "");
    return soap(ip, &AVT, action, s_args, 2500);
}

// ------------------------------------------------------------------ rooms
static const sp_zone_t *zone(const char *name)
{
    for (int i = 0; i < s_nz; i++) if (!strcasecmp(s_z[i].name, name)) return &s_z[i];
    return NULL;
}
static const sp_zone_t *coord_of(const sp_zone_t *z)
{
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].uuid, z->coord)) return &s_z[i];
    return z;
}
static int group_size(const sp_zone_t *z)
{
    int n = 0;
    for (int i = 0; i < s_nz; i++) n += !strcmp(s_z[i].coord, z->coord);
    return n;
}
static bool group_playing(const char *coord)
{
    for (int i = 0; i < s_ng; i++) if (!strcmp(s_g[i].coord, coord)) return s_g[i].playing;
    return false;
}

// the chosen room, else one that's playing, else the first
static const sp_zone_t *room(void)
{
    const sp_zone_t *z = *s_room ? zone(s_room) : NULL;
    if (z) return z;
    for (int i = 0; i < s_nz; i++) if (group_playing(s_z[i].coord)) return &s_z[i];
    return s_nz ? &s_z[0] : NULL;
}

static void ssdp(void)
{
    if (!bufs()) return;
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return;
    struct timeval tv = { .tv_sec = 0, .tv_usec = 300000 };
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(1900) };
    inet_aton("239.255.255.250", &to.sin_addr);
    static const char msg[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\n"
                              "ST: urn:schemas-upnp-org:device:ZonePlayer:1\r\n\r\n";
    for (int i = 0; i < 2; i++) sendto(s, msg, sizeof(msg) - 1, 0, (struct sockaddr *)&to, sizeof(to));
    int64_t end = now_ms() + 1500;
    char ip[16];
    while (now_ms() < end) {
        int n = recv(s, s_rx, 1023, 0);
        if (n <= 0) continue;
        s_rx[n] = 0;
        if (sp_ssdp_ip(s_rx, ip, sizeof(ip))) add_host(ip);
    }
    close(s);
    ESP_LOGI(TAG, "search: %d speakers", s_nh);
}

static bool topology_from(const char *ip)
{
    if (!soap(ip, &ZGT, "GetZoneGroupState", "", 2500)) return false;
    // the state is escaped XML inside the answer: unescape it where it is
    char *st = strstr(s_rx, "<ZoneGroupState>");
    if (!st) return false;
    st += strlen("<ZoneGroupState>");
    char *e = strstr(st, "</ZoneGroupState>");
    if (e) *e = 0;
    sp_unescape(st);
    static sp_zone_t z[SP_MAX_ZONES];   // PSRAM (extram.lf), off the worker's stack
    int n = sp_topology(st, z, SP_MAX_ZONES);
    if (!n) return false;
    if (n != s_nz) ESP_LOGI(TAG, "%d rooms", n);
    for (int i = 0; i < n; i++) sp_device_text(z[i].name);
    memcpy(s_z, z, sizeof(z[0]) * n);
    s_nz = n;
    return true;
}

bool sd_refresh(bool fresh)
{
    if (now_ms() < s_quiet_until) return false;
    if (s_nz && !fresh && now_ms() - s_topo_at < TOPO_MS) return true;
    bool ok = false;
    int tries = 0;
    for (int pass = 0; pass < 2 && !ok; pass++) {
        if (pass == 1) {   // none of the known ones answered: search the home network
            if (s_nh && s_nz) break;
            ssdp();
        }
        for (int i = 0; i < s_nh && !ok && tries < MAX_TRIES; i++, tries++) ok = topology_from(s_hosts[i]);
        for (int i = 0; i < s_nz && !ok && tries < MAX_TRIES; i++, tries++) ok = topology_from(s_z[i].ip);
        if (pass == 0) tries = 0;   // the search's finds get their own tries
    }
    s_topo_at = now_ms();
    if (!ok) {
        s_quiet_until = now_ms() + QUIET_MS;
        ESP_LOGI(TAG, "speakers didn't answer: the Mac's way for a while");
    }
    if (ok) {   // remember every room's address for the next start
        int before = s_nh;
        for (int i = 0; i < s_nz; i++) add_host(s_z[i].ip);
        if (s_nh != before) cache_save();
    }
    return ok;
}

bool sd_ready(void) { return s_nz > 0 && now_ms() >= s_quiet_until; }

// every group's playing / idle line (for the Speakers page and the wake check)
static void group_states(bool fresh)
{
    if (!fresh && now_ms() - s_state_at < STATE_MS) return;
    s_state_at = now_ms();
    s_ng = 0;
    for (int i = 0; i < s_nz && s_ng < SP_MAX_ZONES; i++) {
        if (strcmp(s_z[i].uuid, s_z[i].coord)) continue;   // one ask per group, on its coordinator
        s_g[s_ng].line[0] = 0;
        snprintf(s_g[s_ng].coord, sizeof(s_g[0].coord), "%s", s_z[i].coord);
        char st[24] = "";
        if (avt(s_z[i].ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
        s_g[s_ng].playing = !strcmp(st, "PLAYING") || !strcmp(st, "TRANSITIONING");
        if (s_g[s_ng].playing && avt(s_z[i].ip, "GetPositionInfo", NULL)) {
            static char didl[2048];
            char t[64], c[8], a[8], art[8], turi[160] = "";
            sp_text(s_rx, "TrackURI", turi, sizeof(turi));
            if (!sp_is_music(turi)) { s_g[s_ng].playing = false; s_ng++; continue; }   // a TV or line-in: not music
            sp_text(s_rx, "TrackMetaData", didl, sizeof(didl));
            sp_didl(didl, t, sizeof(t), c, sizeof(c), a, sizeof(a), art, sizeof(art));
            sp_device_text(t);
            snprintf(s_g[s_ng].line, sizeof(s_g[0].line), "%s", t);
        }
        s_ng++;
    }
}

bool sd_any_playing(void)
{
    if (!sd_refresh(false)) return false;
    group_states(true);
    for (int i = 0; i < s_ng; i++) if (s_g[i].playing) return true;
    return false;
}

// ------------------------------------------------------------------ the summary (as the bridge's)
typedef struct { char *p; size_t n, o; } jb_t;
static void jraw(jb_t *b, const char *s) { size_t l = strlen(s); if (b->o + l < b->n) { memcpy(b->p + b->o, s, l); b->o += l; b->p[b->o] = 0; } }
static void jstr(jb_t *b, const char *s)
{
    jraw(b, "\"");
    for (; *s && b->o + 8 < b->n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { b->p[b->o++] = '\\'; b->p[b->o++] = (char)c; }
        else if (c < 0x20) b->o += snprintf(b->p + b->o, b->n - b->o, "\\u%04x", c);
        else b->p[b->o++] = (char)c;
    }
    b->p[b->o] = 0;
    jraw(b, "\"");
}
static void jkv(jb_t *b, const char *k, const char *v) { jstr(b, k); jraw(b, ":"); jstr(b, v); jraw(b, ","); }
static void jki(jb_t *b, const char *k, int v) { char t[16]; jstr(b, k); snprintf(t, sizeof(t), ":%d,", v); jraw(b, t); }
static void jkb(jb_t *b, const char *k, bool v) { jstr(b, k); jraw(b, v ? ":true," : ":false,"); }
static void jend(jb_t *b, char close) { if (b->o && b->p[b->o - 1] == ',') b->o--; b->p[b->o++] = close; b->p[b->o] = 0; }

static int volume_of(const char *ip)
{
    char v[8] = "";
    if (soap(ip, &RC, "GetVolume", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000))
        sp_text(s_rx, "CurrentVolume", v, sizeof(v));
    return atoi(v);
}

// a group's limit: its loudest-allowed speaker's
static int group_cap(const sp_zone_t *z)
{
    int cap = 0;
    for (int i = 0; i < s_nz; i++)
        if (!strcmp(s_z[i].coord, z->coord) && sp_room_cap(s_z[i].name) > cap) cap = sp_room_cap(s_z[i].name);
    return cap ? cap : sp_room_cap(z->name);
}
int sd_summary(char *out, size_t n, bool members)
{
    jb_t b = { out, n, 0 };
    out[0] = 0;
    if (!sd_refresh(false) || !s_nz) return -1;
    group_states(false);
    const sp_zone_t *z = room(), *c = coord_of(z);
    // what's playing, on the group's coordinator
    char st[24] = "", mode[24] = "NORMAL", uri[160] = "", title[96] = "", artist[64] = "", album[64] = "";
    static char art[SP_ART_URL], rel[SP_ART_URL];   // PSRAM (extram.lf)
    art[0] = 0;
    static char didl[3072];
    bool ok = avt(c->ip, "GetTransportInfo", NULL);
    if (!ok) {   // gone quiet (off, moved): the Mac answers for a while, and the rooms are asked again
        s_quiet_until = now_ms() + QUIET_MS;
        s_topo_at = 0;
        return -1;
    }
    sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
    if (ok && avt(c->ip, "GetPositionInfo", NULL)) {
        sp_text(s_rx, "TrackURI", uri, sizeof(uri));
        if (!strcmp(sp_service(uri), "apple") && strstr(uri, "sn=")) s_apple_sn = atoi(strstr(uri, "sn=") + 3);
        sp_text(s_rx, "TrackMetaData", didl, sizeof(didl));
        sp_didl(didl, title, sizeof(title), artist, sizeof(artist), album, sizeof(album), rel, sizeof(rel));
        sp_art_url(art, sizeof(art), rel, c->ip);
    }
    char container[64] = "";
    if (ok && avt(c->ip, "GetMediaInfo", NULL)) {   // a station's own name
        char cur[64];
        sp_text(s_rx, "CurrentURI", cur, sizeof(cur));
        if (strncmp(cur, "x-rincon-queue:", 15)) {
            sp_text(s_rx, "CurrentURIMetaData", didl, sizeof(didl));
            char t[8], a[8], ar[8];
            sp_didl(didl, container, sizeof(container), t, sizeof(t), a, sizeof(a), ar, sizeof(ar));
        }
    }
    if (!*container) snprintf(container, sizeof(container), "%s", album);
    if (ok && avt(c->ip, "GetTransportSettings", NULL)) sp_text(s_rx, "PlayMode", mode, sizeof(mode));
    bool shuffle;
    const char *repeat;
    sp_mode_flags(mode, &shuffle, &repeat);
    int vol = 0;
    if (group_size(z) > 1) {
        char v[8] = "";
        if (soap(c->ip, &GRC, "GetGroupVolume", "<InstanceID>0</InstanceID>", 2000)) sp_text(s_rx, "CurrentVolume", v, sizeof(v));
        vol = atoi(v);
    } else vol = volume_of(z->ip);
    // a TV (HDMI/optical) or line-in "plays" too: for the keychain that's not music (12 Dec 9:47 PM)
    const char *state = !sp_is_music(uri) ? "stopped"
                      : !strcmp(st, "PLAYING") || !strcmp(st, "TRANSITIONING") ? "playing"
                      : !strcmp(st, "PAUSED_PLAYBACK") ? "paused" : "stopped";
    // update this group's line at once (the Speakers page shows it)
    for (int i = 0; i < s_ng; i++) if (!strcmp(s_g[i].coord, z->coord)) {
        s_g[i].playing = !strcmp(state, "playing");
        snprintf(s_g[i].line, sizeof(s_g[0].line), "%s", title);
    }

    sp_device_text(title); sp_device_text(artist); sp_device_text(album); sp_device_text(container);
    jraw(&b, "{\"direct\":true,\"now\":{");
    jkb(&b, "ok", true);
    jkv(&b, "room", z->name);
    jkv(&b, "state", state);
    jkv(&b, "transport", st);   // PLAYING, TRANSITIONING, PAUSED_PLAYBACK, STOPPED: the home check logs it
    {
        char sch[24];
        snprintf(sch, sizeof(sch), "%s", uri);
        char *c = strchr(sch, ':');
        if (c) *c = 0;
        jkv(&b, "scheme", sch);
    }
    jkv(&b, "title", title);
    jkv(&b, "artist", artist);
    jkv(&b, "album", album);
    jkv(&b, "container", container);
    jkv(&b, "service", sp_service(uri));
    jkv(&b, "art", art);
    jkb(&b, "shuffle", shuffle);
    jkv(&b, "repeat", repeat);
    jki(&b, "volume", vol);
    jstr(&b, "members"); jraw(&b, ":[");
    for (int i = 0; i < s_nz; i++) {
        if (strcmp(s_z[i].coord, z->coord)) continue;
        jraw(&b, "{");
        jkv(&b, "name", s_z[i].name);
        jki(&b, "volume", members ? volume_of(s_z[i].ip) : 0);   // asked only while the Volume panel is up
        jki(&b, "max", sp_room_cap(s_z[i].name));
        jend(&b, '}');
        jraw(&b, ",");
    }
    jend(&b, ']');
    jraw(&b, "},");
    jstr(&b, "rooms"); jraw(&b, ":[");
    bool any = false;
    for (int i = 0; i < s_nz; i++) {
        const sp_zone_t *m = &s_z[i], *lead = coord_of(m);
        bool playing = group_playing(m->coord);
        any |= playing;
        const char *gl = "";
        for (int k = 0; k < s_ng; k++) if (!strcmp(s_g[k].coord, m->coord)) gl = s_g[k].line;
        char line[96];
        if (lead != m && playing) snprintf(line, sizeof(line), "Playing with %s", lead->name);
        else if (playing) snprintf(line, sizeof(line), "Playing · %s", *gl ? gl : "music");
        else snprintf(line, sizeof(line), "Idle");
        jraw(&b, "{");
        jkv(&b, "name", m->name);
        jkv(&b, "line", line);
        jkv(&b, "with", lead != m ? lead->name : "");
        jkb(&b, "playing", playing);
        jkb(&b, "selected", !strcmp(m->coord, z->coord));
        jend(&b, '}');
        jraw(&b, ",");
    }
    jend(&b, ']');
    jraw(&b, ",");
    jkb(&b, "any_playing", any || !strcmp(state, "playing"));
    jki(&b, "volume_max", group_cap(z));   // the slider's travel: this group's limit
    jend(&b, '}');
    return (int)b.o;
}

// ------------------------------------------------------------------ controls
static int queue_length(const sp_zone_t *c)
{
    static const svc_t CD = { "/MediaServer/ContentDirectory/Control", "urn:schemas-upnp-org:service:ContentDirectory:1" };
    char n[12] = "";
    if (soap(c->ip, &CD, "Browse", "<ObjectID>Q:0</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>dc:title</Filter>"
             "<StartingIndex>0</StartingIndex><RequestedCount>1</RequestedCount><SortCriteria></SortCriteria>", 2500))
        sp_text(s_rx, "TotalMatches", n, sizeof(n));
    return atoi(n);
}

// Play on the group. If the speaker has nothing loaded (11 Dec 9:37: a failed replay had emptied
// the queue, and every Play came back 500 / UPnP 701), point it back at its queue if that has
// songs; with an empty queue too, s_empty tells the app to replay the latest Recent entry.
static bool play_group(const sp_zone_t *c)
{
    s_empty = false;
    if (avt(c->ip, "Play", "<Speed>1</Speed>")) return true;
    if (queue_length(c) > 0) {
        char a[128];
        snprintf(a, sizeof(a), "<CurrentURI>x-rincon-queue:%s#0</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", c->uuid);
        if (avt(c->ip, "SetAVTransportURI", a) && avt(c->ip, "Play", "<Speed>1</Speed>")) {
            ESP_LOGI(TAG, "play: nothing was loaded; back to the queue");
            return true;
        }
        return false;
    }
    s_empty = true;
    snprintf(s_err, sizeof(s_err), "701");   // the speaker's own answer (queue_length's success cleared it)
    ESP_LOGI(TAG, "play: nothing loaded and the queue is empty");
    return false;
}

bool sd_nothing_loaded(void) { return s_empty; }
bool sd_select(const char *name)
{
    if (!name || !*name || !sd_refresh(false) || !zone(name)) return false;
    snprintf(s_room, sizeof(s_room), "%s", zone(name)->name);
    cache_save();
    return true;
}
const char *sd_room(void) { const sp_zone_t *z = room(); return z ? z->name : s_room; }
bool sd_group_id(char *out, size_t n)
{
    out[0] = 0;
    if (!sd_refresh(true)) return false;   // as they are grouped now: an old id is no group at all
    const sp_zone_t *z = room();
    if (z) snprintf(out, n, "%s", z->group);
    return *out != 0;
}
bool sd_refused(void) { return s_err[0] != 0; }
void sd_ask_again(void) { s_quiet_until = 0; }
bool sd_tv_on(void)
{
    const sp_zone_t *z = room();
    char uri[24] = "", ht[16] = "";
    if (!z || !avt(coord_of(z)->ip, "GetMediaInfo", NULL)) return false;
    sp_text(s_rx, "CurrentURI", uri, sizeof(uri));
    if (!sp_tv_in_use(uri, "")) return false;   // another source: nothing more to ask
    if (soap(coord_of(z)->ip, &DP, "GetZoneInfo", "", 2500)) sp_text(s_rx, "HTAudioIn", ht, sizeof(ht));
    return sp_tv_in_use(uri, ht);
}

static bool set_volume(const sp_zone_t *z, int v)
{
    char a[96];
    if (group_size(z) > 1) {
        // a group: each speaker by its own SetVolume, moved as the group moves and stopped at its own limit.
        // Sonos's SetGroupVolume scales every member, so one could pass its limit.
        v = sp_vol_clamp(v, group_cap(z));
        int idx[16], cur[16], caps[16], nv[16], n = 0;
        for (int i = 0; i < s_nz && n < 16; i++) {
            if (strcmp(s_z[i].coord, z->coord)) continue;
            idx[n] = i;
            cur[n] = volume_of(s_z[i].ip);
            caps[n++] = sp_room_cap(s_z[i].name);
        }
        sp_vol_plan(cur, caps, n, v, nv);
        bool ok = true;
        for (int k = 0; k < n; k++) {
            if (nv[k] == cur[k]) continue;
            snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>%d</DesiredVolume>", nv[k]);
            ok &= soap(s_z[idx[k]].ip, &RC, "SetVolume", a, 2000);
        }
        return ok;
    }
    int cap = sp_room_cap(z->name);
    // the room's limit, right before the speaker call; one set higher in the Sonos app goes down from there
    v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(z->ip), cap) : sp_vol_clamp(v, cap);
    snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>%d</DesiredVolume>", v);
    return soap(z->ip, &RC, "SetVolume", a, 2000);
}

static bool set_mode(const sp_zone_t *c, int shuffle, const char *repeat)   // shuffle -1 = unchanged
{
    char mode[24] = "NORMAL";
    if (avt(c->ip, "GetTransportSettings", NULL)) sp_text(s_rx, "PlayMode", mode, sizeof(mode));
    bool sh;
    const char *rp;
    sp_mode_flags(mode, &sh, &rp);
    char a[64];
    snprintf(a, sizeof(a), "<NewPlayMode>%s</NewPlayMode>", sp_play_mode(shuffle < 0 ? sh : shuffle, repeat ? repeat : rp));
    return avt(c->ip, "SetPlayMode", a);
}

bool sd_act(const char *a, const char *v)
{
    // play and pause: groups as they are now (changed in the Sonos app? a member says 800)
    if (!sd_refresh(!strcmp(a, "toggle") || !strcmp(a, "play"))) return false;
    const sp_zone_t *z = room(), *c = coord_of(z);
    if (!strcmp(a, "toggle")) {
        char st[24] = "";
        if (avt(c->ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
        return !strcmp(st, "PLAYING") || !strcmp(st, "TRANSITIONING") ? avt(c->ip, "Pause", NULL) : play_group(c);
    }
    if (!strcmp(a, "play")) return play_group(c);
    if (!strcmp(a, "pause")) return avt(c->ip, "Pause", NULL);
    if (!strcmp(a, "next")) return avt(c->ip, "Next", NULL);
    if (!strcmp(a, "prev")) return avt(c->ip, "Previous", NULL);
    if (!strcmp(a, "vol")) return set_volume(z, atoi(v ? v : "0"));
    if (!strcmp(a, "shuffle")) return set_mode(c, v && (!strcmp(v, "1") || !strcmp(v, "true")), NULL);
    if (!strcmp(a, "repeat")) return set_mode(c, -1, v && (!strcmp(v, "all") || !strcmp(v, "one")) ? v : "off");
    return false;
}

bool sd_svol(const char *name, int v)
{
    if (!sd_refresh(false)) return false;
    const sp_zone_t *m = zone(name);
    if (!m) return false;
    char a[96];
    int cap = sp_room_cap(m->name);   // that speaker's own limit; set higher: down from there
    v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(m->ip), cap) : sp_vol_clamp(v, cap);
    snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>%d</DesiredVolume>", v);
    return soap(m->ip, &RC, "SetVolume", a, 2000);
}

bool sd_toggle_room(const char *name)
{
    if (!sd_refresh(false)) return false;
    const sp_zone_t *z = zone(name), *cur = room();
    if (!z || !cur) return false;
    const sp_zone_t *c = coord_of(cur);
    bool ok;
    if (strcmp(z->coord, cur->coord)) {   // not in the music: it joins the group
        char a[128];
        snprintf(a, sizeof(a), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", c->uuid);
        ok = avt(z->ip, "SetAVTransportURI", a);
    } else if (group_size(cur) == 1) {    // the last one: it pauses instead of leaving
        return avt(c->ip, "Pause", NULL);
    } else {                              // it leaves; Sonos hands the music to one of the others
        ok = avt(z->ip, "BecomeCoordinatorOfStandaloneGroup", NULL);
        if (!strcasecmp(cur->name, z->name)) {   // the keychain follows the music
            for (int i = 0; i < s_nz; i++)
                if (!strcmp(s_z[i].coord, cur->coord) && strcasecmp(s_z[i].name, z->name)) {
                    snprintf(s_room, sizeof(s_room), "%s", s_z[i].name);
                    cache_save();
                    break;
                }
        }
    }
    // Sonos takes a moment to report the new grouping: read it again until the room shows
    // where it went (up to ~2 s), so the ticks follow the real groups, not the old ones
    // (owner, 11 Dec 10:58: Sonos grouped it, the keychain's tick didn't move)
    char zn[48], cn[48], zu[48];
    snprintf(zn, sizeof(zn), "%s", z->name);
    snprintf(cn, sizeof(cn), "%s", c->name);
    snprintf(zu, sizeof(zu), "%s", z->uuid);
    bool joining = strcmp(z->coord, cur->coord) != 0;
    for (int t = 0; ok && t < 8; t++) {
        vTaskDelay(pdMS_TO_TICKS(250));
        sd_refresh(true);
        const sp_zone_t *zz = zone(zn), *cc = zone(cn);
        if (!zz || !cc) break;
        // a leader that left already leads itself in stale reads: also wait until the room the
        // keychain moved to follows someone else
        const sp_zone_t *mine = room();
        if (sd_group_settled(joining, zz->coord, zz->uuid, cc->coord)
            && (joining || !mine || !sd_follows(mine->coord, zu))) break;
    }
    group_states(true);
    return ok;
}

// AddURIToQueue for one link; the first track number it went in at, or 0
#define QUEUE_ADD_MS 10000   // AddURIToQueue: the speaker fetches the list from its service
static int enqueue(const sp_zone_t *c, const char *uri, const char *meta, char *a, size_t an)
{
    static char euri[600];
    if (!bufs()) return 0;
    if (sp_escape(euri, sizeof(euri), uri) < 0 || sp_escape(s_meta, META_CAP, meta ? meta : "") < 0) return 0;
    if ((size_t)snprintf(a, an, "<EnqueuedURI>%s</EnqueuedURI><EnqueuedURIMetaData>%s</EnqueuedURIMetaData>"
                         "<DesiredFirstTrackNumberEnqueued>0</DesiredFirstTrackNumberEnqueued><EnqueueAsNext>0</EnqueueAsNext>",
                         euri, s_meta) >= an) return 0;
    char first[12] = "";
    // a streaming playlist takes the speaker a few seconds to add (it asks the service): 2.5 s gave
    // up on it, then the other forms and the Mac each waited too (19 Dec 7:54 AM, the bridge's log:
    // "AddURIToQueue: speaker didn't answer (timed out)" three times)
    snprintf(s_args, TX_CAP, "<InstanceID>0</InstanceID>%s", a);
    if (!soap(c->ip, &AVT, "AddURIToQueue", s_args, QUEUE_ADD_MS)) return 0;
    sp_text(s_rx, "FirstTrackNumberEnqueued", first, sizeof(first));
    return atoi(first) > 0 ? atoi(first) : 1;
}

bool sd_play(const char *uri, const char *meta, const char *where, const char *group)
{
    // groups as they are now: queue calls work only on a group's leader (a member says 800)
    if (!uri || !*uri || !bufs() || !sd_refresh(true)) return false;
    const sp_zone_t *z = where && *where ? zone(where) : NULL;
    if (!z) z = room();
    const sp_zone_t *c = coord_of(z);
    if (c != z) ESP_LOGI(TAG, "replay in %s: its group's leader is %s", z->name, c->name);
    if (group && strchr(group, '|')) {   // every room it played on, back together (owner, 11 Dec 11:16)
        char g[256], lead[48], ja[128];
        snprintf(g, sizeof(g), "%s", group);
        snprintf(lead, sizeof(lead), "%s", c->uuid);
        snprintf(ja, sizeof(ja), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", lead);
        for (char *sv = NULL, *nm = strtok_r(g, "|", &sv); nm; nm = strtok_r(NULL, "|", &sv)) {
            const sp_zone_t *m = zone(nm);
            if (!m || !strcmp(m->coord, lead) || !strcmp(m->uuid, lead)) continue;   // gone, or with it already
            ESP_LOGI(TAG, "replay: %s joins %s", m->name, c->name);
            if (!avt(m->ip, "SetAVTransportURI", ja)) ESP_LOGW(TAG, "replay: %s didn't join", m->name);
        }
        s_err[0] = 0;   // a room that didn't join doesn't make the replay a refusal
    }
    if (strcasecmp(s_room, z->name)) {   // the keychain follows it: the chip, controls and errors name it
        snprintf(s_room, sizeof(s_room), "%s", z->name);
        cache_save();
    }
    bool queue = !strncmp(uri, "x-rincon-cpcontainer:", 21) || !strncmp(uri, "file:", 5) || !strncmp(uri, "x-file-cifs:", 12);
    static char a[TX_CAP - 512];   // PSRAM (extram.lf)
    bool ok;
    if (!queue) {   // a station or a stream: straight on
        static char euri[600];
        if (sp_escape(euri, sizeof(euri), uri) < 0 || sp_escape(s_meta, META_CAP, meta ? meta : "") < 0) return false;
        if (snprintf(a, sizeof(a), "<CurrentURI>%s</CurrentURI><CurrentURIMetaData>%s</CurrentURIMetaData>", euri, s_meta) >= (int)sizeof(a)) return false;
        ok = avt(c->ip, "SetAVTransportURI", a);
    } else {
        // a playlist or album. Added FIRST, and only then the old songs go: if the speaker
        // refuses it, the queue is left as it was (11 Dec 9:36: clearing first left it empty)
        int first = enqueue(c, uri, meta, a, sizeof(a));
        if (!first) {   // the form Sonos reports isn't always one it takes back: the queueable one
            static char uri2[300], meta2[META_CAP / 2];
            for (int k = 0; !first && sp_queue_alt(uri, meta, s_apple_sn, k, uri2, sizeof(uri2), meta2, sizeof(meta2)); k++) {
                ESP_LOGI(TAG, "replay: trying the queueable form %d of that link", k + 1);
                first = enqueue(c, uri2, meta2, a, sizeof(a));
            }
        }
        ok = first > 0;
        if (ok && first > 1) {
            snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><UpdateID>0</UpdateID><StartingIndex>1</StartingIndex>"
                     "<NumberOfTracks>%d</NumberOfTracks>", first - 1);
            soap(c->ip, &AVT, "RemoveTrackRangeFromQueue", a, 2500);   // the old songs, now the new ones are in
        }
        if (ok) {
            snprintf(a, sizeof(a), "<CurrentURI>x-rincon-queue:%s#0</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", c->uuid);
            ok = avt(c->ip, "SetAVTransportURI", a);
            avt(c->ip, "Seek", "<Unit>TRACK_NR</Unit><Target>1</Target>");
        }
    }
    ok = ok && avt(c->ip, "Play", "<Speed>1</Speed>");
    ESP_LOGI(TAG, "played a Recent entry in %s: %s", z->name, ok ? "ok" : *s_err ? "the speaker said no" : "no answer");
    group_states(true);
    return ok;
}
