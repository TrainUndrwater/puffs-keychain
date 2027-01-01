// sonos_direct.c: see sonos_direct.h. The XML side is sonos_parse.c (host-tested).
#include "sonos_direct.h"
#include "use_log.h"
#include "music_log.h"
#include "sonos_parse.h"
#include "sonos_test.h"
#include "recents_logic.h"
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/select.h>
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
// PSRAM is short too (11 Dec: 2 KB free with Music open, so speaker requests couldn't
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
#define SEARCH_GAP_MS 60000      // known speakers that stay silent: the home network searched at most this often
#define MAX_TRIES  3              // speakers asked per refresh (each can take a timeout)
static char s_hosts[MAX_HOSTS][16];
static int s_nh;
static char s_room[40];                             // the room the keychain controls
static struct { char coord[32]; bool playing, tv; char line[64]; } s_g[SP_MAX_ZONES];
static int s_ng;
static esp_http_client_handle_t s_http;            // one socket, kept open per speaker
static bool s_sent;                                  // the last request went out whole, answered or not
// a speaker that stops answering, and when it does again: a line each (its place by id, never its name)
static struct { char ip[16]; int64_t since; int asks; } s_quiet[4];
static int speaker_no(const char *ip)
{
    int n = 1, me = -1;
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].ip, ip)) me = i;
    for (int i = 0; i < s_nz && me >= 0; i++) n += strcmp(s_z[i].uuid, s_z[me].uuid) < 0;
    return me < 0 ? 0 : n;
}
static void speaker_heard(const char *ip, bool answered, int64_t asked)
{
    int k = -1, room = 0;
    for (int i = 0; i < 4; i++) {
        if (s_quiet[i].since && !strcmp(s_quiet[i].ip, ip)) k = i;
        if (!s_quiet[i].since || s_quiet[i].since < s_quiet[room].since) room = i;
    }
    if (answered) {
        if (k < 0) return;
        use_log("speaker %d: answers again after %d s (%d asks with no answer)", speaker_no(ip), (int)((asked - s_quiet[k].since + 500) / 1000), s_quiet[k].asks);
        s_quiet[k].since = 0;
    } else if (k >= 0) s_quiet[k].asks++;
    else {
        snprintf(s_quiet[room].ip, sizeof(s_quiet[room].ip), "%s", ip);
        s_quiet[room].since = asked;
        s_quiet[room].asks = 1;
        use_log("speaker %d: no answer", speaker_no(ip));
    }
}
static bool s_once;                                  // Next and Previous: once whole on the wire, never again by soap itself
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
        music_log("no room for the speaker buffers, PSRAM largest %u KB: the Mac's way", (unsigned)(lz_largest(NULL) / 1024));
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
        music_log("internal memory low: no speaker request, %u B", (unsigned)free_int);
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

static bool known_in(char (*hosts)[16], int n, const char *ip)
{
    for (int i = 0; i < n; i++) if (!strcmp(hosts[i], ip)) return true;
    return false;
}
static void add_host(const char *ip)
{
    if (!sp_is_ip(ip)) return;
    if (known_in(s_hosts, s_nh, ip)) return;
    if (s_nh < MAX_HOSTS) snprintf(s_hosts[s_nh++], sizeof(s_hosts[0]), "%s", ip);
}

// one that says it's there now: asked first, and never dropped for an old address (29 Dec: with 3 old ones ahead of it,
// or the list full of them, a speaker that had moved was never asked)
static void found_host(const char *ip)
{
    if (!sp_is_ip(ip)) return;
    int at = 0;
    while (at < s_nh && strcmp(s_hosts[at], ip)) at++;
    if (at == s_nh) at = s_nh < MAX_HOSTS ? s_nh++ : MAX_HOSTS - 1;   // full: the last, the longest unheard
    memmove(s_hosts[1], s_hosts[0], sizeof(s_hosts[0]) * at);
    snprintf(s_hosts[0], sizeof(s_hosts[0]), "%s", ip);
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
    int fresh = 0;
    for (int i = 0; i < n; i++) {
        if (sp_is_ip(ips[i]) && !known_in(s_hosts, s_nh, ips[i])) { found_host(ips[i]); fresh++; }
    }
    if (fresh) {
        ESP_LOGI(TAG, "%d speakers from the Mac", fresh);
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
    if (known_in(s_hosts, s_nh, ip)) return true;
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
static int plays_itself(const char *ip, char *with, char *head, size_t n);
// The answer's body in s_rx; false if the speaker didn't answer 200.
static bool soap(const char *ip, const svc_t *svc, const char *action, const char *args, int timeout_ms)
{
    int64_t asked = now_ms();
    s_sent = false;
    if (!known_ip(ip) || !sd_heap_ok() || !bufs()) { miss(action, "not asked: memory or address", asked); return false; }   // (its buffers made on first use)
    bool reads = !strncmp(action, "Get", 3) || !strcmp(action, "Browse");
    bool tests = music_test_mine();
    if ((tests || music_test_job()) && !reads && strstr(action, "Volume")) { miss(action, "not sent: the silent test sets no volume", asked); return false; }   // it puts none back
    if (music_test_held() && (!reads || music_test_other())) return false;   // the silent test has stopped: nothing more for it, and somebody's own request doesn't wait for it
    if (music_test_mine() && (!strcmp(action, "BecomeCoordinatorOfStandaloneGroup") || !strcmp(action, "DelegateGroupCoordinationTo") ||
                              !strcmp(action, "SetAVTransportURI") || !strcmp(action, "RemoveAllTracksFromQueue"))) {   // each would end what plays there: looked at right before
        char with[64], head[64];
        int on = plays_itself(ip, with, head, sizeof(with));
        if (on < 0) return false;                  // (no answer is no "nothing plays")
        if (!sonos_test_may(ip, on > 0, with, head)) return false;   // somebody plays there, or has just put it with that one
        if (!sonos_test_told(ip, action, args)) return false;   // (it couldn't be kept on record)
    }
    s_rx[0] = 0;
    if (sp_soap_body(s_tx, TX_CAP, svc->urn, action, args) < 0) { music_log("%s: too long", action); return false; }
    char url[96], hdr[160];
    snprintf(url, sizeof(url), "http://%s:1400%s", ip, svc->path);
    if (!s_http) {
        esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = timeout_ms,
                                         .buffer_size = 2048, .buffer_size_tx = 2048, .keep_alive_enable = true };
        s_http = esp_http_client_init(&cfg);
        if (!s_http) { music_log("%s: no memory for a connection", action); miss(action, "no memory", asked); return false; }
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
    if (s_once) esp_http_client_close(s_http);   // its own new connection: one kept open may be dead, and it can't be sent again
    bool ok = false, answered = false, sent = false;
    s_err[0] = 0;
    // Twice at most: the speakers close a kept-open connection after an answer, and the next
    // request on it then fails at once (11 Dec: every second request "no answer", GetTransportInfo
    // fine, GetPositionInfo right after it not). A failed send gets a fresh connection, once.
    for (int attempt = 0; attempt < 2 && !answered; attempt++) {
        if (attempt) esp_http_client_close(s_http);   // drop the dead socket; the next open reconnects
        int64_t t0 = now_ms();
        if (tests && !reads && !sonos_test_own(ip, args)) { http_drop(); miss(action, "not sent: not a room of the silent test", asked); return false; }
        if (esp_http_client_open(s_http, len) != ESP_OK) continue;
        if (!reads && music_test_job() && !sonos_test_leaves(!strcmp(action, "Play") ? 'P' : 'G', ip)) {   // it has stopped meanwhile (the looks above and the connection take seconds)
            http_drop();
            miss(action, "not sent: the silent test has stopped", asked);
            return false;
        }
        if (esp_http_client_write(s_http, s_tx, len) != len) continue;
        sent = true;
        if (esp_http_client_fetch_headers(s_http) < 0) {
            // closed under us = fails at once: send again. A slow failure (a timeout) may have
            // reached the speaker, so a Next isn't sent twice: no retry.
            if (s_once || now_ms() - t0 > 400) break;
            continue;
        }
        answered = true;
        int got = 0, k;
        while (got < RX_CAP - 1 && (k = esp_http_client_read(s_http, s_rx + got, RX_CAP - 1 - got)) > 0) got += k;
        s_rx[got] = 0;
        ok = esp_http_client_get_status_code(s_http) == 200;
        if (got >= RX_CAP - 1) music_log("%s: a speaker's answer cut, over %d bytes", action, RX_CAP);
        if (!esp_http_client_is_complete_data_received(s_http)) esp_http_client_close(s_http);
    }
    s_sent = sent;
    speaker_heard(ip, answered, asked);
    if (tests) sonos_test_asked(ip, action, asked, !answered ? 0 : ok ? 200 : 500, s_http);
    if (!answered) http_drop();   // a fresh connection next time
    if (!ok) miss(action, !sent ? "couldn't connect" : !answered ? "no answer" : !s_rx[0] ? "empty" : "error", asked);
    if (!ok && s_rx[0]) {   // the speaker said no: why (its UPnP code)
        sp_fault(s_rx, s_err, sizeof(s_err));
        music_log("%s: a speaker said no (UPnP %.8s)", action, *s_err ? s_err : "?");
    } else if (!ok) music_log("speaker: %s", s_miss);
    return ok;
}
// The silent test's request: does it play, by its own word or its leader's? 1, 0, -1 no answer. One that follows says PLAYING also while its
// leader is paused, and the one it follows may have been put with another one itself, or left, between two answers: nobody plays till it's sure.
// with: the one it follows; head: the one that really leads it, "" itself
static int plays_itself(const char *ip, char *with, char *head, size_t n)
{
    char at[16], st[24], uri[64];
    snprintf(at, sizeof(at), "%s", ip);
    with[0] = head[0] = 0;
    for (int k = 0; k < 4; k++) {
        if (!soap(at, &AVT, "GetTransportInfo", "<InstanceID>0</InstanceID>", 1500)) return -1;
        sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
        int on = sonos_state(st);
        if (on < 0) return -1;
        if (!on && k) return 0;
        if (!soap(at, &AVT, "GetMediaInfo", "<InstanceID>0</InstanceID>", 1500) || !sp_text(s_rx, "CurrentURI", uri, sizeof(uri))) return -1;
        bool follows = !strncmp(uri, "x-rincon:", 9);
        if (!k && follows) snprintf(with, n, "%s", uri + 9);
        if (!on) return 0;
        if (follows) snprintf(head, n, "%s", uri + 9);
        if (!follows) {                            // once more: it may have followed when it was asked
            if (!soap(at, &AVT, "GetTransportInfo", "<InstanceID>0</InstanceID>", 1500)) return -1;
            sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
            return sonos_state(st) < 0 ? -1 : sonos_state(st) > 0;
        }
        at[0] = 0;
        for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].uuid, uri + 9)) snprintf(at, sizeof(at), "%s", s_z[i].ip);
        if (!*at) return -1;
    }
    return -1;                                     // round and round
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
    int found = 0;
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
    while (now_ms() < end && live_state() != LIVE_CONNECTING) {
        int n = recv(s, s_rx, 1023, 0);
        if (n <= 0) continue;
        s_rx[n] = 0;
        if (sp_ssdp_ip(s_rx, ip, sizeof(ip))) { found_host(ip); found++; }
    }
    close(s);
    ESP_LOGI(TAG, "search: %d answers", found);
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

// The rooms of a start: one leads, the others join while the music is looked for or plays already (sd_form, sd_join_step)
typedef struct { char uuid[32], name[40], ip[16]; int64_t at; int tries, had, set; bool in, off, tried, take, tv, was_in, out; int64_t seen; } mate_t;   // off: its TV is on, so left out. take: it plays all the same; tv: and it is on.
                                   // out: taken out so the first room starts by itself; seen: when its TV was asked about, before its turn to join
                                   // had: its volume before it was set to the group's (set), till it is in; -1: it wasn't
static mate_t s_mate[SP_MAX_ZONES];
static char s_took[256];           // "Den|Loft": off their TV and in the group by this request already
static char s_apart[256];          // "Den|Loft": rooms to ask about first, never to come along
static int s_nm;
static char s_lead[32], s_lead_ip[16];
static int64_t s_lead_until;                        // till then who is in the group is asked of the leader first
static bool s_join_on;
static bool s_level;               // they join music that plays already and goes on: at its volume (mate_level)
static atomic_llong s_join_hold;                    // till then nobody joins: the search was told the group's number, and a join may change it
#define LEAD_FIRST_MS (2 * 60 * 1000)
// The room that music starts on by itself (31 Dec: some speakers play only when they start first and the others are added
// after). A private setting; none: nothing of this happens. While s_solo.on the others wait: WAITS for the order's music, WENT: the
// speaker is told to play or was seen to, and they join as soon as its position moves
enum { SOLO_NONE, SOLO_WAITS, SOLO_WENT };
static char s_first[48];
static bool s_first_over;          // it didn't start for this request: the others play, and it joins them
static struct { int on; char uuid[32], ip[16], back[32], pos[12], out[256], all[256]; int64_t since, go_at; bool loaded, undo; } s_solo;   // back: whom it followed; out: who was with it; all: every room asked for

