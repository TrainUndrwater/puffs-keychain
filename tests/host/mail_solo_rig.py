"""mailcal.c whole, as the build has it, over a pretend Fastmail: HTTP stops at esp_http_client and goes to Python (test_mail_drafts.py,
test_mail_invites.py). No network, no sign-in, names made up."""
import ctypes as C, json, pathlib, re, subprocess, tempfile, unittest
from test_mailcal import FW, KIT
from test_nest import cjson

STUB = r'''
#pragma once
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 0
#define portMAX_DELAY 1
#define pdTRUE 1
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define CHORE_STILL_MS 20000
#define ESP_OK 0
#define ESP_FAIL -1
#define NVS_READONLY 0
#define NVS_READWRITE 1
typedef int esp_err_t; typedef void *SemaphoreHandle_t; typedef int nvs_handle_t; typedef struct { int free_entries, total_entries; } nvs_stats_t; typedef int sync_seal_t;
typedef enum { HTTP_METHOD_GET, HTTP_METHOD_POST, HTTP_METHOD_PUT, HTTP_METHOD_REPORT, HTTP_METHOD_PROPFIND } esp_http_client_method_t;
typedef enum { HTTP_EVENT_ERROR, HTTP_EVENT_ON_HEADER } esp_http_client_event_id_t;
typedef struct { esp_http_client_event_id_t event_id; char *header_key, *header_value; void *user_data; } esp_http_client_event_t;
typedef struct { const char *url; esp_http_client_method_t method; int timeout_ms, buffer_size, buffer_size_tx; void *crt_bundle_attach; bool disable_auto_redirect;
                 const char *user_agent; esp_err_t (*event_handler)(esp_http_client_event_t *); void *user_data; } esp_http_client_config_t;
typedef struct rig *esp_http_client_handle_t;
typedef enum { GT_SENT, GT_DRAFT, GT_MAILFAIL, GT_MAIL } gt_count_t;
#define RD_TELL_MAX 400
extern int64_t T; extern int ALIVE;
void *heap_caps_calloc(size_t a, size_t b, int c); void heap_caps_free(void *p);
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &ALIVE; }
static inline SemaphoreHandle_t xSemaphoreCreateBinary(void) { return &ALIVE; }
static inline int xSemaphoreTake(SemaphoreHandle_t s, int t) { (void)s; (void)t; return 1; }
static inline void xSemaphoreGive(SemaphoreHandle_t s) { (void)s; }
static inline int64_t esp_timer_get_time(void) { return T * 1000; }
static inline void vTaskDelay(int ms) { T += ms; }
static inline void vTaskDeleteWithCaps(void *t) { (void)t; }
static inline int xTaskCreateWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c) { (void)f; (void)n; (void)s; (void)a; (void)p; (void)h; (void)c; return 0; }
static inline int nvs_open(const char *n, int m, nvs_handle_t *h) { (void)n; (void)m; *h = 1; return 0; }
static inline int nvs_get_i32(int h, const char *k, int32_t *v) { (void)h; (void)k; (void)v; return -1; }
static inline int nvs_set_i32(int h, const char *k, int32_t v) { (void)h; (void)k; (void)v; return 0; }
static inline int nvs_set_str(int h, const char *k, const char *v) { (void)h; (void)k; (void)v; return 0; }
static inline int nvs_erase_key(int h, const char *k) { (void)h; (void)k; return 0; }
static inline int nvs_commit(int h) { (void)h; return 0; }
static inline void nvs_close(int h) { (void)h; }
static inline void nvs_get_stats(void *a, nvs_stats_t *b) { (void)a; (void)b; }
int nvs_get_str(int h, const char *k, char *v, size_t *n);
static inline const char *esp_err_to_name(int e) { (void)e; return "e"; }
static inline uint32_t esp_random(void) { static uint32_t r = 7; return r = r * 1103515245u + 12345u; }
static inline int esp_crt_bundle_attach(void *c) { (void)c; return 0; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c);
void esp_http_client_set_header(esp_http_client_handle_t c, const char *k, const char *v);
int esp_http_client_open(esp_http_client_handle_t c, int n);
int esp_http_client_write(esp_http_client_handle_t c, const char *b, int n);
int esp_http_client_fetch_headers(esp_http_client_handle_t c);
int esp_http_client_get_status_code(esp_http_client_handle_t c);
int esp_http_client_read(esp_http_client_handle_t c, char *b, int n);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c);
void esp_http_client_cleanup(esp_http_client_handle_t c);
int mbedtls_base64_encode(unsigned char *d, size_t n, size_t *o, const unsigned char *s, size_t k);
bool live_busy(void);
unsigned live_your_turn(char *out, size_t n, int64_t *at);
void live_show_draft(const char *t); void live_show_line(const char *t);
void use_log(const char *f, ...);
#define ok_(name) static inline bool name(void) { return true; }
#define no_(name) static inline bool name(void) { return false; }
no_(talk_busy) no_(draw_busy) ok_(wallclock_valid) ok_(nav_still) ok_(mac_online) ok_(sync_connected) no_(sync_away)
static inline bool chore_begin_after(int ms) { (void)ms; return false; }
static inline void chore_end(void) {}
static inline const char *sync_bridge_url(void) { return ""; }
static inline void sync_http_tls(void *c) { (void)c; }
static inline void sync_http_auth(void *c, int m, const char *u, bool b, sync_seal_t **s) { (void)c; (void)m; (void)u; (void)b; (void)s; }
static inline int sync_http_read(void *c, sync_seal_t *s, char *b, int n) { (void)c; (void)s; (void)b; (void)n; return 0; }
static inline bool sync_http_complete(sync_seal_t *s) { (void)s; return false; }
static inline void sync_http_done(sync_seal_t **s) { (void)s; }
static inline cJSON *gallery_list(int n) { (void)n; return NULL; }
static inline bool gallery_file(uint32_t i, bool a, char *p, size_t n) { (void)i; (void)a; (void)p; (void)n; return false; }
static inline void gallery_talk_count(int c) { (void)c; }
static inline int draw_read_chunk(bool b, int n) { (void)b; return n; }
static inline int draw_read_gap_ms(bool b) { (void)b; return 0; }
#include "notice_logic.h"
static inline bool mycal_days(nt_days_t *d) { (void)d; return false; }
static inline int ready_tell(nt_days_t *d, int64_t now, char *o, size_t n) { (void)d; (void)now; (void)o; (void)n; return 0; }
static inline size_t strlcpy_(char *d, const char *s, size_t n) { if (n) snprintf(d, n, "%s", s); return strlen(s); }
#ifdef strlcpy
#undef strlcpy
#endif
#define strlcpy strlcpy_
'''
RIG = r'''
#include "rig.h"
#include "mailcal.h"
#include "mailcal_logic.h"
struct rig { char url[500], head[2000], *body; int method, k, n, status, at; const esp_http_client_config_t *cfg; esp_http_client_config_t c; char *ans; };
int64_t T = 100000; int ALIVE, TALK = 1; static char KITS[4000], SAID[1024]; static unsigned TURN; static int64_t BEGAN;
char LOG[20000], SHOWN[9000], LINE[500]; int OPENS = 1; long HELD;
static int (*ASK)(const char *method, const char *url, const char *head, const char *body);
static char *ANSWER, ETAG[200];
void *heap_caps_calloc(size_t a, size_t b, int c) { (void)c; HELD++; return calloc(a, b); }
void heap_caps_free(void *p) { if (p) HELD--; free(p); }
int nvs_get_str(int h, const char *k, char *v, size_t *n) { (void)h; if (strcmp(k, "kit")) return -1; snprintf(v, *n, "%s", KITS); return 0; }
int mbedtls_base64_encode(unsigned char *d, size_t n, size_t *o, const unsigned char *s, size_t k) { (void)s; (void)k; *o = 1; snprintf((char *)d, n, "x"); return 0; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) { struct rig *r = calloc(1, sizeof(*r)); snprintf(r->url, 500, "%s", c->url); r->method = c->method; r->c = *c; return r; }
void esp_http_client_set_header(esp_http_client_handle_t r, const char *k, const char *v) { snprintf(r->head + strlen(r->head), 2000 - strlen(r->head), "%s: %s\n", k, v); }
int esp_http_client_open(esp_http_client_handle_t r, int n) { if (!OPENS || !r->c.disable_auto_redirect) return -1; r->n = n; r->body = calloc(1, n + 1); return 0; }
int esp_http_client_write(esp_http_client_handle_t r, const char *b, int n) { memcpy(r->body + r->k, b, n); r->k += n; return n; }
int esp_http_client_fetch_headers(esp_http_client_handle_t r)
{
    static const char *const M[] = { "GET", "POST", "PUT", "REPORT", "PROPFIND" };
    T += 300;
    free(ANSWER); ANSWER = NULL; ETAG[0] = 0;
    r->status = ASK(M[r->method], r->url, r->head, r->body);
    r->ans = ANSWER; ANSWER = NULL;
    if (r->status < 0) return -1;
    if (*ETAG && r->c.event_handler) { esp_http_client_event_t e = { HTTP_EVENT_ON_HEADER, "ETag", ETAG, r->c.user_data }; r->c.event_handler(&e); }
    return 0;
}
int esp_http_client_get_status_code(esp_http_client_handle_t r) { return r->status; }
int esp_http_client_read(esp_http_client_handle_t r, char *b, int n)
{
    int left = r->ans ? (int)strlen(r->ans) - r->at : 0;
    if (n > left) n = left;
    if (n > 777) n = 777;
    if (n > 0) memcpy(b, r->ans + r->at, n);
    r->at += n;
    return n;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t r) { return !r->ans || !r->ans[r->at]; }
void esp_http_client_cleanup(esp_http_client_handle_t r) { free(r->ans); free(r->body); free(r); }
bool live_busy(void) { return TALK; }
unsigned live_your_turn(char *o, size_t n, int64_t *at) { snprintf(o, n, "%s", SAID); *at = BEGAN; return TURN; }
void live_show_draft(const char *t) { snprintf(SHOWN, sizeof(SHOWN), "%s", t); }
void live_show_line(const char *t) { snprintf(LINE, sizeof(LINE), "%s", t); }
void use_log(const char *f, ...) { va_list a; va_start(a, f); size_t k = strlen(LOG); vsnprintf(LOG + k, sizeof(LOG) - k, f, a); va_end(a); strncat(LOG, "\n", sizeof(LOG) - strlen(LOG) - 1); }
void rig_reply(const char *body, const char *etag) { ANSWER = strdup(body); snprintf(ETAG, sizeof(ETAG), "%s", etag); }
void rig_start(const char *kit, int (*ask)(const char *, const char *, const char *, const char *))
{ snprintf(KITS, sizeof(KITS), "%s", kit); ASK = ask; LOG[0] = SHOWN[0] = LINE[0] = SAID[0] = 0; OPENS = 1; TURN = 0; BEGAN = 0; HELD = 0; T += 1000; mailcal_init(); mailcal_call_begin(); }
bool rig_look(const char *xml) { extern bool rig_kit_look(const char *); return rig_kit_look(xml); }
void rig_say(const char *w) { T += 3000; snprintf(SAID, sizeof(SAID), "%s", w); TURN++; BEGAN = T; T += 500; }
void rig_more(const char *w) { strncat(SAID, w, sizeof(SAID) - strlen(SAID) - 1); }
const char *rig_do(const char *tool, const char *args) { static char out[MC_TEXT_MAX]; memset(out, 0, sizeof(out)); mailcal_do(tool, args, out, sizeof(out)); return out; }
'''
ASK = C.CFUNCTYPE(C.c_int, C.c_char_p, C.c_char_p, C.c_char_p, C.c_char_p)
_libs = {}


