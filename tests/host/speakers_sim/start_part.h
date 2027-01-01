// What music.c's whole way from "the call is over" to "it plays" needs around it (test_start_sure.py): one made-up clock for the
// task that asks and for Music's worker, a made-up Sonos search, no Recent, no Mac. Goes with both the firmware as it was and as it is
#include <stdarg.h>
enum { J_STATE, J_RECENTS, J_VOICE, J_ACT };
typedef struct { int k; unsigned asked; } job_t;
typedef int BaseType_t;
#define pdPASS 1
#define TaskHandle_t intptr_t
extern int sim_task;                       // who asks: 1, or the silent test's own (test_part.h)
#define xTaskGetCurrentTaskHandle() ((intptr_t)sim_task)
#define ON_WORKER s_in_worker
#define MBUF (32 * 1024)
static int s_q = 1;
static char s_play_room[40], s_play_group[256], s_play_why[48];
static volatile int s_play_res;
static volatile bool s_play_again;
static int s_last_status;
typedef int (*told_t)(const char *lead, char *uri, char *title);   // what that speaker says it was told to play
static told_t s_told;
static bool sim_told(const char *lead, char *uri, size_t un, char *meta, size_t mn)
{
    char u[200] = "", t[100] = "";
    if (!s_told || !s_told(lead, u, t)) return false;
    snprintf(uri, un, "%s", u);
    snprintf(meta, mn, "<DIDL-Lite><item><dc:title>%s</dc:title></item></DIDL-Lite>", t);
    return true;
}
// The question that stays open, on the made-up clock: held says since when, and hears if it is answered by now (1), not yet (0), or can't be asked (-1)
void sim_wait(int ms);
int64_t sim_now(void);
#undef sd_hold_ask
#undef sd_hold_wait
#undef sd_hold_drop
typedef int (*held_t)(const char *lead, int i, int since_ms);
static held_t s_held;
static struct { char lead[40]; int64_t at; } s_holds[SD_HOLDS];
static int s_held_n;
static void sim_hold_drop(int i) { s_holds[i].at = 0; }
static bool sim_hold_ask(int i, const char *l)
{
    s_holds[i].at = sim_now();
    snprintf(s_holds[i].lead, sizeof(s_holds[i].lead), "%s", l);
    s_held_n++;
    return true;
}
static int sim_hold_wait(int ms)
{
    for (int64_t end = sim_now() + ms;;) {
        int open = 0;
        for (int i = 0; i < SD_HOLDS; i++) {
            if (!s_holds[i].at) continue;
            int r = s_held(s_holds[i].lead, i, (int)(s_holds[i].at - 100000));
            if (r > 0) { for (int k = 0; k < SD_HOLDS; k++) s_holds[k].at = 0; return 1; }
            if (r < 0) s_holds[i].at = 0;
            else open++;
        }
        if (!open) return -1;
        if (sim_now() >= end) return 0;
        sim_wait(20);
    }
}
int holds(void) { return s_held_n; }
int left_open(void) { return (s_holds[0].at != 0) + (s_holds[1].at != 0); }
void hears(held_t f) { s_held = f; }
static int64_t s_mutes[8];                 // the silent test's own open questions about a mute (sd_mute_ask): held() with i from 2
static char s_mute_ip[8][16];
int s_mutes_n;
int sim_mute_ask(const char *ip)
{
    int k = s_mutes_n++ % 8;
    s_mutes[k] = sim_now();
    snprintf(s_mute_ip[k], 16, "%s", ip);
    return k;
}
void sim_mute_drop(int k) { (void)k; }
int sim_mute_said(int k) { int r = s_held(s_mute_ip[k], 2 + k, (int)(s_mutes[k] - 100000)); return !r ? -2 : r < 0 ? -1 : r - 1; }   // 1: not muted, 2: muted
#define sd_hold_ask sim_hold_ask
#define sd_hold_wait sim_hold_wait
#define sd_hold_drop sim_hold_drop
#define sd_enqueued_at sim_told          // (the real one listens for the speaker's own word: test_recents_no_mac.py)
typedef int (*cloud_t)(int kind, const char *group);   // 0: the search; its ms, or minus them when nothing comes. 1: the order; ms * 4 + 0 taken, 1 no answer, 2 couldn't, 3 not sent
static cloud_t s_cloud;
void sim_wait(int ms);
int64_t sim_now(void);
static void voice_job(char *buf);
static bool s_job, s_done, s_in_worker;
static int64_t s_step_at;
static int s_searches, s_orders;
static unsigned s_said;                    // the title that Sonos says it started
static bool s_mute_sonos;                  // it doesn't say
unsigned sonos_find_title(void) { return s_said; }
void sonos_says(bool on) { s_mute_sonos = !on; }
static void (*s_wish_turn)(void);          // music_later_tick and J_WISH: is what was asked for still what plays?
static void worker_turn(void)              // what the worker does when nobody asks it anything
{
#ifdef JOINS
    if (s_in_worker) return;
    s_in_worker = true;
    if (s_wish_turn) s_wish_turn();
    if (s_step_at && sim_now() >= s_step_at) { int ms = sd_join_step(); s_step_at = ms < 0 ? 0 : sim_now() + ms; }
#ifdef FIRST_ROOM
    else if (!s_step_at) sd_first_back();
#endif
    s_in_worker = false;
#endif
}
void sonos_test_sim_tick(void);            // the silent test's watching task goes on beside both
#define beside() sonos_test_sim_tick()
static void pass(int ms)                   // time goes by for the asking task: the worker goes on beside it
{
    beside();
    if (s_in_worker) { sim_wait(ms); return; }
    for (int64_t end = sim_now() + ms; sim_now() < end;) {
        int64_t was = sim_now();
        worker_turn();
        if (sim_now() == was) sim_wait(end - was < 50 ? (int)(end - was) : 50);
        beside();
    }
}
static int sim_take(int s, uint32_t ms)
{
    static char buf[32 * 1024];
    if (s != 2) return 1;
    if (!ms) { s_done = false; return 0; }
    int64_t t0 = sim_now();
    if (s_job) { s_job = false; s_in_worker = true; voice_job(buf); s_in_worker = false; s_step_at = 1; }
    return s_done && sim_now() - t0 <= (int64_t)ms;
}
static int sim_give(int s) { if (s == 2) s_done = true; return 1; }
static int sim_queue(void) { s_job = true; return 1; }
#define xSemaphoreTake(s, ms) sim_take(s, ms)
#define xSemaphoreGive(s) sim_give(s)
#define xQueueSendToFront(q, j, t) ((void)(j), sim_queue())
#define uxQueueMessagesWaiting(q) 0
#define vTaskDelay(ms) pass(ms)
static int s_makes;                        // pdPASS while a test runs the tap's own task itself
#define xTaskCreateWithCaps(...) s_makes
#define vTaskDeleteWithCaps(x) ((void)0)
#define uxTaskGetStackHighWaterMark(x) 3000
static bool post_job(int k, const char *a, const char *v) { (void)k; (void)a; (void)v; return true; }
static bool parse_summary(const char *b) { (void)b; return false; }
static int request_to(const char *p, int m, char *b, int c, int t, bool f) { (void)p; (void)m; (void)b; (void)c; (void)t; (void)f; return -1; }
static void url_encode(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s); }
static void ui_status_music(const char *t, bool r, void (*f)(void)) { (void)t; (void)r; (void)f; }
static bool s_waits; static char s_wait_room[FIND_ROOM_MAX];
void sonos_find_early(const char *g) { (void)g; }
void sonos_find_later(const char *r, const char *q) { (void)q; s_waits = true; snprintf(s_wait_room, sizeof(s_wait_room), "%s", r); }
bool sonos_find_later_drop(void) { bool w = s_waits; s_waits = false; return w; }
int sim_order_opening;
bool music_test_leaves(void);
static find_t find_it(const char *q, const char *g, int wait_ms, bool (*ok)(void))
{
    if (live_busy() || !*g) return FIND_IN_CALL;
    int64_t end = sim_now() + wait_ms;
    s_searches++;
    s_said = 0;
    int r = s_cloud(0, g);
    if (r < 0) { pass(-r < wait_ms ? -r : wait_ms); return FIND_FAILED; }
    pass(r);
    if (end - sim_now() < 3000) return FIND_FAILED;
    if (ok && !ok()) return FIND_DROPPED;
    if (end - sim_now() < 3000) return FIND_FAILED;
    if (sim_order_opening) pass(sim_order_opening);   // the connection is made anew
    if (!music_test_leaves()) return FIND_DROPPED;
    r = s_cloud(1, g);
    int how = r & 3;
    pass((r >> 2) < end - sim_now() ? r >> 2 : (int)(end - sim_now()));
    if (how != 3) s_orders++;
    if (how == 0 && !s_mute_sonos) s_said = sf_name(q, strlen(q));   // (a list that is called as it was asked for)
    return how == 0 ? FIND_STARTED : how == 1 ? FIND_UNSURE : how == 2 ?
#ifdef JOINS
        FIND_DIDNT
#else
        FIND_NOT_FOUND
#endif
        : FIND_FAILED;
}
find_t sonos_find(const char *q, const char *g, int ms) { return find_it(q, g, ms, NULL); }
find_t sonos_find_if(const char *q, const char *g, int ms, bool (*ok)(void)) { return find_it(q, g, ms, ok); }
