// sonos_test.c: see sonos_test.h. One task asks (test_ask), another one saves, mutes, watches and puts back (test_run), by its own
// connection: it never waits for the music worker, so a mute that is gone is seen within a second. No names in any log.
#include "sonos_test.h"
#include <stdatomic.h>
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "live.h"
#include "owner_guard.h"
#include "sonos_direct.h"
#include "sonos_find.h"
#include "sonos_find_logic.h"
#include "sonos_parse.h"
#include "storage.h"
#include "sync.h"
#include "use_log.h"
#include "wallclock.h"
#include "watch.h"
#ifndef ST_NOW
#define ST_NOW time(NULL)
#endif

#define IDLE_MS     (10 * 60 * 1000)               // nobody touched Puffs for that long
#define LOST_MS     (60 * 1000)                    // an order's music may come, or start, that long after it, and after the Stop: so long all rooms stay muted
#define JOIN_MS 15000                              // a room may join so long after it was told
#define SEEN_MS     (25 * 1000)                    // looked for that long after the order, with everything back,
#define UNSEEN_MS   (120 * 1000)                   // and that long if it isn't settled
#define OLD_S       (2 * 60 * 60)                  // what is saved is that old: rooms are only unmuted
#define DEAD_MS     10000                          // a speaker that doesn't answer is asked again after that
#define DOUBT_MS     60000                         // whose doing a new group is can't be told this long after one
#define EXPLAINED_MS 15000                         // a room's group changes that long after a command of the test's
#define LEFT_FILE STORAGE_ROOT "/puffs/sonostest.left"    // a helper playlist that couldn't be deleted: no other run before it is gone, so there is never more than one run's
#define KNOWN_FILE STORAGE_ROOT "/puffs/sonostest.known"   // the playlist's name as Sonos and as the speaker says it, two numbers
#define RUN_MS      (4 * 60 * 1000)                // all of it but the putting back
#define ASK_MS      (130 * 1000)                   // the request's share
#define MAC_LOST_MS (60 * 1000)                    // the Mac takes over after 120 s without a word: Puffs has stopped by then
#define TELL_MS     (2 * 60 * 1000)                // a room still muted that long after: said
#define ALARM_MIN   30
#define RX (48 * 1024)
#define TX (16 * 1024)
#define FILE_CAP (48 * 1024)
#define ASKED 1500                                 // questions kept of a run, the first ones
#define ASKED_FILE "sonosasks.log"
// The order's own leader answers nothing while it loads (30 Dec): waited for, muted as it is, as long as its mute was read after the
// order went out. Asked that often, so that one unmuted by hand meanwhile isn't heard for long
#define QUIET_MS      20000                       // the leader loads and says nothing: one question about its mute stays open that long
#define QUIET_2ND_MS  2500                        // no answer yet: a second one beside it, in case it was lost on the way, and that one anew every QUIET_NEXT_MS
#define QUIET_NEXT_MS 6000
typedef struct { uint32_t at; uint16_t ms; int8_t rssi; char who, how; uint8_t room; char what[18]; } asked_t;

typedef struct {
    char uuid[32], ip[16], coord[32], name[40];
    int vol, mute;                                 // as saved
    int unsure;                                    // so often its queue's name wasn't told
    bool target;                                   // it is to play; else only grouped with one that is
    // what a leader has loaded
    bool loads;
    char state[20], mode[24], pos[12], list[16], uri[640], meta[3072];
    int track, songs;
    unsigned first;                                // its queue's first song (0: an empty queue). Known of every room: a leader hands its queue on
    // as the run goes
    int now_vol, in_ms;
    int64_t muted_at, heard_at, silent_at;
    bool plays, held, back, done;                  // done: its queue and its group are as they were; never touched again
    int upd;                                       // its queue's number of changes as it was saved; -1: not known
    bool fresh, tried;                             // its queue was loaded again just now; it has been told to do something
    char seen[32], odd[32], to[32];                // its leader as last seen; another one, seen once; where the test sent it
    int64_t told_at;                               // when it did that
    char to_was[32];                               // and the time before: a room may still go there, seconds later
    int64_t was_at, dead_till;                     // it didn't answer: not asked again before that
} strip_t;
typedef struct {
    char id[24], phase, own_lead[32], sent_to[32], pick[40];
    unsigned own_first;                            // the queue that the test's own order made
    unsigned theirs;                               // a person has started or grouped something in these (1 << r): that stays as it is
    unsigned own_was, p_first;                     // an earlier try's queue; the one that a person started
    unsigned moved;                                // a person has grouped these: that stays, whatever they play
    bool shown, doubted;                           // moved: the speakers showed that a person did it; it may have been the test's own late command
    bool hushed;                                   // the test's music was there and has been stopped: what plays now, somebody started
    unsigned k_order, k_name;                      // the playlist, from an earlier run: its name by Sonos' answer, and by the speaker
    unsigned seen_first;                           // of the queue that was looked at last
    unsigned title;                                // its name by this order's answer
    unsigned name_of_first, name;                  // the speaker's word for the queue with that first song
    char ask[96];                                  // after a restart: what was asked for
    long long began;                               // the time of day, s; 0: not known
    bool request, newer, emptied, old, sure, by_its_name, played, maybe, heard;   // somebody asked Puffs for something meanwhile; and that has ordered music itself; the leader's queue was seen empty after
                                                   // the order; what is saved is too old to be put back; the test's queue is known by its name
    int look;
    int64_t newer_ms;
    int64_t quiet_at, quiet_ms;                    // the leader says nothing since then; how long it did that
    struct { int s; int64_t at; } open[2];         // questions about its mute left open meanwhile; at: when, 0: none
    bool loose;                                    // its music plays where it may send nothing
    atomic_int nasked;
    asked_t asked[ASKED];
    int looks;
    unsigned led;                                  // rooms that have led the group which an order went to
    unsigned doubt, unknown;                       // (rooms whose loaded queue may be the test's or a person's)
    int64_t mac_heard;                             // its last answer, whatever it said
    int without;                                   // looks with the speakers there and the Mac not
    int64_t hush_ms, busy_ms;                      // the test's music was stopped; the Mac said that it is at it
    int goings;                                    // orders let go
    atomic_llong join_ms, play_out, going;         // the latest group command, and Play, as they left; the latest moment that an order was let go
    char newer_lead[32];                           // where somebody's own request went
    unsigned f_order, f_name;                      // the same from one run only: not sure yet
    char lead_was[32];                             // the leader before this one: an earlier order may still get there
    int upd, arr_upd, hush_upd;                    // Sonos counts each queue's changes: the one looked at last; the test's as it came; as it was stopped
    int arrived, owe;                              // so many of its orders have brought their music; after a restart: one may still be out
    int64_t arr_ms;
    int64_t ours_ms;                               // when what plays was last seen to be the test's
    int64_t name_ms;                               // since when that is looked at
    int64_t groups_ms;                             // when the groups were last read
    int n;
    strip_t r[SP_MAX_ZONES];
    char rooms[96], said[160], query[96], lead[40], names[256], first[96];
    int head, late, probe;
    bool only;                                     // others may listen elsewhere meanwhile: only its own rooms are looked at, and none of them may be grouped with another one
    // the run
    char stop[64];                                 // why it stopped early
    bool person, unmuted, started, asked_over, ordered, mac_has, recovered;
    char text[600];
    const char *how;
    int64_t mac_try, t0, ask0, owner0, mac_ms, back_ms, order_ms, last_order, group_ms, load_ms, play_ms, move_ms, all_ms, stop_ms, stopped_ms;
    int moves, last_pos, probe_said, turn, tries, stop_took, pass;
    sp_zone_t z[SP_MAX_ZONES];
    int nz;
    char rx[RX], tx[TX], args[12 * 1024], esc[10 * 1024], file[FILE_CAP], check[FILE_CAP];
} test_t;
static test_t *S;
static bool of_person(const strip_t *r) { return S->theirs >> (r - S->r) & 1; }
static atomic_bool s_on, s_hide, s_asks, s_lifted, s_held, s_theirs, s_unkept;   // s_hide: what plays, plays for the test
static int s_head = -1;
static bool s_late;
static char s_lead_want[40], s_still[40];
static atomic_bool s_has_still;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
bool sonos_test_on(void) { return atomic_load(&s_hide); }
bool sonos_test_asks(void) { return atomic_load(&s_asks); }
int sonos_test_head(int normal) { return s_head >= 0 ? s_head : normal; }
bool sonos_test_late(void) { return s_late; }
const char *sonos_test_lead(void) { return s_lead_want; }
bool sonos_test_held(void) { return atomic_load(&s_held); }
void sonos_test_lifted(void) { atomic_store(&s_lifted, true); }
void sonos_test_person(void) { atomic_store(&s_theirs, true); }
static const char *own_lead(void) { return *S->sent_to ? S->sent_to : S->own_lead; }
static bool moved(const strip_t *r) { return S->moved >> (r - S->r) & 1; }
static strip_t *strip(const char *uuid);
static void told(strip_t *r, const char *action, const char *args)
{
    const char *u = strstr(args, "x-rincon:");
    bool out = !strcmp(action, "BecomeCoordinatorOfStandaloneGroup"), over = !strcmp(action, "DelegateGroupCoordinationTo");
    if (over) u = strstr(args, "<NewCoordinator>");
    if (!u && !out) return;
    u = !u ? "" : u + (over ? 16 : 9);
    strlcpy(r->to_was, r->to, sizeof(r->to_was));
    r->was_at = r->told_at;
    snprintf(r->to, sizeof(r->to), "%.*s", (int)strcspn(u, "<"), u);
    bool other = !out && !over && *own_lead() && strcmp(r->to, own_lead()) && strip(r->to);   // the next try gathers them at another one
    if (other || (over && !strcmp(r->uuid, own_lead()))) {   // it hands on what an order brings, too
        strlcpy(S->lead_was, own_lead(), sizeof(S->lead_was));
        strlcpy(S->sent_to, r->to, sizeof(S->sent_to));
        strlcpy(S->own_lead, r->to, sizeof(S->own_lead));
    }
    r->tried = true;
    r->told_at = now_ms();
}
static bool on_record(void);
bool sonos_test_leaves(char what, const char *ip)
{
    if (!S || !atomic_load(&s_asks)) return false;   // (the test's own only: its request is over)
    int64_t now = now_ms(), play = atomic_load(&S->play_out), join = atomic_load(&S->join_ms);
    if (what == 'P') atomic_store(&S->play_out, now); else if (what == 'G') atomic_store(&S->join_ms, now);
    for (int i = 0; what == 'G' && i < S->n; i++) if (S->r[i].told_at && !strcmp(S->r[i].ip, ip)) S->r[i].told_at = now;   // (told: before the looks and the connection, seconds ago)
    if (!atomic_load(&s_held) && (what == 'G' || now - S->mac_ms < MAC_LOST_MS)) return true;   // (the Mac counts from Puffs' last word)
    if (what == 'P') atomic_store(&S->play_out, play); else if (what == 'G') atomic_store(&S->join_ms, join);
    return false;
}
bool sonos_test_told(const char *ip, const char *action, const char *args)   // false: it must not go out
{
    if (!S || !atomic_load(&s_asks)) return true;
    char was[32];
    strlcpy(was, own_lead(), sizeof(was));
    S->join_ms = now_ms();                         // its latest group command: may take effect only after the restore
    for (int i = 0; i < S->n; i++) if (!strcmp(S->r[i].ip, ip)) told(&S->r[i], action, args);
    return !strcmp(was, own_lead()) || on_record();   // another room leads what an order brings: cut off now, whoever puts it back has to know
}
const char *sonos_test_still(void) { return atomic_load(&s_has_still) ? s_still : NULL; }

