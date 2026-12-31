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
static void worker_turn(void)              // what the worker does when nobody asks it anything
{
#ifdef JOINS
    if (s_in_worker) return;
    s_in_worker = true;
    if (s_step_at && sim_now() >= s_step_at) { int ms = sd_join_step(); s_step_at = ms < 0 ? 0 : sim_now() + ms; }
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
#define xTaskCreateWithCaps(...) 0
#define vTaskDeleteWithCaps(x) ((void)0)
#define uxTaskGetStackHighWaterMark(x) 3000
static bool post_job(int k, const char *a, const char *v) { (void)k; (void)a; (void)v; return true; }
static bool parse_summary(const char *b) { (void)b; return false; }
static int request_to(const char *p, int m, char *b, int c, int t, bool f) { (void)p; (void)m; (void)b; (void)c; (void)t; (void)f; return -1; }
static void url_encode(char *d, size_t n, const char *s) { snprintf(d, n, "%s", s); }
static void ui_status_music(const char *t, bool r, void (*f)(void)) { (void)t; (void)r; (void)f; }
static bool s_waits; static char s_wait_room[FIND_ROOM_MAX];
void sonos_find_later(const char *r, const char *q) { (void)q; s_waits = true; snprintf(s_wait_room, sizeof(s_wait_room), "%s", r); }
bool sonos_find_later_drop(void) { bool w = s_waits; s_waits = false; return w; }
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
