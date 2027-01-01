// The made-up world around sonos_find.c: a clock, flash, and servers that answer from a script
#include "month_logic.h"
#include "shim.h"
#include <stdarg.h>
#include <stdio.h>

static int64_t s_ms = 1000;
static size_t s_free = 1 << 20, s_piece = 1 << 20;   // the largest single block
static int s_blocks, s_flash_fail, s_no_key, s_main_stuck, s_clients;
static char s_log[8000];
static char s_keep[4000];
static int s_has_keep;
static uint8_t s_on, s_told;

// one answer: how long until its headers, its body in pieces, and what goes wrong
typedef struct { char url[80]; int status, wait, piece_ms, piece, drop; char *body; int n; } step_t;   // drop: 1 can't connect, 2 the sending breaks, 3 cut half way, 4 can't connect the first time
static step_t s_step[16];
static int s_steps, s_at;
typedef struct { char url[200]; char *body; int n; } seen_t;
static seen_t s_seen[16];
static int s_nseen;
struct client { char url[200]; int timeout, o; step_t *st; };

void sim_step(const char *url, int status, const char *body, int n, int wait, int piece, int piece_ms, int drop)
{
    step_t *s = &s_step[s_steps++];
    snprintf(s->url, sizeof(s->url), "%s", url);
    s->status = status; s->wait = wait; s->piece = piece; s->piece_ms = piece_ms; s->drop = drop; s->n = n;
    s->body = malloc((size_t)n + 1);
    memcpy(s->body, body, (size_t)n);
}
void sim_flash(int has, const char *keep, int on, int told) { s_has_keep = has; snprintf(s_keep, sizeof(s_keep), "%s", keep); s_on = (uint8_t)on; s_told = (uint8_t)told; }
void sim_set(int free_kb, int flash_fail, int no_key, int main_stuck) { s_free = (size_t)free_kb * 1024; s_flash_fail = flash_fail; s_no_key = no_key; s_main_stuck = main_stuck; }
void sim_pass(int ms) { s_ms += ms; }
int64_t sim_now(void) { return s_ms; }
const char *sim_keep(void) { return s_keep; }
const char *sim_log(void) { return s_log; }
int sim_left(void) { return s_steps - s_at; }
int sim_blocks(void) { return s_blocks + s_clients; }
int sim_nseen(void) { return s_nseen; }
const char *sim_url(int i) { return s_seen[i].url; }
const char *sim_body(int i) { return s_seen[i].body ? s_seen[i].body : ""; }

const char *esp_err_to_name(int e) { return e ? "ERR" : "OK"; }
int64_t esp_timer_get_time(void) { return s_ms * 1000; }
void *heap_caps_malloc(size_t n, int c) { (void)c; if (n > s_piece) return NULL; s_blocks++; return malloc(n); }
void *heap_caps_calloc(size_t a, size_t b, int c) { (void)c; s_blocks++; return calloc(a, b); }
void heap_caps_free(void *p) { if (p) s_blocks--; free(p); }
size_t heap_caps_get_free_size(int c) { (void)c; return s_free; }
size_t heap_caps_get_minimum_free_size(int c) { (void)c; return s_free; }
void sim_piece(int kb) { s_piece = (size_t)kb * 1024; }
size_t heap_caps_get_largest_free_block(int c) { (void)c; return s_piece < s_free ? s_piece : s_free; }
unsigned uxTaskGetStackHighWaterMark(void *h) { (void)h; return 3000; }