// ------------------------------------------------------------------ one question to one speaker
// Every command, whoever sends it for the test, is looked at right before it goes out: only to the rooms that were its own at the
// start (S->r: never another one later, also after a restart), and never to join them to another room
static bool own(const char *ip, const char *args)
{
    const char *to = strstr(args, "x-rincon:");
    if (to) to += 9; else if ((to = strstr(args, "<NewCoordinator>"))) to += 16;
    bool room = false, with = !to;
    for (int i = 0; i < S->n; i++) {
        room |= !strcmp(S->r[i].ip, ip);
        with |= to && *S->r[i].uuid && !strncmp(to, S->r[i].uuid, strlen(S->r[i].uuid)) && !isalnum((unsigned char)to[strlen(S->r[i].uuid)]);
    }
    return room && with;
}
bool sonos_test_own(const char *ip, const char *args) { return S && own(ip, args); }
static bool only_reads(const char *action) { return !strncmp(action, "Get", 3) || !strcmp(action, "Browse") || !strcmp(action, "ListAlarms"); }
typedef struct { const char *path, *urn; } svc_t;
static const svc_t AVT = { "/MediaRenderer/AVTransport/Control", "urn:schemas-upnp-org:service:AVTransport:1" };
static const svc_t RC  = { "/MediaRenderer/RenderingControl/Control", "urn:schemas-upnp-org:service:RenderingControl:1" };
static const svc_t ZGT = { "/ZoneGroupTopology/Control", "urn:schemas-upnp-org:service:ZoneGroupTopology:1" };
static const svc_t DP  = { "/DeviceProperties/Control", "urn:schemas-upnp-org:service:DeviceProperties:1" };
static const svc_t CD  = { "/MediaServer/ContentDirectory/Control", "urn:schemas-upnp-org:service:ContentDirectory:1" };
static const svc_t AC  = { "/AlarmClock/Control", "urn:schemas-upnp-org:service:AlarmClock:1" };
static int s_status;                               // 0: no answer
static void asked(char who, const char *ip, const char *action, int64_t at, int status, int err)
{
    int k = atomic_fetch_add(&S->nasked, 1), n = 0;
    if (k >= ASKED) return;
    asked_t *a = &S->asked[k];
    while (n < S->n && strcmp(S->r[n].ip, ip)) n++;
    int64_t ms = now_ms() - at;
    *a = (asked_t){ .at = (uint32_t)(at - S->t0), .ms = (uint16_t)(ms > 65535 ? 65535 : ms), .rssi = (int8_t)sync_rssi(), .who = who, .room = (uint8_t)(n < S->n ? n + 1 : 0),
                    .how = status == 200 ? 'y' : status ? 'n' : err == ECONNREFUSED || err == ECONNRESET ? 'r' : err == EHOSTUNREACH || err == ENETUNREACH ? 'u' : 't' };
    snprintf(a->what, sizeof(a->what), "%s", action);
}
void sonos_test_asked(const char *ip, const char *action, int64_t at, int status, void *http)
{
    if (S && atomic_load(&s_asks)) asked('R', ip, action, at, status, status || !http ? 0 : esp_http_client_get_errno(http));
}
static void asked_keep(void)                       // on the card, room by number: ms since the start, who, room, question, result, ms it took, signal
{
    char line[1024];
    int n = atomic_load(&S->nasked), kept = n < ASKED ? n : ASKED;
    size_t k = (size_t)snprintf(line, sizeof(line), "%s, %d questions, access point %c. T: the test, R: its request, M: the Mac asked; y: an answer, n: a no, r: refused, u: no way there, t: silent\n", S->id, n, sync_ap());
    for (int i = 0; i < kept; i++) {
        const asked_t *a = &S->asked[i];
        k += (size_t)snprintf(line + k, sizeof(line) - k, "%u %c%d %s %c %d %d\n", (unsigned)a->at, a->who, a->room, a->what, a->how, a->ms, a->rssi);
        if (k < sizeof(line) - 80 && i < kept - 1) continue;
        storage_append(ASKED_FILE, line);
        k = 0;
        vTaskDelay(pdMS_TO_TICKS(100));            // (the card's queue is short)
    }
}
static bool ask_in(const char *ip, const svc_t *svc, const char *action, const char *args, int ms)
{
    char url[96], hdr[160];
    s_status = 0;
    S->rx[0] = 0;
    if (!sp_is_ip(ip) || !sd_heap_ok() || sp_soap_body(S->tx, TX, svc->urn, action, args) < 0) return false;
    snprintf(url, sizeof(url), "http://%s:1400%s", ip, svc->path);
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = ms, .buffer_size = 2048, .buffer_size_tx = 2048 };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) return false;
    snprintf(hdr, sizeof(hdr), "\"%s#%s\"", svc->urn, action);
    esp_http_client_set_header(h, "Content-Type", "text/xml; charset=\"utf-8\"");
    esp_http_client_set_header(h, "SOAPACTION", hdr);
    int len = (int)strlen(S->tx), got = 0, k;
    int64_t at = now_ms();
    if (!only_reads(action) && !own(ip, args)) { esp_http_client_cleanup(h); return false; }
    if (esp_http_client_open(h, len) == ESP_OK && esp_http_client_write(h, S->tx, len) == len && esp_http_client_fetch_headers(h) >= 0) {
        s_status = esp_http_client_get_status_code(h);
        while (got < RX - 1 && (k = esp_http_client_read(h, S->rx + got, RX - 1 - got)) > 0) got += k;
        S->rx[got] = 0;
    }
    asked('T', ip, action, at, s_status, s_status ? 0 : esp_http_client_get_errno(h));
    esp_http_client_cleanup(h);
    return s_status == 200;
}
static int s_wait = 2000;                          // for an answer; shorter while it is watched, so that a silent room holds nothing up
#define WATCH_WAIT 1200
static bool ask(const char *ip, const svc_t *svc, const char *action, const char *args)   // a question that only reads is asked three times
{
    for (int k = only_reads(action) && s_wait > WATCH_WAIT ? 3 : 1; k; k--) {
        if (ask_in(ip, svc, action, args, s_wait)) return true;
        if (s_status) break;                       // it said no
    }
    return false;
}
static bool avt(const char *ip, const char *action, const char *more)
{
    for (int i = 0; i < S->n; i++) if (more && !strcmp(S->r[i].ip, ip)) told(&S->r[i], action, more);
    if (!more && !strcmp(action, "BecomeCoordinatorOfStandaloneGroup")) for (int i = 0; i < S->n; i++) if (!strcmp(S->r[i].ip, ip)) told(&S->r[i], action, "");
    snprintf(S->args, sizeof(S->args), "<InstanceID>0</InstanceID>%s", more ? more : "");
    return ask(ip, &AVT, action, S->args);
}
static bool text(const char *tag, char *out, size_t n) { return sp_text(S->rx, tag, out, n); }
static int number(const char *tag)
{
    char v[16] = "";
    return text(tag, v, sizeof(v)) && *v ? atoi(v) : -1;
}
static unsigned hash(const char *s, size_t n) { unsigned h = 2166136261u; while (n--) h = (h ^ (unsigned char)*s++) * 16777619u; return h ? h : 1; }

static bool topo(const char *ip)
{
    if (!ask(ip, &ZGT, "GetZoneGroupState", "")) return false;
    for (int i = 0; i < S->n; i++) if (!strcmp(S->r[i].ip, ip)) S->r[i].dead_till = 0;   // it speaks: asked again at once, its music may be there
    char *st = strstr(S->rx, "<ZoneGroupState>"), *e;
    if (!st) return false;
    if (!(e = strstr(st += 16, "</ZoneGroupState>"))) return false;   // cut short
    *e = 0;
    sp_unescape(st);
    int n = sp_topology(st, S->z, SP_MAX_ZONES);
    if (n > 0) S->nz = n;
    return n > 0;
}
static const sp_zone_t *zone(const char *uuid)
{
    for (int i = 0; i < S->nz; i++) if (!strcmp(S->z[i].uuid, uuid)) return &S->z[i];
    return NULL;
}
static strip_t *strip(const char *uuid)
{
    for (int i = 0; i < S->n; i++) if (!strcmp(S->r[i].uuid, uuid)) return &S->r[i];
    return NULL;
}
static const char *lead_of(const strip_t *r);
static bool explained(strip_t *r, const char *now)  // could a command of the test have led to this leader?
{
    strip_t *c = strip(now), *was = strip(r->seen);
    int64_t t = S->groups_ms;                      // it changed after they were last seen, however long that took
    bool me = r->tried && t - r->told_at < EXPLAINED_MS, it = was && was->tried && t - was->told_at < EXPLAINED_MS;
    if (!c) return false;                          // a room that the test knows nothing about
    if (me && (!strcmp(now, r->to) || c == r)) return true;
    if (r->was_at && t - r->was_at < EXPLAINED_MS) {   // what it was told before only comes now; that room may be back in its own group
        strip_t *old = strip(r->to_was);
        if (!strcmp(now, r->to_was) || (old && !strcmp(lead_of(old), now))) return true;
    }
    if (it && (c == r || !strcmp(c->seen, r->seen))) return true;   // its leader left: Sonos picked another one of them
    strip_t *gone = me ? strip(r->to) : NULL;      // it got there unseen, and that one has left since, on an old command: Sonos picked another one that was sent there
    if (gone && gone->tried && (strcmp(lead_of(gone), gone->uuid) || (t - gone->told_at < EXPLAINED_MS && strcmp(gone->to, gone->uuid))) && ((c->tried && !strcmp(c->to, r->to)) || !strcmp(c->coord, r->to))) return true;
    strip_t *via = me ? strip(r->to) : it ? strip(was->to) : NULL;   // it was sent to one that has moved on itself
    return via && !strcmp(lead_of(via), now);
}
static bool lately(const strip_t *r) { return r && r->tried && S->groups_ms - r->told_at < DOUBT_MS; }
static void regrouped(int i, const char *now, bool sure)   // no command of the test explains that group: everybody in it stays there
{
    // a person's for sure only with a room that the test has nothing to do with, or where it has told nobody anything for a while. Else it isn't known, and said so
    if (sure || !strip(now) || !(lately(&S->r[i]) || lately(strip(S->r[i].seen)) || lately(strip(now)) || S->recovered)) S->shown = true;
    else S->doubted = true;
    S->moved |= 1u << i;
    for (int k = 0; k < S->n; k++) if (!strcmp(lead_of(&S->r[k]), now)) S->moved |= 1u << k;
}
static bool groups(void)                           // as they are now; asked of whoever answers. Who else has changed them?
{
    bool got = false;
    for (int i = 0; i < S->n && !got; i++) got = !(S->quiet_at && !strcmp(S->r[i].uuid, own_lead())) && topo(S->r[i].ip);
    if (!got) return false;
    for (int k = 0; k < S->n; k++) {
        const sp_zone_t *z = zone(S->r[k].uuid);
        if (z) strlcpy(S->r[k].ip, z->ip, sizeof(S->r[k].ip));   // (it may have a new address)
    }
    unsigned ours = 0;                             // (all of them first: what one is told explains the others)
    for (int i = 0; i < S->n; i++) if (*S->r[i].seen && explained(&S->r[i], lead_of(&S->r[i]))) ours |= 1u << i;
    for (int i = 0; i < S->n; i++) {               // its old leader left on the test's word: another one of the same old group leads now
        const strip_t *with = strip(lead_of(&S->r[i])), *was = strip(S->r[i].seen);
        if (with && was && with != was && !strcmp(with->coord, S->r[i].coord) && !strcmp(was->coord, S->r[i].coord) && strcmp(lead_of(was), was->uuid) && (ours >> (was - S->r) & 1)) ours |= 1u << i;
    }
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        const char *now = lead_of(r);
        if (!*r->seen) {                           // after a restart: how it was before that, or as the test had made it?
            const strip_t *with = strip(now);      // (as its old leader left, another one of the same old group took over)
            if (strcmp(now, r->coord) && strcmp(now, r->uuid) && *own_lead() && strcmp(now, own_lead()) && strcmp(now, S->lead_was) && !(S->owe && strip(own_lead()) && !strcmp(lead_of(strip(own_lead())), now)) && !moved(r) && !(with && !strcmp(with->coord, r->coord))) regrouped(i, now, false);
            else if (!strip(now)) regrouped(i, now, false);
            strlcpy(r->seen, now, sizeof(r->seen));
        } else if (!strcmp(now, r->seen)) r->odd[0] = 0;
        else if (ours >> i & 1) { strlcpy(r->seen, now, sizeof(r->seen)); r->odd[0] = 0; }
        else if (strcmp(now, r->odd)) strlcpy(r->odd, now, sizeof(r->odd));   // a speaker may be behind: only when it is still so the next time
        else { regrouped(i, now, false); strlcpy(r->seen, now, sizeof(r->seen)); r->odd[0] = 0; }
    }
    for (int i = 0; i < S->nz; i++) if (!strip(S->z[i].uuid) && strip(S->z[i].coord) && !moved(strip(S->z[i].coord))) regrouped((int)(strip(S->z[i].coord) - S->r), S->z[i].coord, true);   // another room was put there
    const strip_t *own = *own_lead() ? strip(own_lead()) : NULL, *over = own ? strip(lead_of(own)) : NULL;
    if (over) S->led |= 1u << (over - S->r);
    S->groups_ms = now_ms();
    return true;
}
static const char *lead_of(const strip_t *r) { const sp_zone_t *z = zone(r->uuid); return z ? z->coord : r->uuid; }
#define MASTER "<InstanceID>0</InstanceID><Channel>Master</Channel>"
static int muted(const strip_t *r) { return ask(r->ip, &RC, "GetMute", MASTER) ? number("CurrentMute") : -1; }
static int volume(const strip_t *r) { return ask(r->ip, &RC, "GetVolume", MASTER) ? number("CurrentVolume") : -1; }
static bool mute(const strip_t *r, bool on)        // and read back
{
    char a[120];
    snprintf(a, sizeof(a), MASTER "<DesiredMute>%d</DesiredMute>", on);
    for (int k = 0; k < 2; k++) {
        ask(r->ip, &RC, "SetMute", a);
        if (muted(r) == on) return true;
    }
    return false;
}
enum { STANDS, PLAYS, CHANGES };
static int state(const char *ip)                   // -1: no answer
{
    char st[24] = "";
    return avt(ip, "GetTransportInfo", NULL) && text("CurrentTransportState", st, sizeof(st)) ? sonos_state(st) : -1;
}
static int truly(const char *ip);                  // as state(), but a room that follows another one goes by that one's word
static int playing(const char *ip) { int s = truly(ip); return s < 0 ? -1 : s != STANDS; }   // 1, 0; -1: no answer
static bool queue(const char *ip, int *songs, unsigned *first)   // its queue: how many, and which song is first
{
    if (!ask(ip, &CD, "Browse", "<ObjectID>Q:0</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>dc:title,res</Filter>"
             "<StartingIndex>0</StartingIndex><RequestedCount>1</RequestedCount><SortCriteria></SortCriteria>")) return false;
    int n = number("TotalMatches");
    if (n < 0) return false;
    S->upd = number("UpdateID");
    *songs = n;
    *first = 0;
    if (!n) return true;
    sp_unescape(S->rx);
    const char *p = strstr(S->rx, "<res"), *e;
    if (!p || !(p = strchr(p, '>')) || !(e = strstr(++p, "</res>"))) return false;
    *first = hash(p, e - p);
    return true;
}
static bool uri_of(const char *ip, char *uri, size_t un, char *meta, size_t mn)
{
    uri[0] = 0;
    if (meta) meta[0] = 0;
    if (!avt(ip, "GetMediaInfo", NULL)) return false;
    if (!text("CurrentURI", uri, un) || (meta && !text("CurrentURIMetaData", meta, mn))) return false;
    if (meta && !strcmp(meta, "NOT_IMPLEMENTED")) meta[0] = 0;
    return true;
}
static int truly(const char *ip)                   // (a follower says PLAYING also while its leader is paused: 30 Dec, four of five rooms)
{
    char uri[96], at[16];
    strlcpy(at, ip, sizeof(at));
    for (int k = 0; k < 4; k++) {                  // (the one it follows may follow another one by now)
        int s = state(at);
        if (s < 0 || s == STANDS) return s;
        if (!uri_of(at, uri, sizeof(uri), NULL, 0)) return -1;
        if (strncmp(uri, "x-rincon:", 9)) return state(at);   // (once more: it may have left its group between the two answers)
        at[0] = 0;
        for (int i = 0; i < S->n; i++) if (!strcmp(S->r[i].uuid, uri + 9)) strlcpy(at, S->r[i].ip, sizeof(at));
        for (int i = 0; !*at && i < S->nz; i++) if (!strcmp(S->z[i].uuid, uri + 9)) strlcpy(at, S->z[i].ip, sizeof(at));
        if (!*at) return -1;
    }
    return -1;
}
static int secs(const char *t) { int h = 0, m = 0, s = 0; return sscanf(t, "%d:%d:%d", &h, &m, &s) == 3 ? h * 3600 + m * 60 + s : -1; }
static bool a_queue(const char *uri) { return !strncmp(uri, "x-rincon-queue:", 15); }   // (one that was handed on may still have its old leader's name in it)
static bool own_queue(const char *uri, const char *uuid) { return !strncmp(uri, "x-rincon-queue:", 15) && !strncmp(uri + 15, uuid, strlen(uuid)); }