def lib(flags=()):
    if flags in _libs:
        return _libs[flags]
    d = cjson()
    if not d:
        raise unittest.SkipTest("ESP-IDF's cJSON isn't on this computer")
    t = pathlib.Path(tempfile.mkdtemp())
    (t / "rig.h").write_text(STUB)
    src = (FW / "mailcal.c").read_text()
    for h in re.findall(r'#include [<"]([^">]+)[">]', src):
        if h in ("mailcal.h", "mailcal_logic.h", "mycal_logic.h", "notice_logic.h", "live_kit_logic.h", "cJSON.h") or h.startswith("std") or h in ("string.h", "time.h", "sys/stat.h"):
            continue
        (t / h).parent.mkdir(parents=True, exist_ok=True)
        (t / h).write_text('#pragma once\n#include "rig.h"\n')
    (t / "sdkconfig.h").write_text("#define CONFIG_PUFFS_LIVE_VOICE 1\n")
    (t / "mailcal.c").write_text(src + "\nbool rig_kit_look(const char *x) { static mc_look_t w; return mc_cals_look(&s_kit, x, &w); }\n")                  # (away from its folder: the headers above come before the build's)
    (t / "rig.c").write_text(RIG)
    cs = [str(t / "rig.c"), str(t / "mailcal.c"), *(str(FW / f) for f in ("mailcal_logic.c", "mycal_logic.c", "notice_logic.c", "live_kit_logic.c"))]
    subprocess.run(["cc", "-shared", "-fPIC", "-O1", "-g", "-w", "-fsanitize=undefined", "-fno-sanitize-recover=undefined", *flags, f"-I{t}", f"-I{FW}", f"-I{d}", "-o", str(t / "rig.so"), *cs, str(d / "cJSON.c")], check=True)
    l = _libs[flags] = C.CDLL(str(t / "rig.so"))
    l.rig_do.restype = C.c_char_p
    return l


class Rig(unittest.TestCase):
    """One talk. self.server(method, url, head, body) -> (status, body, etag); a status of -1: done there, its answer lost."""
    KIT, FLAGS = KIT, ()

    def setUp(self):
        self.l, self.calls = lib(self.FLAGS), []
        def ask(method, url, head, body):
            try:
                method, url, head, body = (x.decode() for x in (method, url, head, body))
                self.calls.append((method, url, head, body))
                status, text, etag = self.server(method, url, head, body)
                self.l.rig_reply(text.encode(), etag.encode())
                return status
            except Exception as e:   # (ctypes would swallow it)
                self.broke = e
                return -1
        self.broke, self._ask = None, ASK(ask)
        self.l.rig_start(json.dumps(self.KIT).encode(), self._ask)

    def tearDown(self):
        if self.broke:
            raise self.broke
        self.assertEqual(C.c_long.in_dll(self.l, "HELD").value, 0, "memory not given back")

    def say(self, words):
        self.l.rig_say(words.encode())

    def do(self, tool, **args):
        return self.l.rig_do(tool.encode(), json.dumps(args).encode()).decode()

    def text(self, name, n):
        return (C.c_char * n).in_dll(self.l, name).value.decode()