struct sem { int n; bool mutex; };
SemaphoreHandle_t xSemaphoreCreateMutex(void) { SemaphoreHandle_t s = calloc(1, sizeof(*s)); s->n = 1; s->mutex = true; return s; }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return calloc(1, sizeof(struct sem)); }
void sonos_find_tick(void);
int xSemaphoreTake(SemaphoreHandle_t s, uint32_t ms)
{
    for (uint32_t t = 0; !s->n && t < ms; t += 20) {     // the main task goes round while this one waits
        if (s->mutex) { fprintf(stderr, "deadlock\n"); abort(); }
        s_ms += 20;
        if (!s_main_stuck) sonos_find_tick();
    }
    if (!s->n) return 0;
    s->n--;
    return 1;
}
int xSemaphoreGive(SemaphoreHandle_t s) { s->n = 1; return 1; }
int xTaskCreateWithCaps(void (*f)(void *), const char *n, int st, void *a, int p, void *h, int c)
{
    (void)n; (void)st; (void)p; (void)h; (void)c;
    f(a);
    return pdPASS;
}
void vTaskDeleteWithCaps(void *h) { (void)h; }
void vTaskDelay(int ms) { s_ms += ms; }

int nvs_open(const char *ns, int m, nvs_handle_t *h) { (void)ns; *h = 1; return m == NVS_READWRITE && s_flash_fail ? ESP_FAIL : ESP_OK; }
static uint8_t s_early_off;               // "earlyoff": kept like the others
int nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { if (!strcmp(k, "earlyoff")) { *v = s_early_off; return ESP_OK; } (void)h; if (!strcmp(k, "on") && s_on > 1) return ESP_FAIL; *v = !strcmp(k, "on") ? s_on : s_told; return ESP_OK; }   // 2: never set
int nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { if (!strcmp(k, "earlyoff")) { s_early_off = v; return ESP_OK; } (void)h; if (!strcmp(k, "on")) s_on = v; else s_told = v; return ESP_OK; }
int nvs_get_str(nvs_handle_t h, const char *k, char *v, size_t *n)
{
    (void)h; (void)k;
    if (!s_has_keep || strlen(s_keep) + 1 > *n) return ESP_FAIL;
    strcpy(v, s_keep);
    return ESP_OK;
}
int nvs_set_str(nvs_handle_t h, const char *k, const char *v) { (void)h; (void)k; snprintf(s_keep, sizeof(s_keep), "%s", v); s_has_keep = 1; return ESP_OK; }
int nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }

static struct client *client(const char *url, int timeout)
{
    struct client *c = calloc(1, sizeof(*c));
    snprintf(c->url, sizeof(c->url), "%s", url);
    c->timeout = timeout;
    s_clients++;
    return c;
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *f) { return client(f->url, f->timeout_ms); }
static int s_full;
esp_http_client_handle_t live_openai_post(const char *u, const char *k, int ms) { return s_full || strcmp(k, "KEY") ? NULL : client(u, ms); }
void sim_full(int on) { s_full = on; }                 // the month's limit (live.c: no client then)
static int s_asks, s_usd;
void month_asked(bool sent, int status, const char *json, int n, int in, int out)   // as month_count.c
{
    if (!sent || status >= 300) return;
    const int usd = status == 200 && n > 0 ? mo_usage(json, (size_t)n) : -1;
    s_asks++;
    s_usd += usd < 0 ? mo_ask_guess(in, out) : usd;
}
int sim_asks(void) { return s_asks; }
int sim_usd(void) { return s_usd; }
static bool spend(struct client *c, int ms) { s_ms += ms < c->timeout ? ms : c->timeout; return ms <= c->timeout; }   // false: its time ran out
int esp_http_client_open(esp_http_client_handle_t c, int len)
{
    (void)len;
    if (s_at >= s_steps || !strstr(c->url, s_step[s_at].url)) { fprintf(stderr, "not in the script: %s\n", c->url); abort(); }
    c->st = &s_step[s_at];
    c->o = 0;
    if (c->st->drop == 4) { c->st->drop = 0; return ESP_FAIL; }
    static int tries;
    if (c->st->drop == 1) {
        spend(c, c->st->wait);
        if (++tries == 2) { tries = 0; s_at++; }
        return ESP_FAIL;
    }
    s_at++;
    snprintf(s_seen[s_nseen].url, sizeof(s_seen[0].url), "%s", c->url);
    s_nseen++;
    return ESP_OK;
}
int esp_http_client_write(esp_http_client_handle_t c, const char *b, int n)
{
    if (c->st->drop == 2) return -1;
    if (n > 1000) n = 1000;            // in pieces, as TLS takes it
    seen_t *s = &s_seen[s_nseen - 1];
    s->body = realloc(s->body, (size_t)(s->n + n + 1));
    memcpy(s->body + s->n, b, (size_t)n);
    s->body[s->n += n] = 0;
    return n;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return spend(c, c->st->wait) ? 0 : -1; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->st->status; }