// ------------------------------------------------------------------ what is saved, on the card and on the Mac
static void one_line(char *s) { for (; *s; s++) if (*s == '\n' || *s == '\r') *s = ' '; }
static bool owed(void) { return S->recovered ? S->owe : S->tries > S->arrived; }   // an order that may still bring its music
// No order can bring or start music any more: there was one, its music was seen to play, by its name, and nobody but Sonos started it.
// A second order, or a Play of our own, and Sonos' own word may still be out
static bool settled(void) { return S->recovered ? !S->owe : S->goings == 1 && S->tries == 1 && S->played && S->sure && !music_test_pressed(); }
static int head_line(char *out, size_t n, int left)
{
    return snprintf(out, n, "sonostest 2 %s %c %08x %s %d %d %d %08x %d %08x %d %s\n", S->id, S->phase, S->own_first, *S->own_lead ? S->own_lead : "-", (int)S->theirs, left,
                    (int)S->moved, S->p_first, S->hushed, S->title, (S->phase == 'O' || S->phase == 'P') && !settled(), *S->lead_was ? S->lead_was : "-");
}
static bool save_text(void)
{
    size_t k = (size_t)head_line(S->file, FILE_CAP, 0);
    k += snprintf(S->file + k, FILE_CAP - k, "pick %s\nbegan %lld %08x %08x\nask %s\n", S->pick, S->began, S->k_order, S->k_name, *S->query ? S->query : S->ask);
    for (int i = 0; i < S->n && k < FILE_CAP; i++) {
        strip_t *r = &S->r[i];
        k += snprintf(S->file + k, FILE_CAP - k, "room %s %s %s %d %d %d %08x %d %s\n", r->uuid, r->ip, r->coord, r->vol, r->mute, r->target, r->first, r->upd, r->name);
        if (!r->loads || k >= FILE_CAP) continue;
        k += snprintf(S->file + k, FILE_CAP - k, "load %s %s %d %s %d %08x %s\nuri %s\nmeta %s\n", r->state, r->mode, r->track, r->pos, r->songs, r->first,
                      *r->list ? r->list : "-", r->uri, r->meta);
    }
    if (k < FILE_CAP) k += snprintf(S->file + k, FILE_CAP - k, "end\n");
    return k < FILE_CAP;
}
static bool card_read(const char *path, char *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(out, 1, FILE_CAP - 1, f);
    fclose(f);
    out[n] = 0;
    return n > 4 && !strcmp(out + n - 4, "end\n");
}
static atomic_flag s_file_busy = ATOMIC_FLAG_INIT;   // two tasks write it: the watching, and the request right before its order
static void file_lock(void) { while (atomic_flag_test_and_set(&s_file_busy)) vTaskDelay(pdMS_TO_TICKS(10)); }
static void file_free(void) { atomic_flag_clear(&s_file_busy); }
static bool card_write(void)                       // written beside the old one, read back, then put in its place
{
    if (!storage_ready() || !save_text()) return false;
    FILE *f = fopen(ST_FILE ".new", "wb");
    if (!f) return false;
    size_t n = strlen(S->file);
    bool ok = fwrite(S->file, 1, n, f) == n && !fflush(f) && !fsync(fileno(f));
    ok &= !fclose(f);
    if (!ok || !card_read(ST_FILE ".new", S->check) || strcmp(S->file, S->check)) return false;
    remove(ST_FILE);
    return !rename(ST_FILE ".new", ST_FILE);       // (cut off here: card_load takes the .new)
}
static bool card_save(void) { file_lock(); bool ok = card_write(); file_free(); return ok; }
static void card_drop(void) { remove(ST_FILE); remove(ST_FILE ".new"); }
static void word(const char **p, char *out, size_t n)
{
    size_t l = strcspn(*p, " \n");
    snprintf(out, n, "%.*s", (int)l, *p);
    *p += l + ((*p)[l] == ' ');
}
static int num(const char **p, int base) { char w[24]; word(p, w, sizeof(w)); return (int)strtoul(w, NULL, base); }
static int snum(const char **p) { char w[24]; word(p, w, sizeof(w)); return atoi(w); }
static bool card_load(void)
{
    if (!card_read(ST_FILE, S->check) && !card_read(ST_FILE ".new", S->check)) return false;
    char w[48];
    strip_t *r = NULL;
    for (const char *p = S->check, *e; *p; p = e + (*e == '\n')) {
        e = p + strcspn(p, "\n");
        word(&p, w, sizeof(w));
        if (!strcmp(w, "sonostest")) {
            if (num(&p, 10) != 2) return false;
            word(&p, S->id, sizeof(S->id));
            word(&p, w, sizeof(w));
            S->phase = w[0];
            S->own_first = (unsigned)num(&p, 16);
            word(&p, S->own_lead, sizeof(S->own_lead));
            if (!strcmp(S->own_lead, "-")) S->own_lead[0] = 0;
            S->theirs = (unsigned)num(&p, 10);
            num(&p, 10);
            S->moved = (unsigned)num(&p, 10);
            S->p_first = (unsigned)num(&p, 16);
            S->hushed = num(&p, 10);
            S->title = (unsigned)num(&p, 16);
            S->owe = num(&p, 10);
            word(&p, S->lead_was, sizeof(S->lead_was));
            if (!strcmp(S->lead_was, "-")) S->lead_was[0] = 0;
            S->recovered = true;
        } else if (!strcmp(w, "began")) {
            char t[24];
            word(&p, t, sizeof(t));
            S->began = atoll(t);
            S->k_order = (unsigned)num(&p, 16);
            S->k_name = (unsigned)num(&p, 16);
        } else if (!strcmp(w, "ask")) snprintf(S->ask, sizeof(S->ask), "%.*s", (int)(e - p), p);
        else if (!strcmp(w, "pick")) snprintf(S->pick, sizeof(S->pick), "%.*s", (int)(e - p), p);
        else if (!strcmp(w, "room") && S->n < SP_MAX_ZONES) {
            r = &S->r[S->n++];
            word(&p, r->uuid, sizeof(r->uuid));
            word(&p, r->ip, sizeof(r->ip));
            word(&p, r->coord, sizeof(r->coord));
            r->vol = snum(&p);
            r->mute = snum(&p);
            r->target = snum(&p);
            r->first = (unsigned)num(&p, 16);
            r->upd = snum(&p);
            snprintf(r->name, sizeof(r->name), "%.*s", (int)(e - p), p);
        } else if (r && !strcmp(w, "load")) {
            r->loads = true;
            word(&p, r->state, sizeof(r->state));
            word(&p, r->mode, sizeof(r->mode));
            r->track = snum(&p);
            word(&p, r->pos, sizeof(r->pos));
            r->songs = snum(&p);
            r->first = (unsigned)num(&p, 16);
            word(&p, r->list, sizeof(r->list));
            if (!strcmp(r->list, "-")) r->list[0] = 0;
        } else if (r && !strcmp(w, "uri")) snprintf(r->uri, sizeof(r->uri), "%.*s", (int)(e - p), p);
        else if (r && !strcmp(w, "meta")) snprintf(r->meta, sizeof(r->meta), "%.*s", (int)(e - p), p);
    }
    return S->n > 0 && S->phase;
}
// The Mac keeps the same (whole), or hears how it goes. true: it has it. *busy: it is putting back itself; *back: it has done so
static bool mac_tell(bool whole, int left, const char *result, bool *busy, bool *back)
{
    char out[96] = "", want[40];
    file_lock();
    S->mac_try = now_ms();
    int n = whole ? (int)strlen(S->file) : head_line(S->check, FILE_CAP, left);
    if (!whole && result) n += snprintf(S->check + n, FILE_CAP - n, "result %s\n", result);
    int64_t went = now_ms();
    int got = watch_post("/music/test", whole ? S->file : S->check, out, sizeof(out) - 1, whole ? 4000 : 800);
    asked('M', "", whole ? "the record" : "a line", went, got > 0 ? 200 : 0, 0);
    file_free();
    if (got > 0 && got < (int)sizeof(out)) out[got] = 0;
    if (back) *back = got > 0 && strstr(out, "\"back\":true");
    if (got > 0) S->mac_heard = now_ms();
    if (got > 0 && strstr(out, "\"busy\":true")) S->busy_ms = now_ms();
    if (busy) *busy = got > 0 ? strstr(out, "\"busy\":true") != NULL : S->busy_ms && now_ms() - S->busy_ms < 60000;   // (no answer: as it last said, for a while)
    if (!whole && got > 0 && strstr(out, "no record") && !strstr(out, "\"back\":true")) {   // it has lost it: all of it again
        file_lock();
        bool all = save_text();
        file_free();
        if (all) mac_tell(true, 0, NULL, NULL, NULL);
    }
    snprintf(want, sizeof(want), "\"kept\":%d", n);
    const char *at;
    bool ok = got > 0 && (at = strstr(out, want)) && !isdigit((unsigned char)at[strlen(want)]);   // that many, on its disk: another number is no yes
    if (ok) S->mac_ms = now_ms();
    S->mac_has |= ok && whole;
    return ok;
}
static bool keep(char phase)                       // the new phase, on both, before what it allows
{
    S->phase = phase;
    return card_save() && mac_tell(true, 0, NULL, NULL, NULL);
}

