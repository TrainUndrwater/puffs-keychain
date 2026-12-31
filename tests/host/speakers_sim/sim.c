// The made-up speakers' side: every request goes to the test (sim_on), which answers as a household would
#include "shim.h"
#include <stdarg.h>
typedef int (*ask_t)(const char *url, const char *action, const char *body, char *out, int cap);   // bytes; -1: no answer, -2: refused
static ask_t s_on_ask;
int sim_late = 30;  // how long this answer takes, set by the test as it answers; longer than the question waits: done, and not heard
int sim_port = 1;   // where the speaker that sends events is
int sim_task = 1;
static int64_t s_ms = 100000;
static bool s_call;
static char s_log[8192];
void sim_on(ask_t f) { s_on_ask = f; }
void sim_call(bool on) { s_call = on; }
void sim_wait(int ms) { s_ms += ms; }
int64_t sim_now(void) { return s_ms; }
const char *sim_log(void) { return s_log; }
int64_t esp_timer_get_time(void) { return s_ms * 1000; }
void vTaskDelay(uint32_t ms) { s_ms += ms; }
bool storage_ready(void) { return false; }
bool live_busy(void) { return s_call; }
static bool s_link;
void sim_connecting(bool on) { s_link = on; }
live_state_t live_state(void) { return s_link ? LIVE_CONNECTING : s_call ? LIVE_LISTENING : LIVE_OFF; }
void use_log(const char *f, ...)
{
    size_t k = strlen(s_log);
    va_list a;
    va_start(a, f);
    vsnprintf(s_log + k, sizeof(s_log) - k, f, a);
    va_end(a);
    strncat(s_log, "\n", sizeof(s_log) - strlen(s_log) - 1);
}
struct client { char url[256], action[96], out[40000]; int n, at, status, timeout; };
static struct client s_c;
static char s_body[8192];
static int s_bn;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    snprintf(s_c.url, sizeof(s_c.url), "%s", c->url);
    s_c.timeout = c->timeout_ms;
    return &s_c;
}
int esp_http_client_set_url(esp_http_client_handle_t c, const char *u) { snprintf(c->url, sizeof(c->url), "%s", u); return 0; }
int esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int ms) { c->timeout = ms; return 0; }
int esp_http_client_set_method(esp_http_client_handle_t c, int m) { (void)c; (void)m; return 0; }
int esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v)
{
    const char *h = !strcmp(k, "SOAPACTION") ? strchr(v, '#') : NULL;
    if (h) { snprintf(c->action, sizeof(c->action), "%s", h + 1); c->action[strcspn(c->action, "\"")] = 0; }
    return 0;
}
__attribute__((weak)) void sonos_test_sim_tick(void) {}
static void answer_in(esp_http_client_handle_t c, int ms)   // the time an answer takes; the silent test's watching goes on beside it
{
    static struct client keep;
    static bool in;
    static int64_t ahead, at;              // the watching's round took longer than this answer: time that is over already
    if (in) { s_ms += ms; return; }
    ahead = ahead > s_ms - at ? ahead - (s_ms - at) : 0;
    int64_t end = s_ms - ahead + ms;
    in = true;
    keep = *c;
    while (s_ms < end) {
        int64_t was = s_ms;
        sonos_test_sim_tick();
        if (s_ms == was) s_ms += end - was < 50 ? end - was : 50;
    }
    ahead = s_ms - end;
    at = s_ms;
    *c = keep;
    in = false;
}
int sim_opening;                           // ms a connection takes before the question itself goes out
int esp_http_client_open(esp_http_client_handle_t c, int len) { (void)len; s_bn = 0; if (sim_opening && sim_task == 3) answer_in(c, sim_opening); s_bn = 0; return 0; }
int esp_http_client_write(esp_http_client_handle_t c, const char *b, int n)
{
    (void)c;
    if (s_bn + n >= (int)sizeof(s_body)) return -1;
    memcpy(s_body + s_bn, b, n);
    s_body[s_bn += n] = 0;
    return n;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c)
{
    int r = s_on_ask(c->url, c->action, s_body, c->out, sizeof(c->out));
    c->at = 0;
    c->n = r > 0 ? r : 0;
    c->status = r >= 0 ? 200 : 500;
    if (r == -1 || sim_late > c->timeout) { answer_in(c, c->timeout); return -1; }
    if (r == -2) c->n = snprintf(c->out, sizeof(c->out), "<s:Fault><errorCode>701</errorCode></s:Fault>");
    answer_in(c, sim_late);
    return c->n;
}
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->status; }
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n)
{
    int k = c->n - c->at < n ? c->n - c->at : n;
    memcpy(b, c->out + c->at, k);
    c->at += k;
    return k;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { (void)c; return true; }
int esp_http_client_get_errno(esp_http_client_handle_t c) { (void)c; return 110; }
int esp_http_client_close(esp_http_client_handle_t c) { (void)c; return 0; }
int esp_http_client_cleanup(esp_http_client_handle_t c) { (void)c; return 0; }
// the silent test (sonos_test.c), where it isn't built in
#include "sonos_test.h"
#define WEAK __attribute__((weak))
WEAK bool sonos_test_on(void) { return false; }
WEAK bool sonos_test_asks(void) { return false; }
WEAK int sonos_test_head(int normal) { return normal; }
WEAK bool sonos_test_late(void) { return false; }
WEAK bool sonos_test_going(const char *group) { (void)group; return true; }
WEAK const char *sonos_test_lead(void) { return ""; }
WEAK void sonos_test_lifted(void) {}
WEAK bool sonos_test_held(void) { return false; }
WEAK bool music_test_held(void) { return false; }
WEAK bool music_test_mine(void) { return false; }
WEAK bool music_test_job(void) { return false; }
WEAK bool music_test_leaves(void) { return true; }
WEAK bool sonos_test_leaves(char what, const char *ip) { (void)what; (void)ip; return true; }
WEAK void sonos_test_asked(const char *ip, const char *action, int64_t at, int status, void *http) { (void)ip; (void)action; (void)at; (void)status; (void)http; }
WEAK bool sonos_test_own(const char *ip, const char *args) { (void)ip; (void)args; return true; }
WEAK bool music_test_other(void) { return false; }
WEAK void sonos_test_person(void) {}
WEAK bool sonos_test_may(const char *ip, bool plays, const char *lead, const char *head) { (void)ip; (void)plays; (void)lead; (void)head; return true; }
WEAK bool sonos_test_told(const char *ip, const char *action, const char *args) { (void)ip; (void)action; (void)args; return true; }