bool sd_refresh(bool fresh)
{
    if (now_ms() < s_quiet_until) return false;
    if (s_nz && !fresh && now_ms() - s_topo_at < TOPO_MS) return true;
    bool ok = false, waits = false;
    int tries = 0;
    if (*s_lead_ip && now_ms() < s_lead_until) ok = topology_from(s_lead_ip);
    for (int pass = 0; pass < 2 && !ok; pass++) {
        if (pass == 1) {   // none of the known ones answered: they may have new addresses. Search the home network
            static int64_t searched;
            if (s_nz && searched && now_ms() - searched < SEARCH_GAP_MS) break;
            if (live_state() == LIVE_CONNECTING) { waits = true; break; }   // a talk's link first, on the same Wi-Fi and memory. Music asked for in it searches then
            if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < HEAP_FLOOR) break;   // its answers land in internal RAM: never at a call's cost
            searched = now_ms();
            ssdp();
        }
        for (int i = 0; i < s_nh && !ok && tries < MAX_TRIES; i++, tries++) ok = topology_from(s_hosts[i]);
        for (int i = 0; i < s_nz && !ok && tries < MAX_TRIES; i++, tries++) ok = topology_from(s_z[i].ip);
        if (pass == 0) tries = 0;   // the search's finds get their own tries
    }
    if (!waits) s_topo_at = now_ms();   // else the old addresses would pass for just heard
    if (!ok && !waits) {
        s_quiet_until = now_ms() + QUIET_MS;
        music_log("no speaker answered: the Mac's way for a while, %d addresses known", s_nh);
    }
    if (ok) {   // remember every room's address for the next start
        char was[MAX_HOSTS][16];
        int before = s_nh, now = 0;
        memcpy(was, s_hosts, sizeof(was));
        for (int i = 0; i < s_nz; i++) now += !known_in(was, before, s_z[i].ip);
        if (now) {                                  // these first, then the older ones there is room for
            s_nh = 0;
            for (int i = 0; i < s_nz; i++) add_host(s_z[i].ip);
            for (int i = 0; i < before; i++) add_host(was[i]);
            cache_save();
        }
    }
    return ok;
}