// ------------------------------------------------------------------ putting back. Each step looks first, so it may be done again
static const strip_t *strip_c(const char *uuid) { for (int i = 0; i < S->n; i++) if (!strcmp(S->r[i].uuid, uuid)) return &S->r[i]; return NULL; }
static bool old_queue(unsigned first)              // one that was there before the test, whoever has it now
{
    for (int i = 0; i < S->n; i++) if (S->r[i].first == first || (*S->r[i].uri && hash(S->r[i].uri, strlen(S->r[i].uri)) == first)) return true;
    return false;
}
static bool of_the_room(const char *uri)           // the TV, a line-in: never the test's
{
    return !strncmp(uri, "x-sonos-htastream:", 18) || !strncmp(uri, "x-rincon-stream:", 16) || !strncmp(uri, "x-sonos-vli:", 12);
}
static bool loaded(const strip_t *l, int *songs, unsigned *first, bool *room)   // a queue by its first song; a station, which has none, by its address
{
    char uri[640];
    if (!uri_of(l->ip, uri, sizeof(uri), NULL, 0) || !strncmp(uri, "x-rincon:", 9)) return false;   // (it follows another one by now)
    *room = of_the_room(uri);
    if (!*uri || a_queue(uri)) return queue(l->ip, songs, first);
    *songs = 1;
    S->upd = -1;
    *first = hash(uri, strlen(uri));
    return true;
}
// Whose music plays at this leader? By what Sonos can say: which queue, and which playlist the speaker was told to play
enum { UNSURE = -1, THEIRS, OURS };
static bool untouched(const strip_t *l, unsigned first)   // what was loaded there before, and nothing has been put in since
{
    return old_queue(first) && (l->upd < 0 || S->upd < 0 ? !S->emptied : S->upd == l->upd);
}
static void plays_ours(void)                       // what was looked at last is the test's, and plays: which of its orders brought it?
{
    int64_t now = now_ms();
    if (!S->arrived || S->upd != S->arr_upd) {     // (one order may change it several times, at once)
        if (!S->arrived || now - S->arr_ms > 5000) S->arrived++;
        S->arr_ms = now;
        S->arr_upd = S->upd;
    }
    S->played = true;
    S->sure |= S->by_its_name;                     // (only here: whoever just looks changes nothing)
}
static int64_t last_out(void)                      // when the latest thing left that may bring its music: an order, or Play for what was loaded
{
    if (S->recovered) return S->back_ms;
    char lead[32];
    int64_t t = S->last_order, o = music_test_order(lead, sizeof(lead)), p = atomic_load(&S->play_out);
    if (o > t) t = o;
    return p > t ? p : t;
}
static int64_t late_by(void)                       // until then an order that went out may still bring its music
{
    if (S->recovered ? !S->owe && !(S->phase == 'O' && !S->own_first) : !S->ordered || settled()) return 0;
    int64_t t = last_out();
    return (t > S->hush_ms ? t : S->hush_ms) + LOST_MS;
}
static bool is_lead(const char *u)                 // an order's music may arrive there: it went to that one, or that one has led its group since
{
    const strip_t *r = strip_c(u), *o = *own_lead() ? strip_c(own_lead()) : NULL;
    return !strcmp(u, own_lead()) || (*S->lead_was && !strcmp(u, S->lead_was)) || (o && !strcmp(u, lead_of(o))) || (r && S->led >> (r - S->r) & 1);
}
static bool pending(const char *lead) { return now_ms() < late_by() && (!*own_lead() || is_lead(lead) || S->recovered); }
static unsigned name_at(const char *ip, bool *asked)   // the playlist it was told to play, as a number; 0: it doesn't say
{
    char *uri = S->esc, *meta = S->esc + 1024, t[96] = "";
    bool ok = sd_enqueued_of(ip, S->tx, TX, S->rx, RX, s_wait == WATCH_WAIT ? 1000 : 2500, uri, 1024, meta, sizeof(S->esc) - 1024);
    *asked = false;
    if (!ok || !sp_text(meta, "dc:title", t, sizeof(t))) return 0;
    if (!S->recovered && !S->title && !music_test_other()) S->title = sonos_find_title();
    *asked = sf_same(*S->query ? S->query : S->ask, t);
    return sf_name(t, sizeof(t));
}
static bool named_long(void) { return now_ms() - S->name_ms > 1500; }
static int by_name(const char *ip, unsigned first) // OURS, THEIRS, or UNSURE
{
    static bool asked;
    if (S->name_of_first != first) { S->name = 0; S->name_of_first = first; S->name_ms = now_ms(); }
    if (!S->name || !named_long()) S->name = name_at(ip, &asked);   // (the queue may be there a moment before its name)
    if (!S->name) return UNSURE;
    if (!S->recovered && !S->title && !music_test_other()) S->title = sonos_find_title();
    if (asked || S->name == S->title || S->name == S->k_name) return OURS;
    return S->title && S->title == S->k_order && S->k_name && named_long() ? THEIRS : UNSURE;   // the same order as in a run that was proven, and another name than then
}
static int whose(const strip_t *l)
{
    S->by_its_name = false;
    int songs;
    unsigned first;
    bool room;
    if (S->phase == 'S' || S->phase == 'M' || S->phase == 'A' || (!S->recovered && !S->ordered)) return THEIRS;   // nothing was ordered yet
    if (S->newer && !strcmp(l->uuid, S->newer_lead)) {   // somebody's own request went there. The test's may still come before it: then it stays silent till theirs does
        if (now_ms() > S->newer_ms + LOST_MS || !S->ordered || !loaded(l, &songs, &first, &room) || room || !songs) return THEIRS;
        return by_name(l->ip, first) == OURS ? UNSURE : THEIRS;
    }
    if (S->hushed && !pending(l->uuid) && !(owed() && now_ms() < last_out() + UNSEEN_MS)) {
        if (!settled() && loaded(l, &songs, &first, &room) && !room && songs && (first == S->own_first || first == S->own_was)) return OURS;   // later than ever expected
        if (S->doubt && !S->sure && loaded(l, &songs, &first, &room) && first == S->doubt) return UNSURE;   // it came while the order was out, and nobody says whose it is
        return THEIRS;
    }
    if (!loaded(l, &songs, &first, &room)) return UNSURE;
    if (room) return THEIRS;
    if (!songs) return UNSURE;
    S->seen_first = first;
    if (first == S->p_first && first != S->own_first) return THEIRS;
    bool was_own = S->own_first && (first == S->own_first || first == S->own_was);
    if (S->hushed && was_own && settled() && S->upd >= 0 && S->upd == S->hush_upd) return THEIRS;   // stopped, and somebody pressed play
    if (!was_own && l->upd >= 0 && S->upd >= 0 && untouched(l, first)) return THEIRS;  // what was loaded before, resumed
    if (*own_lead() && !is_lead(l->uuid) && !(S->recovered && owed())) return was_own || (!settled() && by_name(l->ip, first) == OURS) ? OURS : THEIRS;   // it was never sent there; a leader that left handed it on
    int n = by_name(l->ip, first);
    S->by_its_name = n == OURS;
    if (n != UNSURE) return n;
    if (was_own) return OURS;
    if (S->name && !S->title && !S->recovered && now_ms() < S->last_order + 8000) return UNSURE;   // Sonos is still to say what it has started
    if (untouched(l, first)) return S->name && named_long() ? THEIRS : UNSURE;   // what was loaded before, resumed
    if (S->hushed && !S->name && first != S->own_first) S->doubt = first;
    if (S->own_first && !pending(l->uuid)) return S->name ? THEIRS : UNSURE;          // the test's was there already (no name at all: which of the two was it? It stays muted, and is said)
    return S->own_first || S->p_first || S->recovered ? UNSURE : OURS;                // the first new one since the order
}
static strip_t *away(void)                         // the test's leader was put with a room outside the test: its music would play there now
{
    static strip_t far;
    const strip_t *to = strip(own_lead());
    const sp_zone_t *z = to ? zone(lead_of(to)) : NULL;
    if (!z || strip(z->uuid)) return NULL;
    far = *to;                                     // (what is looked for is the test's order, sent to that one)
    far.upd = -1;
    strlcpy(far.ip, z->ip, sizeof(far.ip));
    return &far;
}
static void empty(strip_t *l)                       // the queue that the test has loaded, and nothing else: what starts late has nothing to play
{
    int songs;
    unsigned first;
    bool room;
    char uri[96];
    if (!S->own_first || !uri_of(l->ip, uri, sizeof(uri), NULL, 0) || !a_queue(uri)) return;   // (a station has none)
    if (loaded(l, &songs, &first, &room) && songs && first == S->own_first && !old_queue(first) && !playing(l->ip)) avt(l->ip, "RemoveAllTracksFromQueue", NULL);
}
static bool hush(strip_t *l)                       // the test's music: stopped, and it says so. A room that can be heard again is muted first
{
    bool again = false;
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (r->mute || !r->back || strcmp(lead_of(r), lead_of(l)) || moved(r)) continue;
        ask(r->ip, &RC, "SetMute", MASTER "<DesiredMute>1</DesiredMute>");
        r->back = false;
        again = true;
    }
    avt(l->ip, "Stop", NULL);
    if (again) use_log("sonos test: its music came after a room was unmuted: muted again and stopped");
    for (int k = 0; k < 8; k++) {
        if (state(l->ip) == STANDS) { S->hush_ms = now_ms(); empty(l); return true; }
        if (k == 3) {
            if (whose(l) == THEIRS) { S->hush_ms = now_ms(); return true; }   // the TV came on, or somebody's music, since the Stop: that goes on
            avt(l->ip, "Pause", NULL);
        }
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    return false;
}
static bool stands_there(const strip_t *l)         // the test's queue, and nothing plays
{
    int songs;
    unsigned first;
    bool room;
    if (!loaded(l, &songs, &first, &room) || room || !songs || first == S->p_first || untouched(l, first)) return false;
    S->seen_first = first;
    return by_name(l->ip, first) == OURS;
}
static bool unheard(const char *lead)              // every room that plays with it is muted, by the test or before it
{
    for (int i = 0; i < S->n; i++) if (!strcmp(lead_of(&S->r[i]), lead) && !S->r[i].mute && (S->r[i].back || moved(&S->r[i]))) return false;
    for (int i = 0; i < S->nz; i++) if (!strip(S->z[i].uuid) && !strcmp(S->z[i].coord, lead)) return false;
    return true;
}
static void is_theirs(const strip_t *l)
{
    if (l && S->seen_first && (!S->p_first || !strcmp(l->uuid, own_lead()))) S->p_first = S->seen_first;
}
static void quiet(void)                            // the test's own music stops. held: a room whose group may still play it, so nothing is loaded there
{
    unsigned was = S->theirs ^ S->moved << 9 ^ S->p_first ^ S->own_first;
    for (int i = 0; i < S->n; i++) S->r[i].held = false;
    for (int i = 0; i < S->n; i++) {
        char lead[32];
        strlcpy(lead, lead_of(&S->r[i]), sizeof(lead));
        bool seen = false;
        for (int k = 0; k < i; k++) seen |= !strcmp(lead_of(&S->r[k]), lead);
        if (seen) continue;
        strip_t *l = strip(lead);
        bool hold = false;
        if (l) {                                   // (else: a room that wasn't there before leads: a person's doing, regrouped)
            S->seen_first = 0;
            int on = now_ms() < l->dead_till ? -1 : truly(l->ip), w = on > 0 ? whose(l) : UNSURE;
            if (on == STANDS && pending(lead) && !S->own_first && stands_there(l)) { S->own_first = S->seen_first; S->phase = 'P'; S->arrived++; S->arr_ms = now_ms(); S->arr_upd = S->upd; empty(l); }   // it came, and doesn't play yet
            if (on > 0 && w == OURS) {
                if (!S->own_first) { S->own_was = S->own_first; S->own_first = S->seen_first; S->phase = 'P'; }
                S->theirs &= ~(1u << (l - S->r));  // the test's order arrived on top of it
                plays_ours();
                if (hush(l)) { S->hushed = true; S->hush_upd = S->arr_upd; } else hold = true;
                hold |= pending(lead);             // another one is still out
            } else if (on > 0 && w == THEIRS) {    // it goes on, where it was started: a room that the test brought there leaves first
                is_theirs(l);
                for (int k = 0; k < S->n; k++) {
                    strip_t *m = &S->r[k];
                    if (strcmp(lead_of(m), lead)) continue;
                    if (m == l || !strcmp(m->coord, l->coord) || moved(m) || S->request) { S->theirs |= 1u << k; continue; }
                    avt(m->ip, "BecomeCoordinatorOfStandaloneGroup", NULL); m->done = false;
                    m->held = playing(m->ip) != 0;
                }
            } else if (on > 0 && S->seen_first && !pending(lead) && !S->request && S->pass > 5 && unheard(lead)) {   // nobody can say whose it is, and nobody can hear it: stopped, so that they can all be heard again
                hold = !hush(l);
                use_log("sonos test: music that nobody could hear, not known whose: stopped");
            } else hold = on != STANDS || pending(lead);
            if (on < 0 && now_ms() >= l->dead_till) l->dead_till = now_ms() + DEAD_MS;
            if (((on < 0 && S->pass > 1) || (on > 0 && w == UNSURE && S->pass > 5)) && !pending(lead)) {   // it stays silent, or can't say whose it is, and may play: the others leave it, so they can be heard again
                l->held = true;
                for (int k = 0; k < S->n; k++) {
                    strip_t *m = &S->r[k];
                    if (m == l || strcmp(lead_of(m), lead) || moved(m)) continue;
                    avt(m->ip, "BecomeCoordinatorOfStandaloneGroup", NULL); m->done = false;
                    m->held = playing(m->ip) != 0;
                }
                hold = false;
            }
        }
        for (int k = i; hold && k < S->n; k++) if (!strcmp(lead_of(&S->r[k]), lead)) S->r[k].held = true;
    }
    strip_t *far = away();
    if (far && !S->loose && state(far->ip) == PLAYS && whose(far) == OURS) {   // no command to a room that isn't the test's: it plays on there, and that is said
        S->loose = true;
        if (!S->own_first) { S->own_first = S->seen_first; S->phase = 'P'; }
        plays_ours();
        use_log("sonos test: its music plays in a group that a person has put its room into: not stopped, that leader isn't the test's");
    }
    if (was != (S->theirs ^ S->moved << 9 ^ S->p_first ^ S->own_first)) card_save();
}
// May this room be heard again? Only by its own word and its leader's, asked right now: nothing plays, or it isn't the test's music.
// No answer, or "changing", is no yes
static bool clear(strip_t *r)
{
    if (!topo(r->ip) || !zone(r->uuid)) return false;
    const sp_zone_t *c = zone(lead_of(r));
    if (!c) return false;
    char lead[32], ip[16];
    strlcpy(lead, c->uuid, sizeof(lead));
    strlcpy(ip, c->ip, sizeof(ip));
    strip_t *known = strip(lead);
    if (known && now_ms() < known->dead_till) return false;
    int me = truly(r->ip), on = me < 0 || !strcmp(lead, r->uuid) ? me : state(ip);
    if (me < 0) r->dead_till = now_ms() + DEAD_MS;
    else if (on < 0 && known) known->dead_till = now_ms() + DEAD_MS;
    if (me < 0 || on < 0 || me == CHANGES || on == CHANGES || (me == PLAYS && on == STANDS)) return false;
    if (on == STANDS) return now_ms() >= late_by();   // (what comes late may come to any of them: one may still be on its way there)
    if (S->old) return false;
    const strip_t *l = strip(lead);
    int w = l ? whose(l) : THEIRS;
    S->heard |= w == OURS;
    return w == THEIRS;                            // (the test never puts a room with one it doesn't know)
}
static int unmute(void)               // rooms that aren't as they were
{
    int left = 0;
    s_still[0] = 0;
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (r->back) continue;
        int m = r->mute ? 1 : now_ms() < r->dead_till ? -1 : muted(r);
        if (m < 0 && now_ms() >= r->dead_till) r->dead_till = now_ms() + DEAD_MS;   // (no more questions to it now: each takes seconds, and late music has to be seen)
        r->back = r->mute || m == 0 || (m > 0 && clear(r) && mute(r, false));   // (one muted before stays muted)
        if (S->heard) { S->heard = false; quiet(); }   // the test's music came just now: stopped before anything else
        if (r->back) continue;
        left++;
        if (!*s_still) strlcpy(s_still, r->name, sizeof(s_still));
    }
    return left;
}
static bool set_uri(const char *ip, const char *uri, const char *meta)
{
    if (sp_escape(S->esc, sizeof(S->esc), uri) < 0) return false;
    int k = snprintf(S->args, sizeof(S->args), "<InstanceID>0</InstanceID><CurrentURI>%s</CurrentURI><CurrentURIMetaData>", S->esc);
    if (sp_escape(S->esc, sizeof(S->esc), meta) < 0 || k + strlen(S->esc) + 30 > sizeof(S->args)) return false;
    snprintf(S->args + k, sizeof(S->args) - k, "%s</CurrentURIMetaData>", S->esc);
    return ask(ip, &AVT, "SetAVTransportURI", S->args);
}
static int not_ours(strip_t *r, unsigned first)    // -1: it didn't say, asked again. If nobody can say whose it is, that is said
{
    int n = by_name(r->ip, first);
    if (n == UNSURE && ++r->unsure < 5) return -1;
    if (n == UNSURE) S->unknown |= 1u << (r - S->r);
    return n != OURS;
}
static bool reload(strip_t *r)                     // one leader's queue, source, song and position
{
    char uri[640], a[320], tr[12] = "", pos[12] = "", mode[24] = "";
    int songs;
    unsigned first;
    if (!queue(r->ip, &songs, &first) || !uri_of(r->ip, uri, sizeof(uri), NULL, 0)) return false;
    bool here = ((S->recovered && S->phase != 'A' && S->phase != 'M') || S->ordered);   // (whichever room: a leader that leaves hands it on)
    unsigned h = hash(uri, strlen(uri));
    int not = 1;
    if (*uri && !a_queue(uri) && strcmp(uri, r->uri) && strncmp(uri, "x-rincon:", 9) && !(S->own_first && (h == S->own_first || h == S->own_was))
        && (!here || of_the_room(uri) || (not = not_ours(r, h)))) { if (not < 0) return false; S->theirs |= 1u << (r - S->r); return true; }   // the TV, or a station: somebody chose that since
    bool own = S->own_first && (first == S->own_first || first == S->own_was);
    bool other = songs != r->songs || first != r->first || (own && !r->fresh);
    if (other && songs && !own && !old_queue(first)) {   // somebody chose that since, and paused it: never replaced, unless it is surely the test's
        if (!here || first == S->p_first || (S->hushed && S->own_first) || (not = not_ours(r, first))) { if (not < 0) return false; S->theirs |= 1u << (r - S->r); return true; }
    }
    if (other) {
        if (playing(r->ip)) return false;          // never into something that plays
        if (!avt(r->ip, "RemoveAllTracksFromQueue", NULL)) return false;
        if (r->songs) {
            if (strncmp(r->list, "SQ:", 3)) return false;
            snprintf(a, sizeof(a), "<EnqueuedURI>file:///jffs/settings/savedqueues.rsq#%s</EnqueuedURI><EnqueuedURIMetaData></EnqueuedURIMetaData>"
                     "<DesiredFirstTrackNumberEnqueued>0</DesiredFirstTrackNumberEnqueued><EnqueueAsNext>0</EnqueueAsNext>", r->list + 3);
            if (!avt(r->ip, "AddURIToQueue", a) || !queue(r->ip, &songs, &first) || songs != r->songs || first != r->first) return false;
        }
        r->fresh = true;
        r->upd = S->upd;
    }
    if (!uri_of(r->ip, uri, sizeof(uri), NULL, 0)) return false;
    if (of_the_room(uri) && strcmp(uri, r->uri)) { S->theirs |= 1u << (r - S->r); return true; }   // the TV came on just now
    if (*r->uri && (other || strcmp(uri, r->uri)) && !set_uri(r->ip, r->uri, r->meta)) return false;
    if (!avt(r->ip, "GetTransportSettings", NULL) || !text("PlayMode", mode, sizeof(mode)) || !*mode) return false;
    if (strcmp(mode, r->mode)) {
        snprintf(a, sizeof(a), "<NewPlayMode>%s</NewPlayMode>", r->mode);
        if (!avt(r->ip, "SetPlayMode", a)) return false;
    }
    if (!own_queue(r->uri, r->uuid) || !r->songs || r->track < 1) return true;
    bool said = false;                             // it answered to the winding, whatever it said
    for (int k = 0;; k++) {                        // looked at again: a command may be lost, and not every song can be wound
        if (!avt(r->ip, "GetPositionInfo", NULL)) return false;
        text("Track", tr, sizeof(tr));
        text("RelTime", pos, sizeof(pos));
        bool song = atoi(tr) == r->track, wound = abs(secs(pos) - secs(r->pos)) <= 2 || secs(r->pos) < 0;
        if (song && wound) return true;
        if (k == 5) {
            if (song && said) use_log("sonos test: a song can't be wound to where it was: it is at %d s, not %d", secs(pos), secs(r->pos));
            return song && said;                   // six commands lost: that is no song that can't be wound. Once more, later
        }
        snprintf(a, sizeof(a), "<Unit>TRACK_NR</Unit><Target>%d</Target>", r->track);
        if (!song) avt(r->ip, "Seek", a);
        snprintf(a, sizeof(a), "<Unit>REL_TIME</Unit><Target>%s</Target>", r->pos);
        if (secs(r->pos) >= 0 && (avt(r->ip, "Seek", a) || s_status)) said = true;
    }
}
static bool left_alone(const strip_t *r)           // a person's now, or it was with one that is
{
    const strip_t *c = strip_c(r->coord);
    return of_person(r) || moved(r) || (c && ((of_person(c) && !(S->unknown >> (c - S->r) & 1)) || moved(c)));
}
static bool grouped(void)                          // everyone where they were
{
    if (!groups()) return false;
    for (int i = 0; i < S->n; i++) if (!left_alone(&S->r[i]) && strcmp(lead_of(&S->r[i]), S->r[i].coord)) return false;
    return true;
}
static bool butted_in(int64_t order)               // somebody's own request is at it, or was since: what was looked at before doesn't count any more
{
    char lead[32];
    return music_test_other_on() || (music_test_other() && music_test_other_order(lead, sizeof(lead)) != order);
}
static bool joins_out(void) { int64_t t = atomic_load(&S->join_ms); return t && now_ms() < t + JOIN_MS; }
static bool awaited(const strip_t *r)              // a room may still join it, on an old command. If it went now, Sonos would make one of those the leader: a group that
{                                                  // nobody can explain once Puffs is cut off (the Mac took it for a person's). So it goes last
    if (!joins_out()) return false;
    for (int k = 0; k < S->n; k++) if (&S->r[k] != r && (!strcmp(S->r[k].to, r->uuid) || !strcmp(S->r[k].to_was, r->uuid))) return true;
    return false;
}
static bool rebuild(void)                          // groups and queues. Nothing of it while anything plays, or while somebody's own request is at it
{
    bool ok = true;
    char a[128];
    int64_t order = music_test_other_order(a, 32);
    if (music_test_other_on() || !groups()) return false;
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (of_person(r) || r->done) continue;
        if (r->held) { ok = false; continue; }
        if (moved(r) && strcmp(lead_of(r), r->uuid)) { r->done = true; continue; }   // they put it with another one: its own queue has to wait for them
        if (r->loads && strcmp(lead_of(r), r->uuid)) {
            if (awaited(r) || playing(r->ip)) { ok = false; continue; }   // (plays: since the last look somebody has started something)
            avt(r->ip, "BecomeCoordinatorOfStandaloneGroup", NULL);
        }
    }
    for (int k = 0; k < 10; k++) {                 // Sonos reports a new grouping a moment later
        bool all = groups();
        for (int i = 0; all && i < S->n; i++) all = S->r[i].held || S->r[i].done || of_person(&S->r[i]) || !S->r[i].loads || !strcmp(lead_of(&S->r[i]), S->r[i].uuid);
        if (all) break;
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (r->held || r->done || of_person(r) || !r->loads) continue;
        if (butted_in(order)) return false;
        r->done = !strcmp(lead_of(r), r->uuid) && reload(r);
        ok &= r->done;
    }
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (r->held || r->loads || r->done || left_alone(r) || !strcmp(lead_of(r), r->coord)) continue;
        const strip_t *c = strip_c(r->coord);
        if (c && (c->held || (strcmp(lead_of(c), c->uuid) && !moved(c)))) { ok = false; continue; }   // that one may still play, or follows another one: it would go there too
        if (butted_in(order)) return false;
        if (awaited(r) || playing(r->ip)) { ok = false; continue; }
        snprintf(a, sizeof(a), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", r->coord);
        avt(r->ip, "SetAVTransportURI", a);
    }
    bool same = false;
    for (int k = 0; k < 10 && !(same = grouped()); k++) vTaskDelay(pdMS_TO_TICKS(300));
    for (int i = 0; i < S->n; i++) if (!S->r[i].loads && !strcmp(lead_of(&S->r[i]), S->r[i].coord)) S->r[i].done = true;
    return ok && same;
}
static bool lists_gone(const char *of)             // the Sonos playlists that kept the queues: by their title, never another one
{
    char title[80], id[12];
    snprintf(title, sizeof(title), "<dc:title>" ST_LIST "%s</dc:title>", of);
    for (int k = 0; k <= SP_MAX_ZONES; k++) {
        bool got = false;
        for (int i = 0; i < S->n && !got; i++) got = ask(S->r[i].ip, &CD, "Browse", "<ObjectID>SQ:</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag>"
                 "<Filter>dc:title</Filter><StartingIndex>0</StartingIndex><RequestedCount>200</RequestedCount><SortCriteria></SortCriteria>");
        if (!got) return false;
        int all = number("TotalMatches"), these = number("NumberReturned");
        sp_unescape(S->rx);
        char *t = strstr(S->rx, title), *p = NULL;
        if (!t) return all >= 0 && all <= these;               // (not seen among all of them)
        *t = 0;
        for (char *q = S->rx; (q = strstr(q, "<container id=\"SQ:")); q++) p = q;
        if (!p) return false;
        snprintf(id, sizeof(id), "%.*s", (int)strcspn(p + 15, "\""), p + 15);
        snprintf(S->args, sizeof(S->args), "<ObjectID>%s</ObjectID>", id);
        bool gone = false;
        for (int i = 0; i < S->n && !gone; i++) gone = ask(S->r[i].ip, &CD, "DestroyObject", S->args);
        if (!gone) return false;
    }
    return false;
}

