// What sonos_test.c needs around it (test_silent.py): its tasks run where they are made, the watching goes on beside (start_part.h),
// the card is a folder, the Mac is the test's own code. Only for that file
#pragma once
#include "shim.h"
#include <time.h>
#include <unistd.h>
typedef int (*post_t)(const char *body, char *out, int cap, int ms);
static post_t s_post;
static long s_clock;                       // the time of day as the sim's clock is 0
static bool s_card = true, s_live, s_wifi = true;
static int64_t s_touch;
int64_t sim_now(void);
void on(int ms);
#define ST_NOW ((time_t)(s_clock + sim_now() / 1000))
#define pdPASS 1
int sim_mute_ask(const char *ip);
int sim_mute_said(int k);
#define sd_mute_ask sim_mute_ask
#define sd_mute_said sim_mute_said
void sim_mute_drop(int k);
#define sd_mute_drop sim_mute_drop
#define sync_rssi() (-70)
#define sync_ap() 'A'
extern int sim_task;
static int run_task(void (*f)(void *), void *arg, int as) { int was = sim_task; sim_task = as; f(arg); sim_task = was; return 1; }
#define xTaskCreateWithCaps(f, name, stack, arg, ...) run_task(f, arg, !strcmp(name, "sonostestask") ? 3 : 2)
// what the speaker was told to play: asked as any other question of the made-up home
#define sd_enqueued_of enqueued_sim
static bool enqueued_sim(const char *ip, char *tx, size_t tn, char *rx, size_t rn, int ms, char *uri, size_t un, char *meta, size_t mn)
{
    (void)tx; (void)tn;
    char url[80];
    snprintf(url, sizeof(url), "http://%s:1400/x", ip);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = ms };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    esp_http_client_set_header(h, "SOAPACTION", "\"x#Enqueued\"");
    esp_http_client_open(h, 0);
    esp_http_client_write(h, "", 0);
    int k = 0, got = 0;
    if (esp_http_client_fetch_headers(h) >= 0 && esp_http_client_get_status_code(h) == 200) while (got < (int)rn - 1 && (k = esp_http_client_read(h, rx + got, (int)rn - 1 - got)) > 0) got += k;
    rx[got] = 0;
    snprintf(uri, un, "x-rincon-cpcontainer:1");
    snprintf(meta, mn, "%s", rx);
    return strstr(rx, "dc:title") != NULL;
}
#define vTaskDeleteWithCaps(x) ((void)0)
// a person's own request while the test is there. It says so at once; its way through begins when the test's own request has let go,
// at the earliest after `wait` ms: both ends of what two tasks side by side can come to
void other(void);
void sim_call(bool on);
int asks_for(const char *room, const char *query);
int in_talk(const char *room, const char *query, char *text, int n);
int press(const char *room);
static char s_req[2][64];
static int s_req_kind, s_req_res = -1;             // 1: a request; 2: one made in a talk; 3: louder, on Puffs
static int64_t s_req_at;
static char s_req_text[600];
void request(int kind, const char *room, const char *query, int wait)
{
    if (kind != 3) other();
    s_req_kind = kind;
    snprintf(s_req[0], 64, "%s", room);
    snprintf(s_req[1], 64, "%s", query);
    s_req_at = sim_now() + wait;
}
int request_result(void) { return s_req_res; }
const char *request_text(void) { return s_req_text; }
static void on_test(int ms)
{
    on(ms);
    if (!s_req_kind || sim_task == 3 || sim_now() < s_req_at) return;
    int kind = s_req_kind, was_task = sim_task;
    s_req_kind = 0;
    sim_task = 1;
    if (kind == 1) s_req_res = asks_for(s_req[0], s_req[1]);
    else if (kind == 2) { bool was = s_live; s_live = true; sim_call(true); s_req_res = in_talk(s_req[0], s_req[1], s_req_text, sizeof(s_req_text)); s_live = was; sim_call(was); }
    else s_req_res = press(s_req[0]);
    sim_task = was_task;
}
void rest(int ms) { for (; ms > 0; ms -= 500) on_test(ms < 500 ? ms : 500); }
#define vTaskDelay(ms) on_test(ms)
#define heap_caps_calloc(n, s, c) calloc(n, s)
#define storage_ready() s_card
#define live_busy() s_live
static inline bool sync_connected(void) { return s_wifi; }
static inline bool wallclock_valid(void) { return s_clock > 0; }
int64_t owner_last_ms(const char **what) { if (what) *what = "touch"; return s_touch; }
static inline int watch_post(const char *p, const char *b, char *out, int cap, int ms) { (void)p; return s_post(b, out, cap, ms); }
static inline void storage_append(const char *name, const char *t) { FILE *f = fopen(name, "a"); if (f) { fputs(t, f); fclose(f); } }
void silent_set(post_t f, long clock, bool card, bool live, int64_t touch) { s_post = f; s_clock = clock; s_card = card; s_live = live; s_touch = touch; }
void silent_live(bool on) { s_live = on; sim_call(on); }
void silent_touch(void) { s_touch = sim_now(); }