static void (*s_hook)(void);
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n)
{
    int end = c->st->drop == 3 ? c->st->n / 2 : c->st->n, k = end - c->o;
    if (k > c->st->piece) k = c->st->piece;
    if (k > n) k = n;
    if (k <= 0) return 0;
    if (!spend(c, c->st->piece_ms)) return -1;
    if (s_hook) { void (*f)(void) = s_hook; s_hook = NULL; f(); }
    memcpy(b, c->st->body + c->o, (size_t)k);
    c->o += k;
    return k;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return c->o == c->st->n; }
int esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int ms) { c->timeout = ms; return ESP_OK; }
int esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v) { (void)c; (void)k; (void)v; return ESP_OK; }
int esp_http_client_cleanup(esp_http_client_handle_t c) { s_clients--; free(c); return ESP_OK; }

static int s_busy, s_talk;
static int64_t s_call_at;
void sim_reading(void (*f)(void)) { s_hook = f; }      // once, as an answer comes in: what a person does meanwhile
void sim_busy(int on) { s_busy = on; s_call_at = 0; }
void sim_call_in(int ms) { s_call_at = s_ms + ms; }      // a call that starts by itself, whatever Puffs is doing then
void sim_talk(int on) { s_talk = on; }
bool live_busy(void) { return s_busy || (s_call_at && s_ms >= s_call_at); }
bool chore_begin(void) { return !live_busy(); }   // (still for long enough: test_chores.py)
void chore_end(void) {}
bool live_kit_key(char *k, size_t n) { snprintf(k, n, "KEY"); return !s_no_key; }
bool mac_online(void) { return true; }
bool sd_heap_ok(void) { return true; }
bool talk_busy(void) { return s_talk; }
void use_log(const char *f, ...)
{
    va_list a;
    va_start(a, f);
    size_t o = strlen(s_log);
    vsnprintf(s_log + o, sizeof(s_log) - o, f, a);
    va_end(a);
    strncat(s_log, "\n", sizeof(s_log) - strlen(s_log) - 1);
}
const char *sync_bridge_url(void) { return "https://mac"; }
bool sync_connected(void) { return true; }
bool sync_away(void) { return false; }
void sync_http_tls(esp_http_client_config_t *c) { (void)c; }
static struct client *s_sealed;
void sync_http_auth(esp_http_client_handle_t c, int m, const char *u, bool b, sync_seal_t **s) { (void)m; (void)u; (void)b; s_sealed = c; *s = calloc(1, sizeof(**s)); }
int sync_http_read(esp_http_client_handle_t c, sync_seal_t *s, char *b, int n) { (void)s; return esp_http_client_read(c, b, n); }
bool sync_http_complete(sync_seal_t *s) { (void)s; return esp_http_client_is_complete_data_received(s_sealed); }
void sync_http_done(sync_seal_t **s) { free(*s); *s = NULL; }
#ifndef __APPLE__
size_t strlcpy(char *d, const char *s, size_t n) { snprintf(d, n, "%s", s); return strlen(s); }
#endif
// the silent test's last word on an order (music.c): the connection is open, nothing of it is sent
#include "sonos_test.h"
static bool s_may_go = true;
static int s_asked_to_go;
bool music_test_leaves(void) { s_asked_to_go++; return s_may_go; }
void sim_may_go(int on) { s_may_go = on; }
int sim_asked_to_go(void) { return s_asked_to_go; }