static bool left_gone(void)                        // the one that an earlier run had to leave
{
    char id[sizeof(S->id)] = "";
    FILE *f = fopen(LEFT_FILE, "rb");
    if (!f) return true;
    if (fgets(id, sizeof(id), f)) id[strcspn(id, "\n")] = 0;
    fclose(f);
    if (*id && !lists_gone(id)) return false;
    remove(LEFT_FILE);
    use_log("sonos test: the helper playlist of an earlier test is gone too");
    return true;
}
static void left_keep(void)
{
    FILE *f = fopen(LEFT_FILE, "wb");
    if (!f) return;
    fprintf(f, "%s\n", S->id);
    for (int i = 0; i < S->n; i++) fprintf(f, "%s\n", S->r[i].ip);   // (whom to ask, before anything else is known)
    fclose(f);
    use_log("sonos test: a helper playlist can't be deleted: tried again at the next start and before the next test");
}

// ------------------------------------------------------------------ the run itself
static bool named(const char *names, const char *name)
{
    size_t l = strlen(name);
    for (const char *p = names; *p; p += strcspn(p, "|"), p += *p == '|') if (strcspn(p, "|") == l && !strncmp(p, name, l)) return true;
    return false;
}
static void answers(const char *how);
static void halt(const char *why, bool person)     // once: the first reason counts
{
    if (*S->stop) return;
    if (S->quiet_at) answers("stopped meanwhile");
    snprintf(S->stop, sizeof(S->stop), "%s", why);
    atomic_store(&s_held, true);                   // from here on the request sends no speaker anything
    char lead[32];
    int64_t order = music_test_order(lead, sizeof(lead));
    if (order < S->going) order = S->going;   // about to go out, or gone: as if it had
    if (order && order != S->last_order && order > S->ask0) {   // just now
        S->maybe = S->ordered = true;
        S->tries++;                                // (one more that may bring its music)
        if (!music_test_other()) S->title = sonos_find_title();
        S->last_order = order;
        if (S->own_first) { S->own_was = S->own_first; S->own_first = 0; }
        S->phase = 'O';
    }
    S->person = person;
    S->stop_ms = now_ms();
    music_test_drop();
    use_log("sonos test: stopped: %s, %d s in", why, (int)((now_ms() - S->t0) / 1000));
}
static const char *not_now(void)                   // why it may not begin at all. Asks no speaker
{
    time_t t = ST_NOW;
    struct tm tm;
    localtime_r(&t, &tm);
    const char *what;
    int64_t touched = owner_last_ms(&what);
    if (!wallclock_valid()) return "no time yet";
    if (tm.tm_hour < 9 || tm.tm_hour >= 20) return "not between 9 AM and 8 PM";
    if (!storage_ready()) return "no card";
    if (!sync_connected()) return "no home Wi-Fi";
    if (live_busy()) return "a talk is on";
    if (touched && now_ms() - touched < IDLE_MS) return "Puffs was used in the last 10 minutes";
    if (!sd_heap_ok()) return "low memory";
    return NULL;
}
static const char *alarms(const char *ip)          // one that may go off soon would be muted: whichever day it is for
{
    if (!ask(ip, &AC, "ListAlarms", "")) return "the alarms couldn't be read";
    sp_unescape(S->rx);
    if (!strstr(S->rx, "</Alarms>") && !strstr(S->rx, "<Alarms/>") && !strstr(S->rx, "<Alarms />")) return "the alarms couldn't be read";
    time_t t = ST_NOW;
    struct tm tm;
    localtime_r(&t, &tm);
    int now = tm.tm_hour * 60 + tm.tm_min;
    for (const char *p = S->rx; (p = strstr(p, "<Alarm ")); p++) {
        char at[12] = "", on[4] = "";
        int h = 0, m = 0;
        sp_attr(p, "StartTime", at, sizeof(at));
        sp_attr(p, "Enabled", on, sizeof(on));
        if (!strcmp(on, "0")) continue;
        if (sscanf(at, "%d:%d", &h, &m) != 2) return "the alarms couldn't be read";
        int in = h * 60 + m - now;
        if (in >= -5 && in <= ALARM_MIN) return "a Sonos alarm is due soon";
    }
    return NULL;
}
static const char *look_first(void)                // everything quiet, everyone answers, and all of it can be put back
{
    static const char SILENT[] = "a speaker didn't answer";
    char known[SP_MAX_ZONES][16];
    bool got = false;
    int nk = S->nz;
    for (int i = 0; i < nk; i++) snprintf(known[i], sizeof(known[i]), "%s", S->z[i].ip);
    for (int i = 0; i < nk && !got; i++) got = topo(known[i]);
    if (!got) return SILENT;
    for (int i = 0; i < nk; i++) {                 // one that isn't listed any more says nothing about its TV or its music
        bool there = false;
        for (int k = 0; k < S->nz; k++) there |= !strcmp(S->z[k].ip, known[i]);
        if (!there && !S->only) return SILENT;
    }
    for (int i = 0; i < S->nz; i++) {              // the whole home: nobody listens or watches anywhere. only: in its own rooms
        char uri[96], ht[16] = "";
        if (S->only && !named(S->names, S->z[i].name)) {
            for (int k = 0; k < S->nz; k++) if (named(S->names, S->z[k].name) && !strcmp(S->z[k].coord, S->z[i].coord)) return "a room is grouped with one that isn't the test's";
            continue;
        }
        if (!strcmp(S->z[i].uuid, S->z[i].coord)) {
            int p = playing(S->z[i].ip);
            if (p) return p < 0 ? SILENT : "music plays";
        }
        if (!uri_of(S->z[i].ip, uri, sizeof(uri), NULL, 0)) return SILENT;
        if (!sp_tv_in_use(uri, "")) continue;
        if (!ask(S->z[i].ip, &DP, "GetZoneInfo", "")) return SILENT;
        text("HTAudioIn", ht, sizeof(ht));
        if (!*ht || sp_tv_in_use(uri, ht)) return "a TV is on";
    }
    const char *a = alarms(S->z[0].ip);
    if (a) return a;
    int want = 0;
    for (const char *p = S->names; *p; p += strcspn(p, "|"), p += *p == '|') want++;
    for (int i = 0; i < S->nz; i++) {              // the rooms asked for, and whoever is grouped with one now
        bool with = false, target = named(S->names, S->z[i].name);
        for (int k = 0; k < S->nz; k++) with |= !strcmp(S->z[k].coord, S->z[i].coord) && named(S->names, S->z[k].name);
        want -= target;
        if (!with) continue;
        strip_t *r = &S->r[S->n++];
        strlcpy(r->uuid, S->z[i].uuid, sizeof(r->uuid));
        strlcpy(r->ip, S->z[i].ip, sizeof(r->ip));
        strlcpy(r->coord, S->z[i].coord, sizeof(r->coord));
        strlcpy(r->name, S->z[i].name, sizeof(r->name));
        r->target = target;
        r->loads = !strcmp(r->uuid, r->coord);
        strlcpy(r->seen, r->coord, sizeof(r->seen));
    }
    if (want || !S->n) return "a room of the test isn't there";
    if (!left_gone()) return "the helper playlist of an earlier test can't be deleted yet";
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        char v[12] = "";
        if ((r->vol = r->now_vol = volume(r)) < 0 || (r->mute = muted(r)) < 0) return SILENT;
        if (!queue(r->ip, &r->songs, &r->first)) return SILENT;
        r->upd = S->upd;
        if (!r->loads) continue;
        if (!avt(r->ip, "GetTransportInfo", NULL)) return SILENT;
        text("CurrentTransportState", r->state, sizeof(r->state));
        if (!avt(r->ip, "GetTransportSettings", NULL)) return SILENT;
        text("PlayMode", r->mode, sizeof(r->mode));
        if (!avt(r->ip, "GetPositionInfo", NULL)) return SILENT;
        text("Track", v, sizeof(v));
        r->track = atoi(v);
        text("RelTime", r->pos, sizeof(r->pos));
        if (!uri_of(r->ip, r->uri, sizeof(r->uri), r->meta, sizeof(r->meta))) return SILENT;
        one_line(r->uri);
        one_line(r->meta);
        if (!*r->state || !*r->mode) return SILENT;
        if (!*r->pos || strchr(r->pos, ' ')) snprintf(r->pos, sizeof(r->pos), "0:00:00");
        if (strlen(r->uri) >= sizeof(r->uri) - 1 || strlen(r->meta) >= sizeof(r->meta) - 1 || strstr(r->uri, "x-sonos-vli") || strstr(r->uri, "x-rincon-stream"))
            return "what is loaded can't be loaded again";
        if (*r->uri && !a_queue(r->uri) && !of_the_room(r->uri)) return "a station is loaded";   // the order may bring that very one: nobody could tell the two apart
    }
    return NULL;
}
static const char *keep_queues(void)               // each one as a Sonos playlist, for the time of the test: every song, in its order
{
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        char a[160];
        if (!r->loads || !r->songs) continue;
        snprintf(a, sizeof(a), "<Title>" ST_LIST "%s</Title><ObjectID></ObjectID>", S->id);
        if (!avt(r->ip, "SaveQueue", a) && !s_status) return "a speaker didn't answer";
        if (s_status != 200 || !text("AssignedObjectID", r->list, sizeof(r->list)) || strncmp(r->list, "SQ:", 3)) return "what is loaded can't be loaded again";
        snprintf(S->args, sizeof(S->args), "<ObjectID>%s</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>dc:title</Filter>"
                 "<StartingIndex>0</StartingIndex><RequestedCount>1</RequestedCount><SortCriteria></SortCriteria>", r->list);
        if (!ask(r->ip, &CD, "Browse", S->args) || number("TotalMatches") != r->songs) return "what is loaded can't be loaded again";
    }
    return NULL;
}
static bool all_muted(void)                        // read now, every one of them
{
    bool ok = true;
    for (int i = 0; i < S->n; i++) {
        if (muted(&S->r[i]) == 1) S->r[i].muted_at = S->r[i].heard_at = now_ms();
        else ok = false;
    }
    return ok;
}
static const char *mute_all(void)
{
    for (int i = 0; i < S->n; i++) if (!S->r[i].mute && !mute(&S->r[i], true)) return "a room didn't confirm its mute";
    return all_muted() ? NULL : "a room didn't confirm its mute";
}
static bool avt_quiet(strip_t *r, const char *action, const char *args)   // not in a room where somebody has started something since
{
    int on = playing(r->ip);
    if (on > 0) S->person = true;
    if (on) return false;                          // (no answer is no "nothing plays")
    told(r, action, args ? args : "");             // (it may take effect only seconds later: the test's own doing then, nobody else's)
    avt(r->ip, action, args);
    return true;
}
static const char *not_quiet(void) { return S->person ? "music was started there" : "a room didn't say whether it plays"; }
static const char *probe(void)                     // does joining a group lift a mute? Two rooms, never the one to ask about first; nothing is loaded for it
{
    strip_t *a = NULL, *b = NULL;
    S->probe_said = -1;
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (!r->target || named(S->first, r->name)) continue;
        if (!b) b = r; else if (!a) a = r;
    }
    if (!a) return NULL;                           // one room: nothing to find out
    char x[128];
    for (int k = 0; k < 2; k++) if (!avt_quiet(k ? a : b, "BecomeCoordinatorOfStandaloneGroup", NULL)) return not_quiet();
    vTaskDelay(pdMS_TO_TICKS(500));
    snprintf(x, sizeof(x), "<CurrentURI>x-rincon:%s</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>", b->uuid);
    S->join_ms = now_ms();                         // (it may take effect only after the restore. The restore's own joins don't count: its old leader would wait for them for ever)
    if (!avt_quiet(a, "SetAVTransportURI", x)) return not_quiet();
    bool in = false;
    for (int k = 0; k < 15 && !in; k++) { vTaskDelay(pdMS_TO_TICKS(300)); in = groups() && !strcmp(lead_of(a), b->uuid); }
    if (!in) return "two rooms didn't join for the mute check";
    vTaskDelay(pdMS_TO_TICKS(700));
    bool kept = all_muted();
    if (!avt_quiet(a, "BecomeCoordinatorOfStandaloneGroup", NULL)) return not_quiet();
    vTaskDelay(pdMS_TO_TICKS(1000));
    kept &= all_muted();
    S->probe_said = kept;
    use_log("sonos test: joining and leaving a group %s", kept ? "keeps the mute" : "LIFTS a mute");
    return kept ? NULL : "joining a group lifts a mute";
}
// the request, as after a talk
static void test_ask(void *arg)
{
    (void)arg;
    S->how = music_test_ask(S->rooms, S->said, S->query, S->text, sizeof(S->text));
    S->asked_over = true;
    vTaskDeleteWithCaps(NULL);
}
static bool proven(void) { return S->move_ms && S->all_ms; }
static void stop_now(const strip_t *r)             // the test's music, or what may be it
{
    strip_t *l = strip(*own_lead() ? own_lead() : lead_of(r));
    int songs;
    unsigned first;
    bool room;
    if (S->ordered && l && (now_ms() - S->ours_ms < 3000 || !loaded(l, &songs, &first, &room) || (!room && (S->own_first ? first == S->own_first || first == S->own_was : songs && !untouched(l, first))))) avt(l->ip, "Stop", NULL);
}
static void unmuted_now(strip_t *r, int64_t now)   // a volume press may do that: the music stops at once, before anything else
{
    S->unmuted = true;
    stop_now(r);
    if (S->ordered && !S->own_first) mute(r, true);   // its order is still on the way: silent till that is known, seconds, then theirs again
    if (S->ordered) {                              // (it may have another leader by now)
        S->stop_took = (int)(now_ms() - r->muted_at);
        use_log("sonos test: a room wasn't muted any more: the music was stopped %d ms after it was last heard muted (seen after %d ms)", S->stop_took, (int)(now - r->muted_at));
    }
    halt("a room was unmuted at the speaker", true);
}
static void started_there(strip_t *l)
{
    is_theirs(l);
    S->theirs |= 1u << (l - S->r);
    halt("music was started there", true);
    card_save();                                   // (at once: cut off from here on, nobody could tell it from the test's)
    mac_tell(false, 0, NULL, NULL, NULL);
}
static void all_play(const char *lead)             // each room says itself that it plays; one a time, so that the mutes come round again within a second
{
    if (S->all_ms || !S->order_ms) return;
    bool all = true;
    int asked = 0;
    int64_t last = 0;
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (!r->target) continue;
        bool in = !strcmp(lead_of(r), lead);
        if (in && !r->in_ms) r->in_ms = (int)(now_ms() - S->ask0);
        if (in && !r->plays && S->play_ms && !asked) { asked++; r->plays = state(r->ip) > STANDS; }   // (the leader plays: its own word)
        all &= in && r->plays;
        if (S->ask0 + r->in_ms > last) last = S->ask0 + r->in_ms;
    }
    if (all) S->all_ms = last;
}
static bool on_record(void)
{
    bool ok = card_save() && (mac_tell(false, 0, NULL, NULL, NULL) || mac_tell(false, 0, NULL, NULL, NULL));
    if (!ok) atomic_store(&s_unkept, true);
    return ok;
}
bool sonos_test_going(const char *group)           // on record, here and on the Mac, before it goes out: else nobody could tell later whose music plays there
{
    if (!S || atomic_load(&s_held)) return false;
    char lead[32];
    snprintf(lead, sizeof(lead), "%.*s", (int)strcspn(group, ":"), group);
    if (*own_lead() && strcmp(own_lead(), lead)) strlcpy(S->lead_was, own_lead(), sizeof(S->lead_was));
    strlcpy(S->sent_to, lead, sizeof(S->sent_to));
    strlcpy(S->own_lead, lead, sizeof(S->own_lead));
    if (S->own_first) { S->own_was = S->own_first; S->own_first = 0; }
    S->phase = 'O';
    S->going = now_ms();
    S->goings++;
    return on_record() && !atomic_load(&s_held);   // (halt looks at S->going after it has set that: one of the two sees the other)
}
bool sonos_test_may(const char *ip, bool plays, const char *lead, const char *head)   // lead: the one it follows; head: the one that really leads it
{
    if (!S || !atomic_load(&s_asks)) return true;
    if (plays) {
        const char *who = head;                    // (the one it follows may have been put with the test's leader itself)
        for (int i = 0; i < S->n && !*head; i++) if (!strcmp(S->r[i].ip, ip)) who = S->r[i].uuid;
        if (!(*who && S->ordered && is_lead(who))) { sonos_test_person(); return false; }   // (with the test's leader it is the test's music)
        if (!*lead) return false;                  // it leads it by now: it stays there
    }
    if (!*lead) return true;
    for (int i = 0; i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (strcmp(r->ip, ip) || !strcmp(lead, r->seen) || !strcmp(lead, r->coord) || !strcmp(lead, r->to) || !strcmp(lead, own_lead()) || explained(r, lead)) continue;
        strlcpy(r->odd, lead, sizeof(r->odd));     // (the watching looks for itself, and then it is so)
        return false;
    }
    return true;
}
static bool watch_groups(const char *lead)         // false: somebody has changed one
{
    if (!groups()) return true;
    if (S->moved) {
        strip_t *l = strip(own_lead());
        if (l && S->ours_ms && now_ms() - S->ours_ms < 3000) avt(l->ip, "Stop", NULL);   // at once: a room that was put there isn't muted
        halt(S->doubted ? "a group changed, not known why" : "a group was changed", true);
        return false;
    }
    all_play(lead);
    return true;
}
static bool loads_now(const strip_t *r)             // it was told to play, and was read as muted since then: it says nothing because it loads
{
    return S->ordered && !strcmp(r->uuid, own_lead()) && r->muted_at > S->last_order && now_ms() - S->last_order < LOST_MS;
}
static void open_drop(void) { for (int i = 0; i < 2; i++) { if (S->open[i].at) sd_mute_drop(S->open[i].s); S->open[i].at = 0; } }
static void open_ask(const strip_t *r, int i)
{
    int64_t at = now_ms();
    int s = sd_mute_ask(r->ip);
    if (s < 0) asked('T', r->ip, "GetMute-open", at, 0, 0);
    S->open[i].s = s;
    S->open[i].at = s < 0 ? 0 : at;
}
static int open_said(const strip_t *r)             // 1 muted, 0 not, -2 still open, -1 none is
{
    int said = -1;
    for (int i = 0; i < 2; i++) {
        if (!S->open[i].at) continue;
        int v = now_ms() - S->open[i].at > QUIET_MS ? (sd_mute_drop(S->open[i].s), -1) : sd_mute_said(S->open[i].s);
        if (v == -2) { if (said == -1) said = -2; continue; }
        asked('T', r->ip, "GetMute-open", S->open[i].at, v < 0 ? 0 : 200, 0);
        S->open[i].at = 0;
        if (v >= 0) said = said == 0 ? 0 : v;      // (either one says it isn't: so it is)
    }
    return said;
}
static void answers(const char *how)               // the leader's silence is over
{
    open_drop();
    int64_t ms = now_ms() - S->quiet_at;
    use_log("sonos test: the leader said nothing for %d ms, from %d ms after the order: %s", (int)ms, (int)(S->quiet_at - S->last_order), how);
    S->quiet_ms += ms;
    S->quiet_at = 0;
}
static void watch_once(void)                       // about every quarter of a second, from the request till it is stopped
{
    char lead[32], v[16] = "";
    const char *what;
    if (*S->stop) return;
    int64_t order = music_test_order(lead, sizeof(lead));
    if (music_test_other()) { S->request = true; halt("something else was asked for", true); return; }
    if (*lead && !S->group_ms) S->group_ms = now_ms();
    if (order && order != S->last_order) {         // another try makes another queue
        if (*own_lead() && strcmp(own_lead(), lead)) strlcpy(S->lead_was, own_lead(), sizeof(S->lead_was));
        strlcpy(S->sent_to, lead, sizeof(S->sent_to));
        strlcpy(S->own_lead, lead, sizeof(S->own_lead));
        if (!S->order_ms) S->order_ms = order;
        S->last_order = order;
        S->tries++;
        if (S->own_first) { S->own_was = S->own_first; S->own_first = 0; }
        S->emptied = false;
        S->ordered = true;
        S->phase = 'O';
        card_save();                               // where it went: for whoever puts it back
    }
    if (order && !S->title) S->title = sonos_find_title();   // (soon: a person's request may be the newest one then)
    for (int i = 0; i < S->n; i++) {               // first of all, each time
        strip_t *r = &S->r[i];
        bool quiet = S->quiet_at && !strcmp(r->uuid, own_lead());
        int m = quiet ? open_said(r) : -1;
        if (m == -2) {
            if (loads_now(r)) {
                int64_t now = now_ms(), last = S->open[1].at ? S->open[1].at + QUIET_NEXT_MS : S->open[0].at + QUIET_2ND_MS;
                if (now > last) {
                    if (S->open[1].at) { sd_mute_drop(S->open[1].s); asked('T', r->ip, "GetMute-open", S->open[1].at, 0, 0); S->open[1].at = 0; }
                    open_ask(r, 1);
                }
                continue;
            }
            m = -1;                                // it has had its time: asked as before, and stopped if it still says nothing
        }
        if (m < 0 && r->silent_at && now_ms() - r->silent_at < (quiet ? 1000 : 3000)) continue;   // one that doesn't answer holds up the others only now and then
        if (m < 0) m = muted(r);
        bool loads = m < 0 && loads_now(r) && state(r->ip) < 0;   // it says nothing at all: a mute alone that isn't told is something else
        if (m < 0 && S->ordered && !loads && ask_in(r->ip, &RC, "GetMute", MASTER, 2000)) m = number("CurrentMute");
        int64_t now = now_ms();
        r->silent_at = m < 0 ? now : 0;
        if (loads) {
            if (!S->quiet_at) { S->quiet_at = r->muted_at; mac_tell(false, 0, NULL, NULL, NULL); }   // (does the Mac answer at this moment? In the record)
            if (!S->open[0].at) open_ask(r, 0);
            continue;
        }
        if (S->quiet_at && !strcmp(r->uuid, own_lead())) answers(m < 0 ? "given up" : m ? "still muted" : "not muted any more");
        if (m == 0) { unmuted_now(r, now); return; }
        if (m < 0 && S->ordered) { stop_now(r); halt("a room didn't say whether it is still muted", false); return; }   // twice in a row: not known
        if (m == 1) r->muted_at = r->heard_at = now;
        else if (now - r->heard_at > 20000) { halt("a room stopped answering", false); return; }
        if (!order && (!strcmp(lead_of(r), r->uuid) || !strip(lead_of(r))) && playing(r->ip) > 0 && !music_test_order(lead, sizeof(lead))) {   // before the order nobody else has started anything
            strip_t *l = strip(lead_of(r));
            int songs;
            if (!l) l = r;
            queue(l->ip, &songs, &S->seen_first);
            started_there(l);
            return;
        }
    }
    if (atomic_load(&s_theirs)) { halt("music was started there", true); return; }
    if (owner_last_ms(&what) > S->owner0) { halt("Puffs was touched", true); return; }
    if (live_busy()) { halt("a talk began", true); return; }
    if (atomic_load(&s_unkept)) { halt("the order couldn't be kept on record", false); return; }
    if (atomic_load(&s_lifted)) { halt("a room in the group wasn't muted before the order", false); return; }
    if (now_ms() - S->t0 > RUN_MS || now_ms() - S->ask0 > ASK_MS) { halt("it took too long", false); return; }
    if (now_ms() - S->mac_ms > 10000 && now_ms() - S->mac_try > 4000 && !mac_tell(false, 0, NULL, NULL, NULL) && now_ms() - S->mac_ms > MAC_LOST_MS) { halt("the Mac doesn't answer", false); return; }
    int turn = S->turn++;                          // two more questions each time, so that the mutes come round again soon
    strip_t *t = &S->r[turn % S->n];
    if (S->quiet_at && !strcmp(t->uuid, own_lead())) return;   // one question at a time to it, and that is its mute
    int vol = volume(t);                           // (moved in an app a mute stays)
    if (vol >= 0 && vol != t->now_vol) { t->now_vol = vol; if (muted(t) == 0) unmuted_now(t, now_ms()); else halt("a volume was changed", true); return; }
    if (turn % 2 == 0) { watch_groups(lead); return; }
    if (S->quiet_at) return;
    strip_t *l = order && *lead ? strip(lead) : NULL;
    if (!l) return;
    if (!S->own_first) {                           // its queue is the test's from the moment that it isn't the old one, unless its name says no
        int songs;
        unsigned first;
        bool room;
        if (!loaded(l, &songs, &first, &room)) return;
        S->emptied |= !songs;
        if (!songs || (untouched(l, first) && state(l->ip) <= STANDS)) return;
        int64_t now = now_ms();
        int w = whose(l);
        if (w == THEIRS) { started_there(l); return; }
        if (w != OURS) return;
        S->own_first = S->seen_first;
        S->load_ms = S->ours_ms = now;
        S->phase = 'P';
        card_save();
        mac_tell(false, 0, NULL, NULL, NULL);
        return;
    }
    if (turn % 8 == 1) {          // does another room play something of its own?
        strip_t *o = &S->r[S->look++ % S->n];
        for (int k = 0; k < S->n && !strcmp(lead_of(o), lead); k++) o = &S->r[S->look++ % S->n];
        char uri[96];
        if (strcmp(lead_of(o), lead)) {
            S->seen_first = 0;
            if (state(o->ip) > STANDS && uri_of(o->ip, uri, sizeof(uri), NULL, 0) && strncmp(uri, "x-rincon:", 9) && state(o->ip) > STANDS) { started_there(o); return; }   // (its own word, before and after: what it followed a moment ago may play the test's)
        }
    }
    int on = state(l->ip);                         // (the order's own leader)
    if (on < 0) return;
    if (!on) { if (S->move_ms) halt("the music was paused", true); return; }
    if (turn % 4 == 1) {
        int w = whose(l);
        if (w == OURS) { S->ours_ms = now_ms(); plays_ours(); }
        if (w == THEIRS) started_there(l);
        else if (w == OURS && S->seen_first != S->own_first) { S->own_was = S->own_first; S->own_first = S->seen_first; }   // the one before was a person's, or an earlier order's
        else if (w == UNSURE && S->seen_first && S->seen_first != S->own_first && S->name) halt("other music was loaded there", true);
        return;
    }
    if (S->move_ms) { all_play(lead); return; }
    if (!avt(l->ip, "GetPositionInfo", NULL)) return;
    text("RelTime", v, sizeof(v));
    int pos = secs(v);
    if (!S->play_ms) { S->play_ms = now_ms(); S->last_pos = pos; }
    else if (pos > S->last_pos) { S->last_pos = pos; if (++S->moves == 2) S->move_ms = now_ms(); }   // three readings, each further on
}
#ifdef SONOS_TEST_SIM
void sonos_test_sim_tick(void)
{
    static bool in;
    static int64_t at;
    if (in || s_wait != WATCH_WAIT || !S || !atomic_load(&s_asks) || S->asked_over || now_ms() - at < 50) return;   // (its own loop goes on after that)
    in = true;
    watch_once();
    at = now_ms();
    in = false;
}
#endif
static int since(int64_t t) { return t ? (int)(t - S->ask0) : -1; }