bool sd_known(void) { return s_nz > 0; }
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
        s_g[s_ng].tv = false;
        snprintf(s_g[s_ng].coord, sizeof(s_g[0].coord), "%s", s_z[i].coord);
        char st[24] = "";
        if (avt(s_z[i].ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
        s_g[s_ng].playing = !strcmp(st, "PLAYING") || !strcmp(st, "TRANSITIONING");
        if (s_g[s_ng].playing && avt(s_z[i].ip, "GetPositionInfo", NULL)) {
            static char didl[2048];
            char t[64], c[8], a[8], art[8], turi[160] = "";
            sp_text(s_rx, "TrackURI", turi, sizeof(turi));
            if (!sp_is_music(turi)) {   // a TV or line-in: not music
                char ht[16] = "";
                s_g[s_ng].playing = false;
                if (sp_tv_in_use(turi, "") && soap(s_z[i].ip, &DP, "GetZoneInfo", "", 2500)) sp_text(s_rx, "HTAudioIn", ht, sizeof(ht));   // on, or only left on that input?
                s_g[s_ng].tv = *ht && sp_tv_in_use(turi, ht);
                s_ng++;
                continue;
            }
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

static void level_note(const char *lead, int v), level_moved(void);   // the joining rooms' (below)
static int volume_of(const char *ip)   // -1: no answer (it used to be 0: a quiet room that isn't)
{
    char v[8] = "";
    if (soap(ip, &RC, "GetVolume", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000))
        sp_text(s_rx, "CurrentVolume", v, sizeof(v));
    return *v ? atoi(v) : -1;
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
        vol = *v ? atoi(v) : -1;
    } else vol = volume_of(z->ip);
    level_note(c->uuid, vol);
    // a TV (HDMI/optical) or line-in "plays" too: for the keychain that's not music (12 Dec)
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
    if (vol >= 0) jki(&b, "volume", vol);   // not known: left out
    jstr(&b, "members"); jraw(&b, ":[");
    for (int i = 0; i < s_nz; i++) {
        if (strcmp(s_z[i].coord, z->coord)) continue;
        jraw(&b, "{");
        jkv(&b, "name", s_z[i].name);
        int mv = members ? volume_of(s_z[i].ip) : -1;   // asked only while the Speakers sheet is up
        if (mv >= 0) jki(&b, "volume", mv);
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
        bool tv = false;
        for (int k = 0; k < s_ng; k++) if (!strcmp(s_g[k].coord, m->coord)) { gl = s_g[k].line; tv = s_g[k].tv; }
        char line[96];
        if (lead != m && playing) snprintf(line, sizeof(line), "Playing with %s", lead->name);
        else if (playing) snprintf(line, sizeof(line), "Playing · %s", *gl ? gl : "music");
        else snprintf(line, sizeof(line), "Idle");
        jraw(&b, "{");
        jkv(&b, "name", m->name);
        jkv(&b, "line", line);
        jkv(&b, "with", lead != m ? lead->name : "");
        jkb(&b, "playing", playing);
        jkb(&b, "tv", tv);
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
static bool queue_ask(const sp_zone_t *c)   // its queue's size and version, into s_rx
{
    static const svc_t CD = { "/MediaServer/ContentDirectory/Control", "urn:schemas-upnp-org:service:ContentDirectory:1" };
    return soap(c->ip, &CD, "Browse", "<ObjectID>Q:0</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>dc:title</Filter>"
                "<StartingIndex>0</StartingIndex><RequestedCount>1</RequestedCount><SortCriteria></SortCriteria>", 2500);
}
static int queue_length(const sp_zone_t *c)
{
    char n[12] = "";
    if (queue_ask(c)) sp_text(s_rx, "TotalMatches", n, sizeof(n));
    return atoi(n);
}
bool sd_awake(const char *lead)   // one short question, to that one alone: a speaker that loads new music answers nothing meanwhile
{
    const sp_zone_t *z = NULL;
    for (int i = 0; i < s_nz && !z; i++) if (!strcmp(s_z[i].uuid, lead)) z = &s_z[i];
    if (s_rx) s_rx[0] = 0;
    return !z || avt(z->ip, "GetTransportInfo", NULL) || (s_rx && s_rx[0]);   // (a no is an answer too)
}
// Each question of a reading once more when its answer got lost: only a whole reading decides anything, and with one answer in five
// lost two of three readings were none (30 Dec). At most MARK_MISSES in one reading, so a leader that falls silent is noticed
#define MARK_MISSES 3
static bool mark_ask(const sp_zone_t *c, const char *action, int *left)   // NULL: its queue
{
    for (;;) {
        if (action ? avt(c->ip, action, NULL) : queue_ask(c)) return true;
        if (sd_refused() || (*left)-- <= 0) return false;
        sd_ask_again();
    }
}
bool sd_mark(sf_mark_t *m, const char *lead)
{
    int left = MARK_MISSES;
    char up[12] = "", n[12] = "", tr[12] = "";
    memset(m, 0, sizeof(*m));
    const sp_zone_t *z = NULL, *c;
    if (!sd_refresh(true)) return false;
    if (!lead) z = room();
    else for (int i = 0; i < s_nz && !z; i++) if (!strcmp(s_z[i].uuid, lead)) z = &s_z[i];   // whatever Music shows meanwhile
    c = z ? coord_of(z) : NULL;
    if (!c) return false;
    snprintf(m->group, sizeof(m->group), "%s", z->group);
    snprintf(m->lead, sizeof(m->lead), "%s", c->uuid);
    if (!mark_ask(c, "GetTransportInfo", &left)) return false;
    sp_text(s_rx, "CurrentTransportState", m->state, sizeof(m->state));
    char status[48] = "";
    sp_text(s_rx, "CurrentTransportStatus", status, sizeof(status));
    m->error = *status && strcmp(status, "OK");
    if (!mark_ask(c, "GetMediaInfo", &left)) return false;
    sp_text(s_rx, "CurrentURI", m->uri, sizeof(m->uri));
    if (!mark_ask(c, "GetPositionInfo", &left)) return false;
    sp_text(s_rx, "Track", tr, sizeof(tr));
    sp_text(s_rx, "RelTime", m->pos, sizeof(m->pos));
    m->track = atoi(tr);
    if (!mark_ask(c, NULL, &left)) return false;
    sp_text(s_rx, "UpdateID", up, sizeof(up));
    sp_text(s_rx, "TotalMatches", n, sizeof(n));
    m->update = (unsigned)strtoul(up, NULL, 10);
    m->songs = atoi(n);
    return m->ok = *m->state && *up && *n && *tr && *m->pos && strlen(m->uri) < sizeof(m->uri) - 1;   // (one cut short can't be compared)
}
static bool named(const char *names, const char *name)
{
    size_t l = strlen(name);
    for (const char *p = names; *p; p += strcspn(p, "|"), p += *p == '|') if (strcspn(p, "|") == l && !strncmp(p, name, l)) return true;
    return false;
}
static bool has_first(const char *names)            // the room that starts by itself is one of "Den|Loft"
{
    size_t l = strlen(s_first);
    for (const char *p = names; l && *p; p += strcspn(p, "|"), p += *p == '|') if (strcspn(p, "|") == l && !strncasecmp(p, s_first, l)) return true;
    return false;
}
static int heard_at(const char *ip)   // 1: it can be heard, 0: at volume 0, 2: muted, -1: not known. Only reads
{
    char v[8] = "", m[4] = "";
    if (!soap(ip, &RC, "GetVolume", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000)) return -1;
    sp_text(s_rx, "CurrentVolume", v, sizeof(v));
    if (!*v) return -1;
    if (!atoi(v)) return 0;
    if (!soap(ip, &RC, "GetMute", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000)) return -1;
    sp_text(s_rx, "CurrentMute", m, sizeof(m));
    return strcmp(m, "1") ? 1 : 2;
}
bool sd_silent(const char *names)
{
    const sp_zone_t *z = room();
    int n = 0;
    for (int i = 0; i < s_nz; i++) {
        if (names ? !named(names, s_z[i].name) : !z || strcmp(s_z[i].coord, z->coord)) continue;
        int h = heard_at(s_z[i].ip);
        if (h < 0 || h == 1) return false;             // not known: nothing said
        n++;
    }
    return n > 0;
}
#define ZERO_MS 3000                                   // the rooms that answer in this time
int sd_zero(const char *names, int *of, int *muted, char *out, size_t n)
{
    const sp_zone_t *z = room();
    int zero = 0;
    *of = *muted = 0;
    out[0] = 0;
    for (int64_t end = now_ms() + ZERO_MS, i = 0; i < s_nz; i++) {
        if (names ? !named(names, s_z[i].name) : !z || strcmp(s_z[i].coord, z->coord)) continue;
        ++*of;
        int h = now_ms() < end ? heard_at(s_z[i].ip) : -1;
        if (h < 0 || h == 1) continue;
        zero++;
        *muted += h == 2;
        size_t k = strlen(out);
        snprintf(out + k, n - k, "%s%s", k ? ", " : "", s_z[i].name);
    }
    return zero;
}

bool sd_start(const char *lead)                        // Play, once, to that leader: what it has loaded
{
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].uuid, lead)) return avt(s_z[i].ip, "Play", "<Speed>1</Speed>");
    return false;
}

// Play on the group. If the speaker has nothing loaded (11 Dec: a failed replay had emptied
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
bool sd_group_exact(const char *names, char *out, size_t n)
{
    out[0] = 0;
    const sp_zone_t *z = *names ? NULL : room();
    int want = 0, in = 0;
    for (const char *p = names; *p; p += strcspn(p, "|"), p += *p == '|') want++;
    for (int i = 0; i < s_nz && !z; i++) if (named(names, s_z[i].name)) z = &s_z[i];
    if (!z) return false;
    for (int i = 0; i < s_nz && *names; i++) {
        if (strcmp(s_z[i].coord, z->coord)) continue;
        if (!named(names, s_z[i].name)) return false;
        in++;
    }
    if (in == want) snprintf(out, n, "%s", z->group);
    return *out != 0;
}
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
static int tv_is(const char *ip)   // 1: its TV is on, 0: it isn't, -1: no answer
{
    char uri[24] = "", ht[16] = "";
    if (!avt(ip, "GetMediaInfo", NULL)) return -1;
    sp_text(s_rx, "CurrentURI", uri, sizeof(uri));
    if (!sp_tv_in_use(uri, "")) return 0;   // another source: nothing more to ask
    if (soap(ip, &DP, "GetZoneInfo", "", 2500)) sp_text(s_rx, "HTAudioIn", ht, sizeof(ht));
    return sp_tv_in_use(uri, ht);
}
static bool tv_on(const char *ip) { return tv_is(ip) > 0; }
bool sd_tv_on(void)
{
    const sp_zone_t *z = room();
    return z && tv_on(coord_of(z)->ip);
}

// Several rooms' volume, in proportion (sp_vol_group), each by its own SetVolume and within its own limit: Sonos's
// SetGroupVolume scales every member, so one could pass its limit. by: louder or quieter by so much, else to target.
// from: the group's volume before, for the ring, the buttons, the slider, louder and quieter. -1: a number they said, which goes as it
// always did, by the same amount (sp_vol_plan). g: the drag it belongs to (0: none): the levels it began at are read once and kept, so down and up again is the same balance
#define BAL_MS 60000
static struct { unsigned g; int n; char id[16][sizeof(((sp_zone_t *)0)->uuid)]; int base[16], at[16]; bool still[16]; int64_t ms; } s_bal;
static bool vol_rooms(const int *idx, int n, int target, int by, unsigned g, int from, int *silent)
{
    int caps[16], nv[16], top = 0, sum = 0, known = 0;
    bool said = from < 0 && !by;
    bool same = g && s_bal.g == g && s_bal.n == n && now_ms() - s_bal.ms < BAL_MS, ok = true;
    for (int k = 0; k < n; k++) same = same && !strcmp(s_bal.id[k], s_z[idx[k]].uuid);
    if (!same) {
        s_bal.g = g;
        s_bal.n = n;
        for (int k = 0; k < n; k++) { snprintf(s_bal.id[k], sizeof(s_bal.id[k]), "%s", s_z[idx[k]].uuid); s_bal.base[k] = -1; }
    }
    *silent = 0;
    level_moved();
    for (int k = 0; k < n; k++) {
        const sp_zone_t *m = &s_z[idx[k]];
        caps[k] = sp_room_cap(m->name);
        if (caps[k] > top) top = caps[k];
        if (s_bal.base[k] < 0) {
            char mute[4] = "";
            int v = volume_of(m->ip);
            if (!said && v > 0 && soap(m->ip, &RC, "GetMute", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000)) sp_text(s_rx, "CurrentMute", mute, sizeof(mute));
            if (!said && v > 0 && !*mute) v = -1;         // no answer: left alone (taken for 0, the others were turned up to make up for it)
            s_bal.base[k] = s_bal.at[k] = v;
            s_bal.still[k] = !strcmp(mute, "1");
        }
        if (s_bal.base[k] < 0) { ++*silent; continue; }
        sum += s_bal.base[k];
        known++;
    }
    if (!known) return false;
    int avg = (2 * sum + known) / (2 * known);
    if (by) target = avg + by;
    if (target < 0) target = 0;
    if (target > top && (said || target >= avg)) target = said || avg < top ? top : avg;   // at or past their limits (the Sonos app): louder never turns them down
    if (said) {
        int cur[16], cp[16], out[16], j = 0;
        for (int k = 0; k < n; k++) if (s_bal.base[k] >= 0) { cur[j] = s_bal.base[k]; cp[j++] = caps[k]; }
        sp_vol_plan(cur, cp, j, target, out);
        for (int k = 0, i = 0; k < n; k++) nv[k] = s_bal.base[k] >= 0 ? out[i++] : -1;
    } else sp_vol_group(s_bal.base, s_bal.still, caps, n, target, from, nv);
    for (int k = 0; k < n; k++) {
        if (nv[k] < 0 || nv[k] == s_bal.at[k]) continue;
        char a[96];
        snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>%d</DesiredVolume>", nv[k]);
        bool took = soap(s_z[idx[k]].ip, &RC, "SetVolume", a, 2000);
        s_bal.at[k] = took ? nv[k] : -1;         // (not taken: sent again with the next)
        ok &= took;
    }
    s_bal.ms = now_ms();
    return ok;
}
bool sd_vol_rooms(const char *names, int by)
{
    if (!sd_refresh(false)) return false;
    int idx[16], n = 0, silent = 0;
    for (int i = 0; i < s_nz && n < 16; i++) if (named(names, s_z[i].name)) idx[n++] = i;
    return n && vol_rooms(idx, n, 0, by, 0, -1, &silent) && !silent;
}
static bool set_volume(const sp_zone_t *z, const char *how)   // "23": a number they said; moved from where it is: "23 <drag, 0: none> <the volume it began at>"
{
    int v = 0, from = -1;
    unsigned g = 0;
    sscanf(how ? how : "0", "%d %u %d", &v, &g, &from);
    char a[96];
    if (group_size(z) > 1) {
        if (from < 0) v = sp_vol_clamp(v, group_cap(z));   // (moved: vol_rooms does, with what they are at by now)
        int idx[16], n = 0, silent;
        for (int i = 0; i < s_nz && n < 16; i++) if (!strcmp(s_z[i].coord, z->coord)) idx[n++] = i;
        return vol_rooms(idx, n, v, 0, g, from, &silent);
    }
    if (from >= 0) {   // one room, moved: up from where it is, not from an old number
        int idx = (int)(z - s_z), silent;
        return vol_rooms(&idx, 1, v, 0, g, from, &silent);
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

// Next and Previous (30 Dec: never two songs on for one press). The track is read first; an order with no
// answer is looked for in what the speaker plays: another track, or the same one from its start, and it was done. Still the
// same twice, over a second apart, by a speaker that answers again: it was lost, and goes out once more. Never a third time,
// and never by the Mac once it went out (sd_sent)
#define SKIP_MS 9000             // all of it: then it's "no answer"
#define SKIP_GAP_MS 600
typedef struct { bool ok; int track, at; char uri[160]; } skip_at_t;
static skip_at_t skip_read(const char *ip)
{
    skip_at_t r = { 0 };
    char n[12] = "", pos[16] = "";
    int h = 0, m = 0, s = 0;
    if (!avt(ip, "GetPositionInfo", NULL)) return r;
    sp_text(s_rx, "Track", n, sizeof(n));
    sp_text(s_rx, "TrackURI", r.uri, sizeof(r.uri));
    sp_text(s_rx, "RelTime", pos, sizeof(pos));
    r.track = atoi(n);
    r.at = sscanf(pos, "%d:%d:%d", &h, &m, &s) == 3 ? h * 3600 + m * 60 + s : -1;
    r.ok = *n != 0;
    return r;
}
static bool s_skip_sent;
static bool skip(const char *ip, const char *what)
{
    int64_t end = now_ms() + SKIP_MS;
    s_skip_sent = false;
    skip_at_t was = skip_read(ip);
    if (!was.ok) { s_err[0] = 0; return false; }   // silent before it: not sent into that
    for (int turn = 0; turn < 2; turn++) {
        s_once = true;
        bool ok = avt(ip, what, NULL);
        s_once = false;
        s_skip_sent |= s_sent;
        if (ok || *s_err || !s_sent) return ok;    // taken; refused; or it never went out
        for (int same = 0; same < 3;) {            // no answer: did it happen?
            if (now_ms() >= end) { s_err[0] = 0; return false; }
            vTaskDelay(pdMS_TO_TICKS(SKIP_GAP_MS));
            skip_at_t is = skip_read(ip);
            if (!is.ok) { same = 0; continue; }
            if (is.track != was.track || strcmp(is.uri, was.uri) || (is.at >= 0 && is.at < was.at)) {
                music_log("%s: no answer, but it was done", what);
                return true;
            }
            same++;
        }
        music_log("%s: no answer and the same track: %s", what, turn ? "left at that" : "once more");
    }
    s_err[0] = 0;
    return false;
}
bool sd_skip_sent(void) { return s_skip_sent; }

bool sd_act(const char *a, const char *v)
{
    s_skip_sent = false;
    // play and pause: groups as they are now (changed in the Sonos app? a member says 800)
    if (!sd_refresh(!strcmp(a, "play") || !strcmp(a, "pause"))) return false;
    const sp_zone_t *z = room(), *c = coord_of(z);
    if (!strcmp(a, "play")) return play_group(c);
    if (!strcmp(a, "pause")) return avt(c->ip, "Pause", NULL);
    if (!strcmp(a, "next")) return skip(c->ip, "Next");
    if (!strcmp(a, "prev")) return skip(c->ip, "Previous");
    if (!strcmp(a, "vol")) return set_volume(z, v);
    if (!strcmp(a, "shuffle")) return set_mode(c, v && (!strcmp(v, "1") || !strcmp(v, "true")), NULL);
    if (!strcmp(a, "repeat")) return set_mode(c, -1, v && (!strcmp(v, "all") || !strcmp(v, "one")) ? v : "off");
    return false;
}

static int level_of(const char *ip)   // -1: it doesn't tell (volume_of says 0 then)
{
    char v[8] = "";
    return soap(ip, &RC, "GetVolume", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000) && sp_text(s_rx, "CurrentVolume", v, sizeof(v)) && *v ? atoi(v) : -1;
}
static bool plays_now(const char *ip)
{
    for (int k = 0; k < 3; k++) {                      // (between two songs it may say something else for a moment)
        char st[20] = "";
        if (k) vTaskDelay(pdMS_TO_TICKS(500));
        if (avt(ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
        if (!strcmp(st, "PLAYING")) return true;
        if (!strcmp(st, "STOPPED") || !strcmp(st, "PAUSED_PLAYBACK") || !strcmp(st, "NO_MEDIA_PRESENT")) return false;
    }
    return false;
}
// ---- a room that joins music that plays comes in at the group's volume, the number the ring shows, not at what it was last at
// (31 Dec). Set before it joins, within its own limit; the others keep theirs. Rooms of a start (sd_form) only when what plays goes on, never for new music.
#define JOIN_SAME_MS 5000   // several asked in at once: all get what the group was at before the first
static struct { char lead[sizeof(((sp_zone_t *)0)->uuid)]; int v; int64_t joined; } s_lvl = { .v = -1 };   // last known. Worker only
static void level_note(const char *lead, int v)
{
    const bool same = !strcmp(s_lvl.lead, lead);
    if (v < 0 || (same && s_lvl.joined && now_ms() - s_lvl.joined < JOIN_SAME_MS)) return;
    snprintf(s_lvl.lead, sizeof(s_lvl.lead), "%s", lead);
    s_lvl.v = v;
    s_lvl.joined = 0;
}
static int group_level(const sp_zone_t *c)   // no answer: the last known of this group, -1: none
{
    char v[8] = "";
    if (group_size(c) == 1) level_note(c->uuid, level_of(c->ip));
    else if (soap(c->ip, &GRC, "GetGroupVolume", "<InstanceID>0</InstanceID>", 2000) && sp_text(s_rx, "CurrentVolume", v, sizeof(v)) && *v) level_note(c->uuid, atoi(v));
    return !strcmp(s_lvl.lead, c->uuid) ? s_lvl.v : -1;
}
static void level_moved(void) { s_lvl.joined = 0; }   // someone changed a volume: it is read again
static bool level_set(const char *ip, int v)
{
    char a[96];
    snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>%d</DesiredVolume>", v);
    return soap(ip, &RC, "SetVolume", a, 2000);
}
// false: it may be louder than the music, so it doesn't join. had: what it was at when that was changed, -1: it wasn't
static bool join_level(const sp_zone_t *z, const sp_zone_t *c, int *had)
{
    int own = level_of(z->ip), want = group_level(c);
    *had = -1;
    if (want < 0) return false;
    want = sp_vol_clamp(want, sp_room_cap(z->name));
    if (own == want) return true;
    if (level_set(z->ip, want)) {
        *had = own;
        own = level_of(z->ip);
    }
    return own >= 0 && own <= want;   // not taken, but quieter: it comes in as it is
}
static void join_done(const char *ip, const char *lead, bool in, int had)
{
    if (in) { if (!strcmp(s_lvl.lead, lead)) s_lvl.joined = now_ms(); }
    else if (had >= 0) level_set(ip, had);
}
bool sd_svol(const char *name, int v)
{
    if (!sd_refresh(false)) return false;
    level_moved();
    const sp_zone_t *m = zone(name);
    if (!m) return false;
    char a[96];
    int cap = sp_room_cap(m->name);   // that speaker's own limit; set higher: down from there
    v = v > sp_vol_cap(cap) ? sp_vol_from(v, volume_of(m->ip), cap) : sp_vol_clamp(v, cap);
    snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><Channel>Master</Channel><DesiredVolume>%d</DesiredVolume>", v);
    return soap(m->ip, &RC, "SetVolume", a, 2000);
}

// In or out of the music, exactly: a wish that is so already does nothing, so one with no answer may be sent again
bool sd_room_in(const char *name, bool in)
{
    if (!sd_refresh(false)) return false;
    const sp_zone_t *z = zone(name), *cur = room();
    if (!z || !cur) return false;
    const sp_zone_t *c = coord_of(cur);
    bool ok;
    int had = -1;
    if (in == !strcmp(z->coord, cur->coord)) return true;
    if (strcmp(z->coord, cur->coord)) {   // not in the music: it joins the group
        char a[128];
        if (plays_now(c->ip) && !join_level(z, c, &had)) { join_done(z->ip, c->uuid, false, had); return false; }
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
    // (11 Dec: Sonos grouped it, the keychain's tick didn't move)
    char zn[48], cn[48], zu[48], zip[16], cu[48];
    snprintf(zip, sizeof(zip), "%s", z->ip);
    snprintf(cu, sizeof(cu), "%s", c->uuid);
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
    if (joining) {
        if (!ok) {                        // no answer isn't a no: as the speakers say it now
            sd_refresh(true);
            const sp_zone_t *zz = zone(zn);
            ok = zz && !strcmp(zz->coord, cu);
        }
        join_done(zip, cu, ok, had);
    }
    group_states(true);
    return ok;
}

static void mate_add(int i)                       // room i is to play with the others
{
    mate_t *m = &s_mate[s_nm++];
    strlcpy(m->uuid, s_z[i].uuid, sizeof(m->uuid));
    strlcpy(m->name, s_z[i].name, sizeof(m->name));
    strlcpy(m->ip, s_z[i].ip, sizeof(m->ip));
    m->had = -1;
}

// ---- several rooms by voice, the Mac off
int sd_names(const char **out, int max)
{
    int n = s_nz < max ? s_nz : max;
    for (int i = 0; i < n; i++) out[i] = s_z[i].name;
    return n;
}
static int marked(const char *names, bool *want)   // want[i]: s_z[i] is one of "Den|Loft"
{
    int c = 0;
    for (int i = 0; i < s_nz; i++) {
        size_t l = strlen(s_z[i].name);
        want[i] = false;
        for (const char *p = names; *p; p += strcspn(p, "|"), p += *p == '|')
            if (strcspn(p, "|") == l && !strncmp(p, s_z[i].name, l)) want[i] = true;
        c += want[i];
    }
    return c;
}
static void name_add(char *out, size_t n, const char *name)
{
    size_t k = strlen(out);
    snprintf(out + k, n - k, "%s%s", k ? ", " : "", name);
}
// Speakers that took an order and then stood there with nothing new loaded: not the leader again for a while, if another
// room can be. In memory only: a restart forgets it. No name or id of one is ever logged
#define BAD_LEAD_MS (6LL * 3600 * 1000)
static struct { char uuid[32]; int64_t until; } s_bad[4];
void sd_lead_failed(const char *lead)
{
    int k = 0;
    for (int i = 0; i < 4; i++) {
        if (!strcmp(s_bad[i].uuid, lead)) { k = i; break; }
        if (s_bad[i].until < s_bad[k].until) k = i;    // else the oldest one's place
    }
    snprintf(s_bad[k].uuid, sizeof(s_bad[k].uuid), "%s", lead);
    s_bad[k].until = now_ms() + BAD_LEAD_MS;
}
static void leads_failed(bool *bad)
{
    for (int i = 0; i < s_nz; i++) {
        bad[i] = false;
        for (int k = 0; k < 4; k++) bad[i] |= s_bad[k].until > now_ms() && !strcmp(s_bad[k].uuid, s_z[i].uuid);
    }
}
// Who is in a group is asked of its leader alone: the sound goes where its own list says. (30 Dec: every room was asked
// till all said the same; one missed answer on weak Wi-Fi, and after 10 s the music was never even ordered)
static const sp_zone_t *by_id(const char *uuid)
{
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].uuid, uuid)) return &s_z[i];
    return NULL;
}
static bool leads(const char *ip, const char *uuid)     // it answers, and says that it leads (s_z is its list then)
{
    if (!topology_from(ip)) return false;
    const sp_zone_t *z = by_id(uuid);
    return z && !strcmp(z->coord, uuid);
}
static bool leads_by(const char *ip, const char *uuid, int64_t by)   // asked until by, once at least
{
    while (!leads(ip, uuid)) {
        if (now_ms() >= by) return false;
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    return true;
}
static bool alone(const char *ip) { return avt(ip, "BecomeCoordinatorOfStandaloneGroup", NULL); }
static int first_in(const bool *in)              // the room that starts by itself, if it is one of these
{
    if (!*s_first || s_first_over || music_test_mine()) return -1;   // (the silent test takes no such room: sonos_test.c)
    for (int i = 0; i < s_nz; i++) if (in[i] && !strcasecmp(s_z[i].name, s_first)) return i;
    return -1;
}
static mate_t *mate(const char *uuid)
{
    for (int k = 0; k < s_nm; k++) if (!strcmp(s_mate[k].uuid, uuid)) return &s_mate[k];
    return NULL;
}
static bool ours(const sp_zone_t *z) { const mate_t *m = mate(z->uuid); return m && !m->off; }
static bool strangers(const char *lead, bool *apart)    // rooms not asked for are in its group; apart: one to ask about first
{
    bool any = false;
    *apart = false;
    for (int i = 0; i < s_nz; i++) {
        if (strcmp(s_z[i].coord, lead) || ours(&s_z[i])) continue;
        any = true;
        *apart |= named(s_apart, s_z[i].name);
    }
    return any;
}
#define FORM_MS 10000            // all of it: past this nothing more is sent, and nothing starts
#define LEAD_MS 4500             // one leader's share of it: a silent one, and the next best is asked
#define HAND_OVER_MS 6000        // DelegateGroupCoordinationTo: six rooms took 2.1 and 2.9 s to say yes (29 Dec)
#define FORM_SETTLE_MS 5000      // Sonos reports a new grouping a moment later
static bool stands(const char *ip)                      // it says that it doesn't play
{
    char st[20] = "";
    if (avt(ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
    return *st && !sonos_state(st);
}
static bool lead_ready(const mate_t *l, int64_t by, bool solo)     // it says that it leads, and that nobody is with it who wasn't asked for. solo: nobody at all
{
    for (int round = 0;; round++) {
        bool apart;
        if (topology_from(l->ip)) {
            const sp_zone_t *z = by_id(l->uuid);
            if (z && strcmp(z->coord, l->uuid)) {                        // it played along with another one
                if (solo && !*s_solo.back) snprintf(s_solo.back, sizeof(s_solo.back), "%s", z->coord);
                alone(l->ip);
            } else if (z && solo && group_size(z) > 1 && (round < 4 || strangers(l->uuid, &apart))) {   // they leave it, so what it has loaded stays with it. (One that can't be reached stays)
                const bool on = !stands(l->ip);
                for (int i = 0; i < s_nz && now_ms() < by; i++) {
                    if (strcmp(s_z[i].coord, l->uuid) || !strcmp(s_z[i].uuid, l->uuid)) continue;
                    mate_t *m = mate(s_z[i].uuid);
                    alone(s_z[i].ip);
                    if (on) avt(s_z[i].ip, "Pause", NULL);               // never on with its own old queue; refused when it stands still
                    if (!m || m->out) continue;
                    m->out = true;
                    if (!named(s_solo.out, m->name)) { strlcat(s_solo.out, *s_solo.out ? "|" : "", sizeof(s_solo.out)); strlcat(s_solo.out, m->name, sizeof(s_solo.out)); }
                }
            } else if (z && solo) return true;
            else if (z && !strangers(l->uuid, &apart)) return true;
            else if (z && (apart || round > 1)) alone(l->ip);            // they don't go, so it does
            else if (z) for (int i = 0; i < s_nz && now_ms() < by; i++) if (!strcmp(s_z[i].coord, l->uuid) && !ours(&s_z[i])) alone(s_z[i].ip);
        }
        if (now_ms() >= by) return false;
        vTaskDelay(pdMS_TO_TICKS(round ? 250 : 80));
    }
}
#define JOIN_TRIES 5
#define JOIN_MS (90 * 1000)
static int64_t s_join_from, s_list_at;                  // s_list_at: when the leader is asked who is in, 0: nobody was asked to join since
static int s_hush_left;                                 // looks at the rooms in s_apart that couldn't be confirmed quiet
// Whoever was set to the group's volume and hasn't come: back to its own, unless somebody has turned it since
static void levels_back(void)
{
    bool any = false;
    for (int k = 0; k < s_nm; k++) any |= !s_mate[k].in && s_mate[k].had >= 0;
    if (!any) return;
    bool heard = topology_from(s_lead_ip);             // (it may be in by now)
    for (int k = 0; k < s_nm; k++) {
        mate_t *m = &s_mate[k];
        if (m->in || m->had < 0) continue;
        const sp_zone_t *z = heard ? by_id(m->uuid) : NULL;
        m->in = z && !strcmp(z->coord, s_lead);
        int v = m->in ? 0 : level_of(m->ip);
        if (!m->in && (v < 0 || v == m->set)) join_done(m->ip, s_lead, false, m->had);
        m->had = -1;
    }
    s_err[0] = 0;
}
// A room that is about to join what plays: at the group's volume. false: not now, it could be louder than that
static bool mate_level(mate_t *m)
{
    const sp_zone_t *z = by_id(m->uuid), *c = by_id(s_lead);
    char st[20] = "";
    int had;
    if (!z || !c || !avt(s_lead_ip, "GetTransportInfo", NULL)) return false;
    sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
    if (sonos_state(st) < 0) return false;
    if (!sonos_state(st)) return true;                 // it has been stopped since: nothing to be as loud as
    bool ok = join_level(z, c, &had);
    if (had >= 0) {
        if (m->had < 0 || had != m->set) m->had = had; // (asked again: its own is the first one, or what somebody has turned it to since)
        m->set = sp_vol_clamp(s_lvl.v, sp_room_cap(m->name));
    }
    return ok;
}
void sd_join_stop(void)
{
    levels_back();
    if (s_solo.on) s_solo.undo = true;                 // it never got to the others: sd_first_back
    s_solo.on = SOLO_NONE;
    s_join_on = s_level = false;
    s_nm = s_hush_left = 0;
    s_apart[0] = 0;
}
static bool follow(const char *ip, const char *uuid)
{
    char a[128];
    snprintf(a, sizeof(a), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", uuid);
    return avt(ip, "SetAVTransportURI", a);
}
// Its music never came, or something else is wanted: the rooms are together again as they were. but: rooms asked for by now
static void solo_back(const char *but)
{
    s_solo.on = SOLO_NONE;
    if (!s_solo.undo) return;
    s_solo.undo = false;
    if ((!*s_solo.out && !*s_solo.back) || !topology_from(s_solo.ip)) return;
    const sp_zone_t *f = by_id(s_solo.uuid), *b = by_id(s_solo.back);
    if (!f || strcmp(f->uuid, f->coord)) return;       // somebody has grouped it since
    int n = 0;
    if (*s_solo.back) { if (b && !strcmp(b->uuid, b->coord) && group_size(f) == 1 && !named(but, f->name) && !named(but, b->name) && stands(f->ip)) n += follow(f->ip, b->uuid); }
    else for (int i = 0; i < s_nz; i++) {
        const sp_zone_t *z = &s_z[i];
        if (named(s_solo.out, z->name) && !named(but, z->name) && !strcmp(z->uuid, z->coord) && group_size(z) == 1 && stands(z->ip)) n += follow(z->ip, s_solo.uuid);
    }
    s_err[0] = 0;
    s_topo_at = 0;
    if (n) use_log("music: first room: nothing came of it, %d put together again", n);
}
static void lead_is(const mate_t *l, int64_t t0)        // s_z: its own list
{
    int in = 0, all = 0;
    snprintf(s_lead, sizeof(s_lead), "%s", l->uuid);
    snprintf(s_lead_ip, sizeof(s_lead_ip), "%s", l->ip);
    s_lead_until = now_ms() + LEAD_FIRST_MS;
    snprintf(s_room, sizeof(s_room), "%s", l->name);
    for (int k = 0; k < s_nm; k++) {
        const sp_zone_t *z = by_id(s_mate[k].uuid);
        s_mate[k].in = s_mate[k].was_in = z && !strcmp(z->coord, s_lead);
        s_mate[k].tries = 0;
        s_mate[k].at = 0;
        all += !s_mate[k].off;
        in += s_mate[k].in;
    }
    s_join_on = in < all || s_hush_left;
    s_level = false;
    s_join_from = t0;
    s_list_at = 0;
    s_topo_at = now_ms();
    s_state_at = 0;
    s_err[0] = 0;
    cache_save();
    const sp_zone_t *z = by_id(s_lead);
    use_log("music: rooms: the leader is ready (%s), %d of %d with it, %d ms", z && z->wired ? "wired" : "Wi-Fi", in, all, (int)(now_ms() - t0));
}
static bool may_hand(const sp_zone_t *c)                // music that plays is left alone
{
    char st[20] = "";
    if (avt(c->ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
    return !strcmp(st, "STOPPED") || !strcmp(st, "PAUSED_PLAYBACK");
}
static sd_lead_t hand_over(const sp_zone_t *c, int to, bool *refused)   // c's group and what it has loaded go to s_z[to]
{
    char uuid[32], ip[16], old[32], oip[16], a[160];
    snprintf(uuid, sizeof(uuid), "%s", s_z[to].uuid);
    snprintf(ip, sizeof(ip), "%s", s_z[to].ip);
    snprintf(old, sizeof(old), "%s", c->uuid);
    snprintf(oip, sizeof(oip), "%s", c->ip);
    snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><NewCoordinator>%s</NewCoordinator><RejoinGroup>1</RejoinGroup>", uuid);
    bool sent = soap(oip, &AVT, "DelegateGroupCoordinationTo", a, HAND_OVER_MS);
    *refused = !sent && *s_err;
    return !*refused && leads_by(ip, uuid, now_ms() + FORM_SETTLE_MS) ? SD_LEAD_MOVED : leads_by(oip, old, now_ms() + 4000) ? SD_LEAD_KEPT : SD_LEAD_LOST;
}
void sd_take_new(void) { s_took[0] = 0; }
sd_form_t sd_form(const char *names, const char *apart, const char *take, bool unsure, bool goes_on, char *tv, size_t n)
{
    int64_t t0 = now_ms(), end = t0 + FORM_MS;
    bool want[SP_MAX_ZONES], plays[SP_MAX_ZONES], bad[SP_MAX_ZONES], answered = false;
    tv[0] = 0;
    sd_join_stop();
    if (!has_first(names) || s_first_over) solo_back(names);
    if (!sd_refresh(true) || !marked(names, want)) return SD_FORM_SILENT;   // as they are grouped now
    if (!s_solo.undo) s_solo.back[0] = s_solo.out[0] = 0;   // (tried again: who was with it is known from before)
    s_solo.undo = false;
    bool as_led = false;                                 // it couldn't be given the lead: as they are
    if (goes_on) group_states(false);        // (asked again only when a room was taken out just now: another one may lead what plays)
    snprintf(s_apart, sizeof(s_apart), "%s", apart ? apart : "");
    s_hush_left = unsure ? 6 : 0;
    memset(s_mate, 0, sizeof(s_mate));
    for (int i = 0; i < s_nz; i++) if (want[i]) mate_add(i);
    for (int k = 0; k < s_nm; k++) {
        mate_t *m = &s_mate[k];
        const sp_zone_t *z = by_id(m->uuid);
        m->tried = s_first_over && !strcasecmp(m->name, s_first);
        m->take = take && named(take, m->name) && !named(s_took, m->name);
        m->tv = m->take && z && !strcmp(z->coord, z->uuid) && tv_is(m->ip) > 0;
    }
    for (int turn = 0; turn < 2 * SP_MAX_ZONES && now_ms() < end; turn++) {
        int left = 0, l = -1;
        bool same = true, stay = false, any = false, out[SP_MAX_ZONES];
        for (int i = 0; i < s_nz; i++) {
            const mate_t *m = mate(s_z[i].uuid);
            want[i] = m && !m->off && !m->tried;
            left += want[i];
            plays[i] = !strcmp(s_z[i].uuid, s_z[i].coord) && group_playing(s_z[i].uuid);
            out[i] = want[i];                           // of these, the ones that aren't grouped with a room to ask about first
            for (int k = 0; unsure && k < s_nz; k++) if (!strcmp(s_z[k].coord, s_z[i].coord) && named(s_apart, s_z[k].name)) out[i] = false;
        }
        if (!left) break;
        bool other = false, on = false;                 // one whose TV is on leads only when no other can
        for (int i = 0; i < s_nz; i++) other |= want[i] && !mate(s_z[i].uuid)->tv;
        for (int i = 0; i < s_nz; i++) {
            if (other && want[i] && mate(s_z[i].uuid)->tv) want[i] = out[i] = false;
            any |= out[i];
        }
        leads_failed(bad);
        for (int i = 0; i < s_nz; i++) on |= want[i] && group_playing(s_z[i].coord);
        const int f = s_nm > 1 && !as_led && !(goes_on && on) ? first_in(unsure ? out : want) : -1;   // (what plays already goes on as it is)
        if (f >= 0) {
            l = f;
            same = false;
            if (goes_on && strcmp(s_z[f].coord, s_z[f].uuid)) {   // what its group has loaded comes along with the lead
                bool no;
                const sp_zone_t *c = coord_of(&s_z[f]);
                sd_lead_t r = may_hand(c) ? hand_over(c, f, &no) : SD_LEAD_KEPT;
                if (r == SD_LEAD_LOST) break;
                as_led = r == SD_LEAD_KEPT;
                turn = -1;
                continue;
            }
        } else if (turn == 0) {                                // exactly them already: the one that leads them
            const char *c = NULL;
            for (int i = 0; i < s_nz && !c; i++) if (want[i]) c = s_z[i].coord;
            for (int i = 0; i < s_nz; i++) same &= want[i] == !strcmp(s_z[i].coord, c);
            for (int i = 0; same && i < s_nz; i++) if (!strcmp(s_z[i].uuid, c)) l = i;
            const sp_zone_t *z = now_ms() < s_lead_until ? by_id(s_lead) : NULL;   // asked for again: the one that was ready stays it
            if (z && (stay = (unsure && any ? out : want)[z - s_z] && !bad[z - s_z])) l = z - s_z;
        } else same = stay = false;
        const char *set = music_test_mine() ? sonos_test_lead() : "";            // the silent test compares leaders
        for (int i = 0; l < 0 && *set && i < s_nz; i++) if (want[i] && !strcasecmp(s_z[i].name, set)) l = i;
        if (l < 0) l = sp_pick_lead(s_z, s_nz, unsure && any ? out : want, plays, bad);
        mate_t *m = mate(s_z[l].uuid);
        m->tried = true;
        int t = strcmp(s_z[l].coord, s_z[l].uuid) ? 0 : tv_is(m->ip);
        if (t > 0 && m->take) { t = 0; use_log("music: rooms: one takes over from its TV, they named it"); }
        if (t > 0) { m->off = true; name_add(tv, n, m->name); }
        if (t < 0) music_log("group: a leader didn't answer, the next one");
        if (t < 0 && l == f) s_first_over = true;       // (it is said, and it is asked in for as long as one that didn't start)
        if (t) continue;
        answered = true;
        int64_t by = now_ms() + LEAD_MS;
        if (!lead_ready(m, by < end ? by : end, l == f)) { s_first_over |= l == f; continue; }
        const bool alone_ = l == f;                     // (s_z is its own list by now)
        lead_is(m, t0);
        if (alone_) {
            s_solo.on = SOLO_WAITS;
            s_solo.loaded = goes_on;
            s_solo.since = now_ms();
            snprintf(s_solo.uuid, sizeof(s_solo.uuid), "%s", m->uuid);
            snprintf(s_solo.ip, sizeof(s_solo.ip), "%s", m->ip);
            snprintf(s_solo.all, sizeof(s_solo.all), "%s", names);
            use_log("music: first room: it starts by itself, %d ms", (int)(now_ms() - t0));   // no name
        }
        s_level = goes_on && plays[l] && !music_test_mine();   // it played as they asked, and its leader stays
        return same && !stay && !alone_ && !as_led && sd_lead_better(NULL) == SD_LEAD_LOST ? SD_FORM_NOT : SD_FORMED;
    }
    bool tvs = s_nm > 0;
    for (int k = 0; k < s_nm; k++) tvs &= s_mate[k].off;
    sd_join_stop();
    s_topo_at = 0;
    return tvs ? SD_FORM_TV : answered ? SD_FORM_NOT : SD_FORM_SILENT;
}
// The leader's own list, right before an order: it still leads (its group's id in out), and no room to ask about first is with it.
// 0: not so; -1: no answer
int sd_lead_ok(char *out, size_t n)
{
    char id[32] = "", ip[16] = "";
    bool set = now_ms() < s_lead_until && *s_lead;
    const sp_zone_t *z = room(), *c = set ? by_id(s_lead) : z ? coord_of(z) : NULL;
    out[0] = 0;
    if (c) { snprintf(id, sizeof(id), "%s", c->uuid); snprintf(ip, sizeof(ip), "%s", c->ip); }
    if (!*ip || !topology_from(ip)) return -1;
    z = by_id(id);
    if (!z || strcmp(z->coord, id)) return 0;
    snprintf(out, n, "%s", z->group);
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].coord, id) && named(s_apart, s_z[i].name)) return 0;
    return 1;
}
bool sd_group_muted(bool *plays)
{
    const sp_zone_t *z = by_id(s_lead);
    char ip[SP_MAX_ZONES][16], head[16] = "";
    int n = 0;
    if (!z) z = room();
    if (!z) return false;
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].coord, z->coord)) snprintf(ip[n++], sizeof(ip[0]), "%s", s_z[i].ip);
    for (int k = 0; k < s_nz; k++) if (!strcmp(s_z[k].uuid, z->coord)) snprintf(head, sizeof(head), "%s", s_z[k].ip);
    for (int i = 0; i < n; i++) {
        char m[4] = "";
        if (!soap(ip[i], &RC, "GetMute", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000)) return false;
        sp_text(s_rx, "CurrentMute", m, sizeof(m));
        if (strcmp(m, "1")) return false;
        if (strcmp(ip[i], head)) continue;         // (one that follows says PLAYING also while its leader is paused: 30 Dec)
        char with[64], by[64];
        int on = plays_itself(ip[i], with, by, sizeof(with));
        if ((*plays = on > 0) || on < 0) return false;
    }
    return n > 0 && *head;
}
int sd_zones(sp_zone_t *out, int max, char *name, size_t n)
{
    int c = s_nz < max ? s_nz : max;
    memcpy(out, s_z, sizeof(*out) * c);
    snprintf(name, n, "%s", s_room);
    return c;
}
bool sd_lead_wired(void) { const sp_zone_t *z = room(), *c = z ? coord_of(z) : NULL; return c && c->wired; }
void sd_with_lead(int *in, int *all)
{
    *in = *all = 0;
    for (int k = 0; k < s_nm; k++) { *all += !s_mate[k].off; *in += s_mate[k].in; }
}
void sd_not_with_lead(char *tv, char *late, size_t n)
{
    tv[0] = late[0] = 0;
    for (int k = 0; k < s_nm; k++) if (!s_mate[k].in) name_add(s_mate[k].off ? tv : late, n, s_mate[k].name);
}
static int join_over(const char *how)
{
    int in, all;
    levels_back();
    sd_with_lead(&in, &all);
    use_log("music: rooms: %s: %d of %d play together, %d ms", how, in, all, (int)(now_ms() - s_join_from));
    s_join_on = false;
    return -1;
}
#define SOLO_MOVES_MS 3000       // it says that it plays, and its position isn't told: the others join all the same
#define SOLO_PLAY_MS 12000       // Play on what was loaded: a real one took 5 s
#define SOLO_KEEP_MS (150 * 1000)   // nobody said that anything started, or that it didn't
#define SEEN_MS 20000
static int late_ms(int64_t now) { return now - s_join_from < 60000 ? 1500 : 4000; }   // till a first room that didn't start is told again to join: it most likely wakes soon
static void give_on(void)        // what was loaded doesn't start there: another room leads it, if this one still speaks
{
    bool want[SP_MAX_ZONES], none[SP_MAX_ZONES] = { 0 }, no;
    s_solo.on = SOLO_NONE;
    s_join_from = now_ms();
    use_log("music: first room: what was loaded didn't start there");
    if (!sd_awake(s_solo.uuid)) return;                // it says nothing: they join it, and play when it does
    for (int k = 0; k < s_nm; k++) if (!s_mate[k].in && !s_mate[k].off) follow(s_mate[k].ip, s_solo.uuid);
    vTaskDelay(pdMS_TO_TICKS(500));
    if (!topology_from(s_solo.ip)) return;
    for (int i = 0; i < s_nz; i++) want[i] = !strcmp(s_z[i].coord, s_solo.uuid) && strcmp(s_z[i].uuid, s_solo.uuid) && ours(&s_z[i]);
    const sp_zone_t *c = by_id(s_solo.uuid);
    int to = sp_pick_lead(s_z, s_nz, want, none, none);
    if (!c || to < 0 || !may_hand(c)) return;
    mate_t *m = mate(s_z[to].uuid);
    if (hand_over(c, to, &no) != SD_LEAD_MOVED) return;
    lead_is(m, now_ms());
    s_first_over = true;
    avt(m->ip, "Play", "<Speed>1</Speed>");
    s_err[0] = 0;
}
static int solo_step(void)       // the first room is by itself; 0: it plays, so the others join now
{
    int64_t now = now_ms();
    if (s_solo.on == SOLO_WAITS) {
        if (now - s_solo.since > SOLO_KEEP_MS) { sd_join_stop(); solo_back(""); return -1; }
        for (int k = 0; k < s_nm; k++) {               // meanwhile: is a TV on there, and does it bring anybody along?
            mate_t *m = &s_mate[k];
            const sp_zone_t *z = by_id(m->uuid);
            if (m->in || m->off || m->seen || !z) continue;
            m->seen = now;
            if (strcmp(z->coord, z->uuid)) continue;
            bool others = false;
            for (int i = 0; i < s_nz; i++) others |= &s_z[i] != z && !strcmp(s_z[i].coord, z->uuid) && !ours(&s_z[i]);
            int t = m->take || m->out ? 0 : tv_is(m->ip);
            if (t > 0) { m->off = true; use_log("music: rooms: one left out, its TV is on"); }
            else if (t < 0) m->seen = 1;               // (asked again when it joins)
            else if (others) alone(m->ip);
            s_err[0] = 0;
            return 50;
        }
        return 1000;
    }
    char pos[sizeof(s_solo.pos)] = "", st[20] = "";
    const int64_t age = now - s_solo.go_at;
    if (avt(s_solo.ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
    const bool on = !strcmp(st, "PLAYING");
    if (on && avt(s_solo.ip, "GetPositionInfo", NULL)) sp_text(s_rx, "RelTime", pos, sizeof(pos));
    s_err[0] = 0;
    const bool moves = on && *pos && *s_solo.pos && strcmp(pos, s_solo.pos);
    if (on && *pos && !*s_solo.pos) snprintf(s_solo.pos, sizeof(s_solo.pos), "%s", pos);
    if (!moves && !(on && age > SOLO_MOVES_MS)) {
        if (age <= SOLO_PLAY_MS) return 200;
        if (s_solo.loaded) { give_on(); return 1; }
    }
    use_log("music: first room: it plays, the others join, %d ms after it was heard", (int)age);
    s_solo.on = SOLO_NONE;
    s_join_from = now_ms();
    return 0;
}
void sd_start_on(const char *name) { snprintf(s_first, sizeof(s_first), "%s", name); }
bool sd_first_here(char *names, size_t n, bool fresh)
{
    bool plays;
    bool here = *s_first && !s_first_over && !music_test_mine() && sd_group_of("", names, n, &plays) && has_first(names) && strchr(names, '|') && (fresh || !plays);
    if (!here) names[0] = 0;
    return here;
}
bool sd_first_of(const char *names) { return !s_first_over && !music_test_mine() && has_first(names) && strchr(names, '|'); }
bool sd_first_waits(void) { return s_solo.on == SOLO_WAITS; }
bool sd_first_late(void) { return s_first_over; }
const char *sd_first_name(void) { return s_first; }
void sd_first_plays(const char *pos)
{
    if (s_solo.on != SOLO_WAITS) return;
    s_solo.on = SOLO_WENT;
    s_solo.go_at = now_ms();
    snprintf(s_solo.pos, sizeof(s_solo.pos), "%s", pos ? pos : "");
}
bool sd_first_going(void) { return s_solo.on == SOLO_WENT; }
void sd_first_new(void) { s_first_over = false; }
void sd_first_back(void) { if (s_solo.on || s_solo.undo) { sd_join_stop(); solo_back(""); } }
sd_form_t sd_first_over(const char *apart, const char *take, bool unsure)
{
    static char all[sizeof(s_solo.all)];
    char tv[8];
    if (s_solo.on != SOLO_WAITS) return SD_FORM_NOT;
    snprintf(all, sizeof(all), "%s", s_solo.all);
    s_solo.on = SOLO_NONE;                             // (nobody is put with it again)
    s_solo.undo = false;
    s_lead_until = 0;                                  // it may say nothing: the others are asked
    s_first_over = true;
    sd_form_t r = sd_form(all, apart, take, unsure, false, tv, sizeof(tv));
    for (int k = 0; k < s_nm; k++) if (!strcasecmp(s_mate[k].name, s_first)) s_mate[k].at = now_ms() + late_ms(now_ms());   // the others first
    return r;
}
// One step for the rooms that aren't in yet: one of them is asked, or the leader who has come. Nobody waits for it, no volume is
// touched but that of a room that joins music which plays already (s_level). A room that leads others who weren't asked for leaves them first, so it brings nobody along. ms till the next; -1: done
void sd_join_hold(int ms) { atomic_store(&s_join_hold, ms ? now_ms() + ms : 0); }   // any task
int sd_join_step(void)
{
    static const int REST[] = { 1500, 3000, 6000, 12000, 12000 };
    if (!s_join_on) return -1;
    if (s_solo.on) { int ms = solo_step(); if (ms) return ms; }
    int64_t now = now_ms(), next = 0;
    if (now < atomic_load(&s_join_hold)) return 200;
    if (now - s_join_from > JOIN_MS) return join_over("no more asked");
    if (s_list_at) {
        if (now < s_list_at) return (int)(s_list_at - now);
        if (!topology_from(s_lead_ip)) { s_list_at = now_ms() + 1000; return 1000; }
        const sp_zone_t *z = by_id(s_lead);
        if (!z || strcmp(z->coord, s_lead)) return join_over("the leader follows another one now");
        for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].coord, s_lead) && named(s_apart, s_z[i].name)) {   // never: out at once, and quiet
            use_log("music: ask first: one had come along, out again");
            char ip[16];
            snprintf(ip, sizeof(ip), "%s", s_z[i].ip);
            alone(ip);
            avt(ip, "Pause", NULL);
            s_list_at = now_ms() + 250;
            return 250;
        }
        s_list_at = 0;
        for (int k = 0; k < s_nm; k++) {
            z = by_id(s_mate[k].uuid);
            bool in = z && !strcmp(z->coord, s_lead);
            if (in && !s_mate[k].in) use_log("music: rooms: one joined, %d ms, asked %d times", (int)(now_ms() - s_join_from), s_mate[k].tries);
            s_mate[k].in = in;
            if (in) s_mate[k].had = -1;
            if (in && s_mate[k].tv) {                   // off its TV: a TV that is on from now on was put on again
                s_mate[k].take = s_mate[k].tv = false;
                strlcat(s_took, *s_took ? "|" : "", sizeof(s_took));
                strlcat(s_took, s_mate[k].name, sizeof(s_took));
            }
        }
    }
    bool sent = false, open = false;
    for (int k = 0; k < s_nm && !sent; k++) {
        mate_t *m = &s_mate[k];
        if (m->in || m->off || (m->tries >= JOIN_TRIES && (m->had < 0 || m->at <= now))) continue;   // (one that was set may still come: its volume goes back after that)
        open = true;
        if (m->at > now) { if (!next || m->at < next) next = m->at; continue; }
        const sp_zone_t *z = by_id(m->uuid);
        bool head = z && !strcmp(z->coord, z->uuid), others = false;
        for (int i = 0; head && i < s_nz; i++) others |= &s_z[i] != z && !strcmp(s_z[i].coord, z->uuid) && !ours(&s_z[i]);
        const bool late = s_first_over && !strcasecmp(m->name, s_first);   // it didn't start: whenever it wakes it goes with them, never on with its own order
        m->at = now_ms() + (late ? late_ms(now) : REST[m->tries]);
        m->tries += !late;
        sent = true;
        if (late) {
            char a[160];
            snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", s_lead);
            soap(m->ip, &AVT, "SetAVTransportURI", a, 800);   // (nobody waits for a silent one)
            m->at = now_ms() + late_ms(now);
            s_err[0] = 0;
            break;
        }
        int t = head && !m->take && !m->out && !(m->seen && now - m->seen < SEEN_MS) ? tv_is(m->ip) : 0;
        if (t > 0) { m->off = true; use_log("music: rooms: one left out, its TV is on"); }
        if (t || (others && !alone(m->ip))) break;      // no answer: later again
        char a[128];
        snprintf(a, sizeof(a), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", s_lead);
        if (s_level && !m->was_in && !mate_level(m)) break;   // later again
        avt(m->ip, "SetAVTransportURI", a);
        if (s_level) join_done(m->ip, s_lead, true, -1);      // (the next ones: what the group was at before)
        m->at = now_ms() + REST[m->tries - 1];
        s_err[0] = 0;
    }
    if (sent) {                                         // all asked once more: then who is in
        bool more = false;
        for (int k = 0; k < s_nm; k++) more |= !s_mate[k].in && !s_mate[k].off && s_mate[k].tries < JOIN_TRIES && s_mate[k].at <= now_ms();
        if (!more) s_list_at = now_ms() + 300;
        return more ? 0 : 300;
    }
    if (s_hush_left) {                                  // out of the leader's list, but it never said that it is quiet
        s_hush_left--;
        for (int i = 0; i < s_nz; i++) {
            if (!named(s_apart, s_z[i].name) || strcmp(s_z[i].coord, s_z[i].uuid)) continue;
            char st[20] = "", ip[16];
            snprintf(ip, sizeof(ip), "%s", s_z[i].ip);
            if (avt(ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
            if (!strcmp(st, "PLAYING") || !strcmp(st, "TRANSITIONING")) avt(ip, "Pause", NULL);
        }
        return 1000;
    }
    if (!open) return join_over("done");
    int64_t ms = next - now_ms();
    return ms < 0 ? 0 : (int)ms;
}
sd_lead_t sd_lead_better(const char *leader)
{
    if (!sd_refresh(true)) return SD_LEAD_KEPT;
    const sp_zone_t *z = leader ? NULL : room(), *c = NULL;
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].uuid, leader ? leader : z ? z->coord : "")) c = &s_z[i];
    if (!c || strcmp(c->uuid, c->coord) || group_size(c) < 2) return SD_LEAD_KEPT;
    bool in[SP_MAX_ZONES], plays[SP_MAX_ZONES] = { 0 }, bad[SP_MAX_ZONES];
    for (int i = 0; i < s_nz; i++) in[i] = !strcmp(s_z[i].coord, c->uuid) && !(s_first_over && !strcasecmp(s_z[i].name, s_first));   // only rooms that play with it anyway
    leads_failed(bad);
    int to = sp_pick_lead(s_z, s_nz, in, plays, bad);
    if (to < 0 || &s_z[to] == c) return SD_LEAD_KEPT;
    if (!may_hand(c)) return SD_LEAD_KEPT;
    static mate_t m;
    snprintf(m.uuid, sizeof(m.uuid), "%s", s_z[to].uuid);
    snprintf(m.ip, sizeof(m.ip), "%s", s_z[to].ip);
    snprintf(m.name, sizeof(m.name), "%s", s_z[to].name);
    if (!s_join_on) {                                   // whoever is lost on the way is asked back in
        s_nm = 0;
        memset(s_mate, 0, sizeof(s_mate));
        for (int i = 0; i < s_nz; i++) if (in[i]) mate_add(i);
    }
    char keep[sizeof(s_room)];
    snprintf(keep, sizeof(keep), "%s", s_room);
    bool refused;
    sd_lead_t r = hand_over(c, to, &refused);
    s_lead_until = 0;
    if (r == SD_LEAD_MOVED) lead_is(&m, now_ms());
    if (leader && *keep) snprintf(s_room, sizeof(s_room), "%s", keep);   // (Music may show another room meanwhile)
    s_topo_at = now_ms();
    s_state_at = 0;
    s_err[0] = 0;
    music_log("lead: %s", r == SD_LEAD_MOVED ? "handed to a better room" : r == SD_LEAD_LOST ? "not known" : refused ? "refused, as it was" : "as it was");
    return r;
}
bool sd_pause_rooms(const char *names)
{
    bool want[SP_MAX_ZONES], ok = false;
    if (!sd_refresh(true) || !marked(names, want)) return false;
    for (int i = 0; i < s_nz; i++) {
        bool any = false;
        for (int k = 0; k < s_nz; k++) any = any || (want[k] && !strcmp(s_z[k].coord, s_z[i].uuid));
        if (any) ok |= avt(s_z[i].ip, "Pause", NULL) || s_err[0];   // refused: nothing played there
    }
    return ok;
}
// ---- rooms asked about first (29 Dec): out of the group before anything plays, in only on a yes
#define HUSH_MS 6000
static bool hushed(const char *ip)   // it stands still, twice in a row. A room taken out may go on with its own old queue: paused
{
    int still = 0;
    for (int64_t end = now_ms() + HUSH_MS; now_ms() < end;) {
        char st[20] = "";
        if (avt(ip, "GetTransportInfo", NULL)) sp_text(s_rx, "CurrentTransportState", st, sizeof(st));
        bool quiet = !strcmp(st, "STOPPED") || !strcmp(st, "PAUSED_PLAYBACK") || !strcmp(st, "NO_MEDIA_PRESENT");
        still = quiet ? still + 1 : 0;
        if (still == 2) return true;
        if (*st && !quiet && !avt(ip, "Pause", NULL)) avt(ip, "Stop", NULL);   // (a stream can't be paused)
        vTaskDelay(pdMS_TO_TICKS(quiet ? 500 : 150));
    }
    return false;
}
static bool leaves(const char *name, const bool *want)   // out of its group, and quiet. want: as in s_z now
{
    const sp_zone_t *z = zone(name);
    bool in[SP_MAX_ZONES], to_ok[SP_MAX_ZONES], plays[SP_MAX_ZONES] = { 0 }, bad[SP_MAX_ZONES], shares = false;
    if (!z) return false;
    for (int i = 0; i < s_nz; i++) {
        in[i] = !strcmp(s_z[i].coord, z->coord);
        to_ok[i] = in[i] && want[i];
        shares = shares || to_ok[i];
    }
    if (!shares) return true;                          // apart from them: what it plays is its own
    char ip[16], id[sizeof(z->uuid)], lu[sizeof(z->uuid)], lip[16], a[160];
    snprintf(ip, sizeof(ip), "%s", z->ip);
    snprintf(id, sizeof(id), "%s", z->uuid);
    const sp_zone_t *c = coord_of(z);
    if (c == z) {                                      // it leads: the lead goes on first, so the others keep their group
        leads_failed(bad);
        int to = sp_pick_lead(s_z, s_nz, to_ok, plays, bad);
        if (to < 0) return false;
        c = &s_z[to];
    }
    snprintf(lu, sizeof(lu), "%s", c->uuid);
    snprintf(lip, sizeof(lip), "%s", c->ip);
    if (!strcmp(z->uuid, z->coord)) {
        snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><NewCoordinator>%s</NewCoordinator><RejoinGroup>1</RejoinGroup>", lu);
        soap(ip, &AVT, "DelegateGroupCoordinationTo", a, HAND_OVER_MS);
        if (!leads_by(lip, lu, now_ms() + FORM_SETTLE_MS)) return false;
    }
    bool out = false;
    for (int64_t by = now_ms() + FORM_SETTLE_MS; !out;) {
        alone(ip);                                     // (no answer, or a no: looked at below)
        avt(ip, "Pause", NULL);                        // at once; refused when it plays nothing
        out = leads(lip, lu) && (z = by_id(id)) && strcmp(z->coord, lu);           // the leader's own list is without it
        out = out && topology_from(ip) && (z = by_id(id)) && !strcmp(z->coord, id) && group_size(z) == 1;   // and it says so itself
        if (!out && now_ms() >= by) return false;
        if (!out) vTaskDelay(pdMS_TO_TICKS(250));
    }
    return hushed(ip);
}
static bool rooms_there(const char *names, bool *at)   // every one of them is among the speakers
{
    int n = *names != 0;
    for (const char *p = names; *p; p++) n += *p == '|';
    return marked(names, at) == n;
}
bool sd_leave_out(const char *names, const char *want)
{
    bool out[SP_MAX_ZONES], w[SP_MAX_ZONES];
    char name[48];
    if (!*names) return true;
    for (const char *p = names; *p; p += strcspn(p, "|"), p += *p == '|') {
        if (!sd_refresh(true) || !rooms_there(names, out)) return false;   // (one that isn't there now may still sit in the group)
        if (want && *want) marked(want, w);
        else {
            const sp_zone_t *z = room();
            for (int i = 0; i < s_nz; i++) w[i] = z && !strcmp(s_z[i].coord, z->coord);
        }
        for (int i = 0; i < s_nz; i++) w[i] = w[i] && !out[i];
        snprintf(name, sizeof(name), "%.*s", (int)strcspn(p, "|"), p);
        if (!leaves(name, w)) return false;
    }
    s_topo_at = 0;                                     // as they are now, for what comes next
    s_state_at = 0;
    s_err[0] = 0;
    return true;
}
int sd_group_of(const char *room_, char *out, size_t n, bool *plays)
{
    *plays = false;
    out[0] = 0;
    const sp_zone_t *z = !sd_refresh(true) ? NULL : *room_ ? zone(room_) : room(), *c = z ? coord_of(z) : NULL;
    if (!c) return 0;
    int m = 0;
    for (int i = 0; i < s_nz; i++) {
        if (strcmp(s_z[i].coord, c->uuid)) continue;
        if (strlen(out) + strlen(s_z[i].name) + 2 > n) return 0;   // all of them, or not known
        if (m++) strlcat(out, "|", n);
        strlcat(out, s_z[i].name, n);
    }
    *plays = plays_now(c->ip);
    return m;
}
sd_bring_t sd_bring(const char *name, const char *with)
{
    if (!sd_refresh(true)) return SD_BRING_NOT;
    const sp_zone_t *z = zone(name), *w = zone(with), *c = w ? coord_of(w) : NULL;
    if (!z || !c) return SD_BRING_NOT;
    if (!plays_now(c->ip)) return SD_BRING_OVER;
    if (!strcmp(z->coord, c->uuid)) return SD_BROUGHT;  // it's in already
    if (tv_on(z->ip)) return SD_BRING_TV;
    int had;
    if (!join_level(z, c, &had)) { join_done(z->ip, c->uuid, false, had); return SD_BRING_LEVEL; }
    char a[128];
    char lu[sizeof(c->uuid)];
    snprintf(lu, sizeof(lu), "%s", c->uuid);
    snprintf(a, sizeof(a), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", lu);
    char id[sizeof(z->uuid)], cip[16];
    snprintf(id, sizeof(id), "%s", z->uuid);
    snprintf(cip, sizeof(cip), "%s", c->ip);
    s_apart[0] = 0;                                    // they said yes
    avt(z->ip, "SetAVTransportURI", a);
    bool ok = false;
    for (int64_t by = now_ms() + FORM_SETTLE_MS; !ok;) {
        ok = leads(cip, lu) && (z = by_id(id)) && !strcmp(z->coord, lu);
        if (ok || now_ms() >= by) break;
        vTaskDelay(pdMS_TO_TICKS(250));
    }
    if (z || (z = by_id(id))) join_done(z->ip, lu, ok, had);
    s_topo_at = now_ms();
    s_state_at = 0;
    s_err[0] = 0;
    return ok ? SD_BROUGHT : SD_BRING_NOT;
}
bool sd_svol_by(const char *name, int by)
{
    const sp_zone_t *m = sd_refresh(false) ? zone(name) : NULL;
    if (!m) return false;
    char v[8] = "";   // no answer is not 0: "quieter" would silence the room, "louder" turn it down
    if (!soap(m->ip, &RC, "GetVolume", "<InstanceID>0</InstanceID><Channel>Master</Channel>", 2000) || !sp_text(s_rx, "CurrentVolume", v, sizeof(v))) return false;
    int had = atoi(v);
    if (by > 0 && had >= sp_room_cap(m->name)) return true;   // at or past its limit (the Sonos app): left alone
    return sd_svol(name, had + by);
}

// ---- what the group was last told to play (its playlist or album): only a speaker's event says it. One is asked for, its
// first answer read, and it's let go again: a few plain sockets for a second or two, never beside a call. Only the
// speaker itself is listened to
#define EV_CONNECT_MS 2000
#define EV_WAIT_MS    3000
static bool ev_ready(int s, bool out, int ms)
{
    fd_set f;
    FD_ZERO(&f);
    FD_SET(s, &f);
    struct timeval tv = { .tv_sec = ms / 1000, .tv_usec = ms % 1000 * 1000 };
    return ms > 0 && select(s + 1, out ? NULL : &f, out ? &f : NULL, NULL, &tv) > 0;
}
static int ev_connect(const char *ip)
{
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(1400) };
    int s = sp_is_ip(ip) && inet_aton(ip, &to.sin_addr) ? socket(AF_INET, SOCK_STREAM, IPPROTO_TCP) : -1, err = 0;
    if (s < 0) return -1;
    socklen_t l = sizeof(err);
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    if (connect(s, (struct sockaddr *)&to, sizeof(to)) != 0 &&
        (errno != EINPROGRESS || !ev_ready(s, true, EV_CONNECT_MS) || getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &l) != 0 || err)) { close(s); return -1; }
    return s;
}
static int ev_read(int s, char *b, int cap, int64_t end)   // one HTTP message, whole; 0: cut short or too big
{
    int n = 0, want = -1;
    b[0] = 0;
    while (n < cap - 1 && ev_ready(s, false, (int)(end - now_ms()))) {
        int k = recv(s, b + n, cap - 1 - n, 0);
        if (k <= 0) break;
        b[n += k] = 0;
        char *h = want < 0 ? strstr(b, "\r\n\r\n") : NULL;
        if (h) {
            char *l = strcasestr(b, "\r\ncontent-length:");
            want = (int)(h + 4 - b) + (l && l < h ? atoi(l + 17) : 0);
        }
        if (want >= 0 && n >= want) return n;
    }
    return 0;
}
static const char *s_ev_why = "";   // how far the last one got, for the log
const char *sd_enqueued_why(void) { return s_ev_why; }
static bool enqueued_of(const char *ip, char *tx, size_t tn, char *rx, size_t rn, int wait_ms, char *uri, size_t un, char *meta, size_t mn, const char **why);
bool sd_enqueued(char *uri, size_t un, char *meta, size_t mn) { return sd_enqueued_at(NULL, uri, un, meta, mn); }
bool sd_enqueued_at(const char *lead, char *uri, size_t un, char *meta, size_t mn)
{
    uri[0] = meta[0] = 0;
    s_ev_why = "a call or low memory";
    if (live_busy() || !sd_heap_ok()) return false;
    s_ev_why = "the speakers didn't answer";
    if (!sd_refresh(false) || !bufs()) return false;
    const sp_zone_t *z = lead ? NULL : room();
    for (int i = 0; lead && i < s_nz && !z; i++) if (!strcmp(s_z[i].uuid, lead)) z = &s_z[i];   // whatever Music shows meanwhile
    if (!z) return false;
    char ip[16];
    snprintf(ip, sizeof(ip), "%s", coord_of(z)->ip);
    bool ok = enqueued_of(ip, s_tx, TX_CAP, s_rx, RX_CAP, EV_WAIT_MS, uri, un, meta, mn, &s_ev_why);
    s_bufs_used = (uint32_t)now_ms();
    return ok;
}
bool sd_enqueued_of(const char *ip, char *tx, size_t tn, char *rx, size_t rn, int wait_ms, char *uri, size_t un, char *meta, size_t mn)
{
    const char *why;
    return enqueued_of(ip, tx, tn, rx, rn, wait_ms, uri, un, meta, mn, &why);
}
static bool enqueued_of(const char *ip, char *tx, size_t tn, char *rx, size_t rn, int wait_ms, char *uri, size_t un, char *meta, size_t mn, const char **why)
{
    uri[0] = meta[0] = 0;
    *why = "no connection for the question";
    char sid[80] = "", me[16] = "";
    int64_t end = now_ms() + wait_ms;
    struct sockaddr_in a = { .sin_family = AF_INET };
    socklen_t l = sizeof(a);
    bool ok = false;
    int in = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP), s = -1;
    if (in < 0) return false;
    if (bind(in, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(in, 1) != 0 || getsockname(in, (struct sockaddr *)&a, &l) != 0) goto done;
    int port = ntohs(a.sin_port);
    if ((s = ev_connect(ip)) < 0) goto done;
    l = sizeof(a);
    if (getsockname(s, (struct sockaddr *)&a, &l) != 0) goto done;   // Puffs' own address, as the speaker reaches it
    inet_ntoa_r(a.sin_addr, me, sizeof(me));
    int k = snprintf(tx, tn, "SUBSCRIBE /MediaRenderer/AVTransport/Event HTTP/1.1\r\nHOST: %s:1400\r\nCALLBACK: <http://%s:%d/>\r\n"
                     "NT: upnp:event\r\nTIMEOUT: Second-60\r\nCONTENT-LENGTH: 0\r\nCONNECTION: close\r\n\r\n", ip, me, port);
    *why = "the speaker didn't take the question";
    if (send(s, tx, k, 0) != k || !ev_read(s, rx, 2048, end)) goto done;
    char *p = strcasestr(rx, "\r\nsid:");
    if (p && strstr(rx, " 200 ")) sscanf(p + 6, " %79[^\r\n]", sid);
    close(s);
    s = -1;
    if (*sid) *why = "the speaker sent nothing";
    while (*sid && !ok && ev_ready(in, false, (int)(end - now_ms()))) {
        l = sizeof(a);
        if ((s = accept(in, (struct sockaddr *)&a, &l)) < 0) break;
        char from[16] = "";
        inet_ntoa_r(a.sin_addr, from, sizeof(from));
        bool got = !strcmp(from, ip) && ev_read(s, rx, (int)rn, end) && !strncmp(rx, "NOTIFY ", 7) && strstr(rx, sid);
        if (got) {
            static const char yes[] = "HTTP/1.1 200 OK\r\nCONTENT-LENGTH: 0\r\nCONNECTION: close\r\n\r\n";
            send(s, yes, sizeof(yes) - 1, 0);
            ok = rl_event(rx, uri, un, meta, mn);
            *why = ok ? "" : "the speaker named no list";
        }
        close(s);
        s = -1;
        if (got) break;
    }
    if (*sid && (s = ev_connect(ip)) >= 0) {   // no more of them, please (it ends by itself after a minute too)
        k = snprintf(tx, tn, "UNSUBSCRIBE /MediaRenderer/AVTransport/Event HTTP/1.1\r\nHOST: %s:1400\r\nSID: %s\r\nCONNECTION: close\r\n\r\n", ip, sid);
        if (send(s, tx, k, 0) == k) ev_read(s, tx, 512, now_ms() + 1000);
    }
done:
    if (s >= 0) close(s);
    close(in);
    ESP_LOGI(TAG, "what it was told to play: %s", ok ? "heard" : *sid ? "nothing named" : "not asked");
    return ok;
}
// One question left open on a connection of its own, till that speaker is free to answer it. A speaker that loads music takes a question
// and says nothing for 17 to 25 s (30 Dec: five in a row, each given up on after 2.5 s): this one is answered the moment it can.
// What it says isn't used: only that it speaks again, so an answer can never be from before something
static struct { int s; bool on; } s_hold[SD_HOLDS];   // a second one, should the first have been lost on the way
void sd_hold_drop(int i) { if (s_hold[i].on) close(s_hold[i].s); s_hold[i].on = false; }
bool sd_hold_ask(int i, const char *lead)
{
    static const char Q[] = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body><u:GetTransportInfo xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"><InstanceID>0</InstanceID></u:GetTransportInfo></s:Body></s:Envelope>";
    char b[800];
    sd_hold_drop(i);
    const sp_zone_t *z = NULL;
    for (int k = 0; k < s_nz && !z; k++) if (!strcmp(s_z[k].uuid, lead)) z = &s_z[k];
    if (!z || !known_ip(z->ip) || !sd_heap_ok() || (s_hold[i].s = ev_connect(z->ip)) < 0) return false;
    s_hold[i].on = true;
    int k = snprintf(b, sizeof(b), "POST /MediaRenderer/AVTransport/Control HTTP/1.1\r\nHOST: %s:1400\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\n"
                     "SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#GetTransportInfo\"\r\nCONTENT-LENGTH: %d\r\nCONNECTION: close\r\n\r\n%s", z->ip, (int)sizeof(Q) - 1, Q);
    if (k < (int)sizeof(b) && send(s_hold[i].s, b, k, 0) == k) return true;
    sd_hold_drop(i);
    return false;
}
int sd_mute_ask(const char *ip)
{
    static const char Q[] = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body><u:GetMute xmlns:u=\"urn:schemas-upnp-org:service:RenderingControl:1\"><InstanceID>0</InstanceID><Channel>Master</Channel></u:GetMute></s:Body></s:Envelope>";
    char b[800];
    int s;
    if (!sp_is_ip(ip) || !sd_heap_ok() || (s = ev_connect(ip)) < 0) return -1;
    int k = snprintf(b, sizeof(b), "POST /MediaRenderer/RenderingControl/Control HTTP/1.1\r\nHOST: %s:1400\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\n"
                     "SOAPACTION: \"urn:schemas-upnp-org:service:RenderingControl:1#GetMute\"\r\nCONTENT-LENGTH: %d\r\nCONNECTION: close\r\n\r\n%s", ip, (int)sizeof(Q) - 1, Q);
    if (k < (int)sizeof(b) && send(s, b, k, 0) == k) return s;
    close(s);
    return -1;
}
void sd_mute_drop(int s) { if (s >= 0) close(s); }
int sd_mute_said(int s)
{
    char b[1200], v[4] = "";
    if (s < 0) return -1;
    if (!ev_ready(s, false, 0)) return -2;
    bool yes = ev_read(s, b, sizeof(b), now_ms() + 500) && strstr(b, " 200 ") && sp_text(b, "CurrentMute", v, sizeof(v)) && *v;
    close(s);
    return yes ? atoi(v) != 0 : -1;
}
int sd_hold_wait(int wait_ms)
{
    int open = 0, max = -1;
    fd_set r;
    FD_ZERO(&r);
    for (int i = 0; i < SD_HOLDS; i++) if (s_hold[i].on) { open++; FD_SET(s_hold[i].s, &r); if (s_hold[i].s > max) max = s_hold[i].s; }
    if (!open) return -1;
    struct timeval tv = { wait_ms / 1000, wait_ms % 1000 * 1000 };
    if (select(max + 1, &r, NULL, NULL, &tv) <= 0) return 0;
    bool spoke = false;
    for (int i = 0; i < SD_HOLDS; i++) {
        char b[256];
        if (!s_hold[i].on || !FD_ISSET(s_hold[i].s, &r)) continue;
        spoke |= recv(s_hold[i].s, b, sizeof(b), 0) > 0;   // (closed without a word: no answer)
        sd_hold_drop(i);
        open--;
    }
    if (spoke) for (int i = 0; i < SD_HOLDS; i++) sd_hold_drop(i);
    return spoke ? 1 : open ? 0 : -1;
}
int sd_group_names(char *out, size_t n, char *lead, size_t ln, char *ip, size_t in)   // "Den|Loft": the rooms playing together, its leader first
{
    const sp_zone_t *z = room(), *c = z ? coord_of(z) : NULL;
    out[0] = lead[0] = ip[0] = 0;
    if (!c) return 0;
    snprintf(lead, ln, "%s", c->name);
    snprintf(ip, in, "%s", c->ip);
    size_t k = (size_t)snprintf(out, n, "%s", c->name);
    int m = 1;
    for (int i = 0; i < s_nz; i++) {
        size_t l = strlen(s_z[i].name);
        if (&s_z[i] == c || strcmp(s_z[i].coord, c->uuid) || k + l + 2 > n) continue;
        k += (size_t)snprintf(out + k, n - k, "|%s", s_z[i].name);
        m++;
    }
    return m;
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
    // up on it, then the other forms and the Mac each waited too (19 Dec, the bridge's log:
    // "AddURIToQueue: speaker didn't answer (timed out)" three times)
    snprintf(s_args, TX_CAP, "<InstanceID>0</InstanceID>%s", a);
    if (!soap(c->ip, &AVT, "AddURIToQueue", s_args, QUEUE_ADD_MS)) return 0;
    sp_text(s_rx, "FirstTrackNumberEnqueued", first, sizeof(first));
    return atoi(first) > 0 ? atoi(first) : 1;
}

// its songs are in, from number first: the old ones out, and Play
static sd_play_t play_queue(const sp_zone_t *c, int first)
{
    char a[256];
    if (first > 1) {
        snprintf(a, sizeof(a), "<InstanceID>0</InstanceID><UpdateID>0</UpdateID><StartingIndex>1</StartingIndex>"
                 "<NumberOfTracks>%d</NumberOfTracks>", first - 1);
        soap(c->ip, &AVT, "RemoveTrackRangeFromQueue", a, 2500);   // the old songs, now the new ones are in
    }
    snprintf(a, sizeof(a), "<CurrentURI>x-rincon-queue:%s#0</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", c->uuid);
    if (!avt(c->ip, "SetAVTransportURI", a)) return SD_PLAY_UNSURE;
    avt(c->ip, "Seek", "<Unit>TRACK_NR</Unit><Target>1</Target>");
    return avt(c->ip, "Play", "<Speed>1</Speed>") ? SD_PLAY_PLAYS : SD_PLAY_UNSURE;
}
sd_play_t sd_play_rest(const char *lead, int songs)
{
    if (!sd_refresh(true)) return SD_PLAY_ADDING;
    for (int i = 0; i < s_nz; i++) if (!strcmp(s_z[i].uuid, lead)) return play_queue(&s_z[i], songs + 1);
    return SD_PLAY_ADDING;
}
sd_play_t sd_play(const char *uri, const char *meta, const char *where, const char *group)
{
    // groups as they are now: queue calls work only on a group's leader (a member says 800)
    if (!uri || !*uri || !bufs() || !sd_refresh(true)) return SD_PLAY_NOT_SENT;
    const sp_zone_t *z = where && *where ? zone(where) : NULL;
    if (!z) z = room();
    const sp_zone_t *c = coord_of(z);
    if (c != z) ESP_LOGI(TAG, "replay in %s: its group's leader is %s", z->name, c->name);
    if (group && strchr(group, '|')) {   // every room it played on, back together (11 Dec)
        char g[256], lead[48], ja[128];
        snprintf(g, sizeof(g), "%s", group);
        snprintf(lead, sizeof(lead), "%s", c->uuid);
        snprintf(ja, sizeof(ja), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", lead);
        for (char *sv = NULL, *nm = strtok_r(g, "|", &sv); nm; nm = strtok_r(NULL, "|", &sv)) {
            const sp_zone_t *m = zone(nm);
            if (!m || !strcmp(m->coord, lead) || !strcmp(m->uuid, lead)) continue;   // gone, or with it already
            ESP_LOGI(TAG, "replay: %s joins %s", m->name, c->name);
            if (!avt(m->ip, "SetAVTransportURI", ja)) music_log("replay: a room didn't join");
        }
        s_err[0] = 0;   // a room that didn't join doesn't make the replay a refusal
    }
    if (strcasecmp(s_room, z->name)) {   // the keychain follows it: the chip, controls and errors name it
        snprintf(s_room, sizeof(s_room), "%s", z->name);
        cache_save();
    }
    bool queue = !strncmp(uri, "x-rincon-cpcontainer:", 21) || !strncmp(uri, "file:", 5) || !strncmp(uri, "x-file-cifs:", 12);
    static char a[TX_CAP - 512];   // PSRAM (extram.lf)
    sd_play_t r;
    if (!queue) {   // a station or a stream: straight on
        static char euri[600];
        if (sp_escape(euri, sizeof(euri), uri) < 0 || sp_escape(s_meta, META_CAP, meta ? meta : "") < 0) return SD_PLAY_NOT_SENT;
        if (snprintf(a, sizeof(a), "<CurrentURI>%s</CurrentURI><CurrentURIMetaData>%s</CurrentURIMetaData>", euri, s_meta) >= (int)sizeof(a)) return SD_PLAY_NOT_SENT;
        if (avt(c->ip, "SetAVTransportURI", a)) r = avt(c->ip, "Play", "<Speed>1</Speed>") ? SD_PLAY_PLAYS : SD_PLAY_UNSURE;
        else r = !s_sent ? SD_PLAY_NOT_SENT : *s_err ? SD_PLAY_REFUSED : SD_PLAY_UNSURE;
    } else {
        // a playlist or album. Added FIRST, and only then the old songs go: if the speaker
        // refuses it, the queue is left as it was (11 Dec: clearing first left it empty)
        int first = enqueue(c, uri, meta, a, sizeof(a));
        if (!first && *s_err) {   // refused (no answer isn't: a second form then would be a second order). The form Sonos reports isn't always one it takes back: the queueable one
            static char uri2[300], meta2[META_CAP / 2];
            for (int k = 0; !first && *s_err && sp_queue_alt(uri, meta, s_apple_sn, k, uri2, sizeof(uri2), meta2, sizeof(meta2)); k++) {
                ESP_LOGI(TAG, "replay: trying the queueable form %d of that link", k + 1);
                first = enqueue(c, uri2, meta2, a, sizeof(a));
            }
        }
        r = first > 0 ? play_queue(c, first) : !s_sent ? SD_PLAY_NOT_SENT : *s_err ? SD_PLAY_REFUSED : SD_PLAY_ADDING;
    }
    static const char *const SAID[] = { "couldn't be asked", "the speaker said no", "no answer to the list", "no answer to Play", "ok" };
    ESP_LOGI(TAG, "played a Recent entry in %s: %s", z->name, SAID[r]);
    if (r == SD_PLAY_PLAYS) group_states(true);
    return r;
}