static bool at_song(const strip_t *r)
{
    char tr[12] = "";
    if (!own_queue(r->uri, r->uuid) || !r->songs || r->track < 1) return true;
    return avt(r->ip, "GetPositionInfo", NULL) && text("Track", tr, sizeof(tr)) && atoi(tr) == r->track;
}
static bool mac_may_be_at_it(void)                 // no word from it for so long that it may have begun to put things back: what has changed may be its doing
{
    if (!S->mac_has || now_ms() - S->mac_heard < 100 * 1000) { S->without = 0; return false; }
    bool there = false;
    for (int i = 0; i < S->n && !there; i++) there = topo(S->r[i].ip);
    return !there || ++S->without < 4;             // (the speakers answer, and it doesn't: it is off)
}
static int as_saved(const strip_t *r)              // after groups(). 1: its group, its queue and its song are as before; 0: not; -1: it didn't say
{
    int songs;
    unsigned first;
    if (strcmp(lead_of(r), r->coord)) return 0;
    if (!r->loads) return 1;
    if (!queue(r->ip, &songs, &first)) return -1;
    return songs == r->songs && first == r->first && at_song(r);
}
static bool still_so(void)                         // a last look: a room that leaves late hands its queue to another one, which was done already
{
    bool ok = groups();
    for (int i = 0; ok && i < S->n; i++) {
        strip_t *r = &S->r[i];
        if (left_alone(r) || as_saved(r) == 1) continue;
        r->done = ok = false;
    }
    return ok || ++S->looks > 3;
}
static bool late_start(void)                       // true: it came, or a room joined late, so everything once more. All is back, but an order that was never seen to arrive, or a second one, may still
{
    bool order = *own_lead() && (S->ordered || S->recovered) && !(S->hushed && settled());
    int64_t joins = atomic_load(&S->join_ms) ? atomic_load(&S->join_ms) + JOIN_MS : 0;
    if (!order && now_ms() >= joins) return !still_so();
    int64_t by = last_out();
    by = (by > S->hush_ms ? by : S->hush_ms) + (settled() ? SEEN_MS : UNSEEN_MS);
    if (!order) by = joins; else if (by < joins) by = joins;
    for (; now_ms() < by && !music_test_other_on() && !S->newer; vTaskDelay(pdMS_TO_TICKS(300))) {
        if (now_ms() < joins && groups()) {        // a room that joins only now
            bool off = false;
            for (int i = 0; i < S->n; i++) if (!left_alone(&S->r[i]) && strcmp(lead_of(&S->r[i]), S->r[i].coord)) { S->r[i].done = false; off = true; }
            if (off && !rebuild()) return true;
        }
        if (!order) continue;
        strip_t *to = strip(own_lead()), *l = to && groups() ? strip(lead_of(to)) : NULL;   // it may follow another one again, as before
        if (to && !l) quiet();                     // (a person's group: looked at, and said)
        if (!l) continue;
        bool came = false;
        for (int i = 0; i < S->n; i++) {           // a room that was still on its way there
            strip_t *r = &S->r[i];
            if (r != to && !strcmp(lead_of(r), to->uuid) && strcmp(r->coord, to->uuid) && !left_alone(r)) { r->done = false; came = true; }
        }
        if (came && !rebuild()) return true;
        if (truly(l->ip) < PLAYS || whose(l) != OURS) continue;
        if (!S->own_first) { S->own_first = S->seen_first; S->phase = 'P'; }
        plays_ours();
        if (!hush(l)) continue;
        S->hushed = true;
        S->hush_upd = S->arr_upd;
        S->theirs &= ~(1u << (l - S->r));
        for (int i = 0; i < S->n; i++) if (!moved(&S->r[i])) S->r[i].done = false;
        use_log("sonos test: its music came late: stopped, and put back again");
        return true;
    }
    return !music_test_other_on() && !S->newer && !still_so();
}
static void nameless(void)                         // without a name a person's start can't be told from the test's own: known after the first run
{
    if (S->own_first && !S->name && S->name_of_first == S->own_first) use_log("sonos test: the speaker doesn't say which playlist it plays");
}
static void learn(void)                            // its playlist's name, as Sonos and as the speaker say it: what is called otherwise next time is a person's
{
    if (S->tries != 1 || S->person || !S->title || !S->name || S->name_of_first != S->own_first || S->k_name) return;
    int seen = S->title == S->f_order && S->name == S->f_name ? 2 : 1;   // twice the same: once may have been somebody's, started in that very second
    FILE *f = fopen(KNOWN_FILE, "wb");
    if (!f) return;
    fprintf(f, "%08x %08x %d\n", S->title, S->name, seen);
    fclose(f);
    use_log("sonos test: the playlist's name is kept (%d of 2), %s", seen, S->title == S->name ? "the speaker calls it as Sonos does" : "the speaker calls it otherwise than Sonos");
}
static void age(void)                              // hours later nothing is put back any more. A clock that isn't known counts as that
{
    long long t = wallclock_valid() ? (long long)ST_NOW : 0;
    S->old = !t || !S->began || t < S->began - 120 || t - S->began > OLD_S;
}
static void newer(void)                            // somebody has asked Puffs for something meanwhile
{
    char lead[32];
    if (S->maybe && S->asked_over) {               // it was about to go out as the test was stopped: did it?
        S->maybe = false;
        if (music_test_order(lead, sizeof(lead)) < S->going && !--S->tries) S->ordered = false;
    }
    if (S->recovered || !music_test_other()) return;
    S->request = S->person = true;
    atomic_store(&s_hide, false);                  // what plays may be theirs
    int64_t order = music_test_other_order(lead, sizeof(lead));
    if (order > S->t0) { S->newer = true; S->newer_ms = order; strlcpy(S->newer_lead, lead, sizeof(S->newer_lead)); }   // it went there; the test's own may still come elsewhere
}
static void put_back(bool begun)                   // till every room is as it was; the card and the Mac keep it that long
{
    char *res = S->esc;                            // (not in use at the end)
    int64_t t0 = now_ms(), told = 0;
    int left = S->n, build = 0, gap = 1000;
    if (S->quiet_at) answers("over meanwhile");    // (from here on it is asked like every other one)
    bool built = false, lists = false, busy = false, back = false;
    if (S->phase != 'D') {
        if (S->phase == 'S') left = 0;             // nothing was touched yet
    again:
        while (S->phase != 'S') {
            // the Mac may have begun, or finished, while Puffs was away: two at once would load a queue twice
            mac_tell(false, left, NULL, &busy, &back);   // (once it has begun, it ends it)
            if (back) { left = 0; built = true; use_log("sonos test: the Mac had put it back already"); break; }
            age();
            newer();
            busy = busy || mac_may_be_at_it();
            busy &= !S->request;                   // (it knows nothing of that)
            if (S->old) {                          // no pause, no group, no queue: only what the test muted, once nothing plays there
                if (!busy) { groups(); left = unmute(); }
                if (!left && (wallclock_valid() || now_ms() - t0 > 3 * 60 * 1000)) { use_log("sonos test: what was saved is too old: only unmuted"); break; }
            } else if (!busy && groups()) {
                quiet();
                if (S->person || S->theirs || S->moved || S->recovered) left = unmute();   // the person first
                if (S->person && !S->stopped_ms) S->stopped_ms = now_ms();
                for (int i = 0; i < S->n; i++) {   // one had to leave its group since, or the Mac made it leave
                    strip_t *r = &S->r[i];
                    if (!moved(r) && strcmp(lead_of(r), r->coord)) r->done = false;
                    built &= r->done || left_alone(r);
                }
                if (!built) { build += !left; built = rebuild(); }
                left = unmute();
                if (!left && (built || (build >= 5 && now_ms() - t0 > 10 * 60 * 1000))) break;   // (a room that comes back in ten minutes joins its group again)
            }
            S->pass++;
            if (left && now_ms() - t0 > TELL_MS) {
                if (!atomic_exchange(&s_has_still, true)) use_log("sonos test: %d rooms may still be muted, asked on", left);
                atomic_store(&s_hide, false);
            } else if (!left) {
                atomic_store(&s_has_still, false);
                if (now_ms() - t0 > TELL_MS) atomic_store(&s_hide, false);
            }
            bool soon = now_ms() < late_by() || joins_out() || music_test_other_on();
            vTaskDelay(pdMS_TO_TICKS(soon ? 700 : gap));
            if (!soon && (gap = gap * 3 / 2) > 20000) gap = 20000;
        }
        atomic_store(&s_has_still, false);
        if (!back && !S->old && S->phase != 'S' && late_start()) { built = false; goto again; }
        int took = (int)(now_ms() - t0);
        if (begun) nameless();
        if (begun && proven() && !*S->stop) learn();
        for (int k = 0; k < 5 && !lists; k++) { lists = lists_gone(S->id); if (!lists) vTaskDelay(pdMS_TO_TICKS(1000)); }
        music_test_over(S->pick);
        int vols = 0, dark = 0, in = 0, of = 0;
        for (int i = 0; i < S->n; i++) { int v = S->phase == 'S' ? S->r[i].vol : volume(&S->r[i]); dark += v < 0; vols += v >= 0 && v != S->r[i].vol; in += S->r[i].plays; of += S->r[i].target; }
        bool same = S->phase == 'S';               // what is said about groups and queues comes from the speakers, asked now, whoever has put them back
        int off = 0, dim = 0, lost = 0;            // not as before; no answer; not as before, and nobody's doing that is known
        for (int k = 0; !same && k < 3; k++) {
            off = dim = lost = 0;
            if (!groups()) dim = S->n;
            else for (int i = 0; i < S->n; i++) { int v = as_saved(&S->r[i]); dim += v < 0; off += !v; lost += !v && !left_alone(&S->r[i]); }
            if (!dim) break;
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        same = same || !(dim + lost);
        const char *how = *S->stop ? S->stop : !begun ? "Puffs restarted in the middle" : proven() ? "it played" : "it didn't play";
        int k = snprintf(res, sizeof(S->esc), "{\"id\":\"%s\",\"ok\":%s,\"how\":\"%s\",\"rooms\":%d,\"in\":%d,\"lead\":\"%s\",\"head\":%d,\"late\":%d,\"mute_kept_on_join\":%d,"
                         "\"ms\":{\"group\":%d,\"order\":%d,\"loaded\":%d,\"plays\":%d,\"moves\":%d,\"all\":%d,\"unmuted_to_paused\":%d,\"run\":%d,\"back\":%d,\"leader_quiet\":%d},\"plays_elsewhere\":%s,\"orders\":%d,\"joined_ms\":[",
                         S->id, proven() && !*S->stop ? "true" : "false", how, of, in, *S->lead ? "set" : "auto", S->head, S->late, S->probe_said,
                         since(S->group_ms), since(S->order_ms), since(S->load_ms), since(S->play_ms), since(S->move_ms), since(S->all_ms), S->unmuted ? S->stop_took : -1,
                         begun ? (int)(t0 - S->t0) : -1, took, (int)S->quiet_ms, S->loose ? "true" : "false", S->tries);
        bool some = false;
        for (int i = 0; i < S->n; i++) if (S->r[i].target) { k += snprintf(res + k, sizeof(S->esc) - k, "%s%d", some ? "," : "", S->r[i].plays ? S->r[i].in_ms : -1); some = true; }
        snprintf(res + k, sizeof(S->esc) - k, "],\"restored\":{\"rooms_left\":%d,\"groups_and_queues\":%s,\"rooms_not_as_before\":%d,\"rooms_not_known\":%d,\"theirs\":%s,\"not_known_whose\":%s,\"lists_gone\":%s,\"volumes_changed\":%d,\"volumes_not_known\":%d,\"passes\":%d,\"by_mac\":%s}}",
                 left, same ? "true" : "false", off, dim, S->theirs || (S->moved && S->shown) ? "true" : "false", S->unknown || (S->moved && !(S->shown && !S->doubted)) ? "true" : "false", lists ? "true" : "false", vols, dark, S->pass + 1, back ? "true" : "false");
        use_log("sonos test: %s; put back in %d ms: %s%s%s%s", how, took, dim && !lost ? "groups or queues NOT known" : same ? S->moved && !(S->shown && !S->doubted) ? "a group was left as it is, not known whose, the rest as it was" : S->unknown ? "a queue was left loaded, not known whose, the rest as it was" : S->theirs || S->moved ? "what a person started was left, the rest as it was" : "groups and queues as they were" : "groups or queues NOT as they were",
                vols ? ", a volume is another one" : "", dark ? ", a volume isn't known" : "", lists ? "" : ", a helper playlist is left");
        storage_append("sonostest.log", res);
        storage_append("sonostest.log", "\n");
        atomic_store(&s_hide, false);
        asked_keep();
        int rest = 10000;                          // (the Mac takes over after two minutes without a word)
        for (int64_t by = now_ms() + 30 * 60 * 1000; !lists && now_ms() < by;) {   // Sonos can't be asked now: a while later
            if ((rest *= 2) > 80000) rest = 80000;
            vTaskDelay(pdMS_TO_TICKS(rest));
            mac_tell(false, 0, NULL, NULL, NULL);
            lists = lists_gone(S->id);
            if (lists) use_log("sonos test: the helper playlist is gone too");
        }
        if (!lists) left_keep();
        S->phase = 'D';
        card_save();
    } else res = NULL;
    atomic_store(&s_hide, false);
    for (int k = 0; !mac_tell(false, 0, res, NULL, NULL) && S->mac_has; k++) {      // it must know: else it would put back an old state later
        if (!told) { told = now_ms(); use_log("sonos test: over; the Mac doesn't know yet"); }
        vTaskDelay(pdMS_TO_TICKS(k < 5 ? 2000 : 30000));
    }
    card_drop();
}
static void test_run(void *arg)
{
    bool begun = !arg;                             // else: put back what a restart left
    const char *no = NULL, *what;
    if (arg == (void *)2) {                        // only a playlist is left
        FILE *f = fopen(LEFT_FILE, "rb");
        char t[24];
        for (int k = 0; f && S->n < SP_MAX_ZONES && fgets(t, sizeof(t), f); k++) {
            t[strcspn(t, "\n")] = 0;
            if (k) strlcpy(S->r[S->n++].ip, t, sizeof(S->r[0].ip));
        }
        if (f) fclose(f);
        for (int k = 0; k < 5 && !left_gone(); k++) vTaskDelay(pdMS_TO_TICKS(60000));
        goto over;
    }
    if (begun) {
        S->t0 = S->mac_ms = now_ms();
        S->probe_said = -1;
        S->began = (long long)ST_NOW;
        FILE *f = fopen(KNOWN_FILE, "rb");
        if (f) { int seen = 0; if (fscanf(f, "%x %x %d", &S->f_order, &S->f_name, &seen) == 3 && seen > 1) { S->k_order = S->f_order; S->k_name = S->f_name; } fclose(f); }
        S->owner0 = owner_last_ms(&what);
        no = look_first();
        if (!no) {
            S->phase = 'S';
            if (!card_save()) no = "the card can't keep what is to be put back";
            else if (!(no = keep_queues()) && !card_save()) no = "the card can't keep what is to be put back";
            else if (!no && !mac_tell(true, 0, NULL, NULL, NULL)) no = "the Mac can't keep what is to be put back";
            if (!no && owner_last_ms(&what) > S->owner0) no = "Puffs was touched";
            if (!no && music_test_other()) no = "something else was asked for";
        }
        if (no) {
            use_log("sonos test: not run: %s. Nothing was muted", no);
            snprintf(S->stop, sizeof(S->stop), "not run: %s", no);
            if (!S->phase) {                       // nothing saved, nothing to put back: only said
                snprintf(S->esc, sizeof(S->esc), "{\"id\":\"%s\",\"ok\":false,\"skipped\":true,\"how\":\"%s\"}", S->id, S->stop);
                storage_append("sonostest.log", S->esc);
                storage_append("sonostest.log", "\n");
                S->phase = 'D';
                mac_tell(false, 0, S->esc, NULL, NULL);
                goto over;
            }
        } else {
            if (!keep('M')) no = "what is to be put back couldn't be kept";
            if (!no) no = mute_all();
            if (!no && S->probe) no = probe();
            if (!no && !keep('A')) no = "what is to be put back couldn't be kept";
            if (!no && !all_muted()) no = "a room wasn't muted right before";
            if (!no && owner_last_ms(&what) > S->owner0) { no = "Puffs was touched"; S->person = true; }
            if (!no && music_test_other()) { no = "something else was asked for"; S->person = S->request = true; }
            if (no) halt(no, S->person);
            else {
                use_log("sonos test: %d rooms muted, the request begins", S->n);
                S->ask0 = now_ms();
                S->group_ms = 0;
                atomic_store(&s_lifted, false);
                atomic_store(&s_theirs, false);
                atomic_store(&s_unkept, false);
                atomic_store(&s_held, false);
                atomic_store(&s_asks, true);
                S->started = true;
                s_wait = WATCH_WAIT;               // (nobody else uses it: the request asks in its own way)
                if (xTaskCreateWithCaps(test_ask, "sonostestask", 10240, NULL, 4, NULL, MALLOC_CAP_SPIRAM) != pdPASS) { S->started = false; S->asked_over = true; halt("low memory", false); }
                int64_t over_at = 0;
                while (!*S->stop && !(proven() && S->asked_over)) {
                    watch_once();
                    if (S->asked_over && !over_at) over_at = now_ms();
                    if (over_at && !proven() && now_ms() - over_at > 70000) break;   // rooms that join late have that long
                    vTaskDelay(pdMS_TO_TICKS(50));
                }
                s_wait = 2000;
                if (!*S->stop) { atomic_store(&s_held, true); music_test_drop(); }
                newer();
                if (S->person) { groups(); quiet(); unmute(); S->stopped_ms = now_ms(); }   // the person's turn, before the request has let go
                for (int64_t by = now_ms() + 30000; !S->asked_over && now_ms() < by;) {
                    vTaskDelay(pdMS_TO_TICKS(300));
                    newer();
                    if (S->person && !S->asked_over) { groups(); quiet(); unmute(); }
                }
                atomic_store(&s_asks, false);
                atomic_store(&s_held, false);
                music_test_over("");
            }
        }
    }
    put_back(begun);
over:
    atomic_store(&s_hide, false);
    while (S->started && !S->asked_over) vTaskDelay(pdMS_TO_TICKS(200));
    heap_caps_free(S);
    S = NULL;
    atomic_store(&s_on, false);
    vTaskDeleteWithCaps(NULL);
}
static bool start(void *arg)
{
    return xTaskCreateWithCaps(test_run, "sonostest", 12288, arg, 4, NULL, MALLOC_CAP_SPIRAM) == pdPASS;
}
static void value(const char *msg, const char *key, char *out, size_t n)
{
    size_t l = strlen(key);
    out[0] = 0;
    for (const char *p = msg; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
        if (!strncmp(p, key, l) && p[l] == '=') { snprintf(out, n, "%.*s", (int)strcspn(p + l + 1, "\r\n"), p + l + 1); return; }
}
bool sonos_test_begin(const char *msg, char *why, size_t n)
{
    char v[12];
    const char *no = not_now();
    if (!no && atomic_exchange(&s_on, true)) no = "one is running";
    else if (!no) {
        S = heap_caps_calloc(1, sizeof(*S), MALLOC_CAP_SPIRAM);
        if (!S) no = "low memory";
        else if (!access(ST_FILE, F_OK) || !access(ST_FILE ".new", F_OK)) no = "the last one isn't put back yet";
        else {
            value(msg, "id", S->id, sizeof(S->id));
            value(msg, "rooms", S->rooms, sizeof(S->rooms));
            value(msg, "names", S->names, sizeof(S->names));
            value(msg, "first", S->first, sizeof(S->first));
            value(msg, "said", S->said, sizeof(S->said));
            value(msg, "query", S->query, sizeof(S->query));
            value(msg, "lead", S->lead, sizeof(S->lead));
            value(msg, "head", v, sizeof(v));
            S->head = *v ? atoi(v) : -1;
            value(msg, "late", v, sizeof(v));
            S->late = atoi(v);
            value(msg, "probe", v, sizeof(v));
            S->probe = atoi(v);
            value(msg, "only", v, sizeof(v));
            S->only = atoi(v);
            if (!*S->id || strspn(S->id, "0123456789abcdefghijklmnopqrstuvwxyz-") != strlen(S->id) || !*S->rooms || !*S->names || !*S->query || S->head > 5000) no = "the message isn't whole";
            if (!no && sd_first_of(S->names)) no = "a room there starts by itself, and the test doesn't know that way yet";
            s_head = S->head;
            s_late = S->late;
            snprintf(s_lead_want, sizeof(s_lead_want), "%s", S->lead);
            if (!no) S->nz = sd_zones(S->z, SP_MAX_ZONES, S->pick, sizeof(S->pick));
            music_test_mark();                     // whatever is asked for from here on is somebody's
            atomic_store(&s_hide, true);
            if (!no && !start(NULL)) no = "low memory";
        }
        if (no) { heap_caps_free(S); S = NULL; atomic_store(&s_hide, false); atomic_store(&s_on, false); }
    }
    if (no) use_log("sonos test: not run: %s", no);
    snprintf(why, n, "%s", no ? no : "");
    return !no;
}
void sonos_test_boot(void)
{
    if (!storage_ready()) return;
    bool none = access(ST_FILE, F_OK) && access(ST_FILE ".new", F_OK);
    if ((none && access(LEFT_FILE, F_OK)) || atomic_exchange(&s_on, true)) return;
    S = heap_caps_calloc(1, sizeof(*S), MALLOC_CAP_SPIRAM);
    if (S && none) {
        if (start((void *)2)) return;
    } else if (S && card_load()) {
        atomic_store(&s_hide, true);
        S->mac_has = true;
        S->back_ms = esp_timer_get_time() / 1000;
        S->person = true;                          // whoever restarted it may be there: the rooms can be heard again first
        S->probe_said = -1;
        S->head = -1;
        use_log("sonos test: one was cut off (%c): put back first", S->phase);
        if (start((void *)1)) return;
    } else if (S) { use_log("sonos test: what was saved can't be read: left to the Mac, kept as it is"); remove(ST_FILE ".bad"); if (rename(ST_FILE, ST_FILE ".bad")) rename(ST_FILE ".new", ST_FILE ".bad"); card_drop(); }   // cut off while it was first written: nothing was muted yet
    heap_caps_free(S);
    S = NULL;
    atomic_store(&s_hide, false);
    atomic_store(&s_on, false);
}
