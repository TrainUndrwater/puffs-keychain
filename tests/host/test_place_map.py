"""One map part for both cards (31 Dec): the real mapbox.c against a made-up Mapbox and a clock of its own, and a talk's place card on
real LVGL. Made-up places, made-up answers, no network."""
import ctypes as C
import json
import os
import pathlib
import re
import struct
import subprocess
import tempfile
import unittest
import zlib

import lvgl_host as H
from test_maps import PNG_C

FW = pathlib.Path(__file__).resolve().parents[2] / "firmware" / "main"
read = lambda n: (FW / n).read_text()  # noqa: E731
TOKEN = "pk." + "Madeup0" * 6 + "." + "Fake1" * 4

STUB = r"""
#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define EXT_RAM_BSS_ATTR
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define heap_caps_calloc(a, b, c) calloc(a, b)
#define heap_caps_malloc(a, c) malloc(a)
#define heap_caps_free free
#define heap_caps_get_free_size(c) ((size_t)1 << 22)
#define heap_caps_get_largest_free_block(c) ((size_t)1 << 22)
typedef int *SemaphoreHandle_t;
extern int g_mu; extern int64_t g_ms, g_now; extern bool g_talk; extern char g_log[8192];
#define portMAX_DELAY 0
#define pdMS_TO_TICKS(x) (x)
#define pdTRUE 1
#define pdPASS 1
#define xSemaphoreCreateMutex() (&g_mu)
static inline int take(void) { if (g_mu++) abort(); return 1; }
#define xSemaphoreTake(m, t) take()
#define xSemaphoreGive(m) ((void)g_mu--)
#define vTaskDeleteWithCaps(x) ((void)0)
#define xTaskCreateWithCaps(f, n, s, a, p, h, c) (f(a), pdPASS)
#define esp_timer_get_time() (g_ms * 1000)
#define time(x) ((time_t)g_now)
#define esp_err_to_name(e) "x"
typedef int esp_err_t;
#define ESP_OK 0
typedef int nvs_handle_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
#define nvs_open(a, b, h) (*(h) = 0, 0)
#define nvs_close(h) ((void)0)
#define nvs_set_str(h, k, v) 0
#define nvs_erase_key(h, k) ((void)0)
#define nvs_commit(h) 0
int nvs_get_str(int h, const char *k, char *v, size_t *n);
typedef struct { const char *url; int timeout_ms, buffer_size, buffer_size_tx; void *crt_bundle_attach; bool disable_auto_redirect; const char *user_agent; } esp_http_client_config_t;
typedef int *esp_http_client_handle_t;
#define esp_crt_bundle_attach NULL
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c);
int esp_http_client_open(void *c, int n);
#define esp_http_client_fetch_headers(c) 0
int esp_http_client_get_status_code(void *c);
int esp_http_client_read(void *c, char *b, int n);
#define esp_http_client_is_complete_data_received(c) true
#define esp_http_client_cleanup(c) ((void)0)
#define HTTP_METHOD_GET 0
typedef int sync_seal_t;
#define sync_http_tls(c) ((void)0)
#define sync_http_auth(c, m, u, b, s) ((void)0)
#define sync_http_read(c, s, b, n) 0
#define sync_http_complete(s) false
#define sync_http_done(s) ((void)0)
#define sync_bridge_url() ""
#define sync_connected() true
#define sync_away() false
#define mac_online() false
#define live_busy() g_talk
#define talk_busy() false
#define nav_sheet_busy() false
#define nav_still() true
#define app_idle_ms() ((int64_t)60000)
#define storage_ready() true
#define CHORE_STILL_MS 20000
#define chore_begin_after(x) true
#define chore_end() ((void)0)
#define mycal_on() false
#define NOW_EVENTS 8
#include "mycal_logic.h"
extern bool g_event;
static inline int mycal_long(now_event_t *e, int n) { memset(e, 0, sizeof(*e)); if (g_event) { e->start = 1800010000; e->end = 1800020000; } return g_event; }
#define now_event(e, n, t) ((n) - 1)
static inline bool mycal_ask(const now_event_t *e, char *o, size_t n) { (void)e; snprintf(o, n, "7 Sample Rd, Rivertown"); return true; }
void use_log(const char *f, ...);
size_t cpy(char *d, const char *s, size_t n);
#undef strlcpy
#define strlcpy cpy
#define STORAGE_ROOT "."
"""
MAIN = r"""
#include "stub.h"
int g_mu; int64_t g_ms, g_now = 1800000000; bool g_talk, g_event; char g_log[8192], g_urls[16384], g_kit[1100];
int g_asks, g_status = 200, g_at, g_talk_at = -1; static char s_body[2048]; static size_t s_len; char g_found[2048];
void use_log(const char *f, ...) { va_list a; va_start(a, f); size_t k = strlen(g_log); vsnprintf(g_log + k, sizeof g_log - k, f, a); va_end(a); }
size_t cpy(char *d, const char *s, size_t n) { snprintf(d, n, "%s", s); return 0; }
int nvs_get_str(int h, const char *k, char *v, size_t *n) { (void)h; (void)k; snprintf(v, *n, "%s", g_kit); return !g_kit[0]; }
static int one;
int *esp_http_client_init(const esp_http_client_config_t *c)
{
    if (g_talk) abort();                                       // never a connection in a talk
    g_asks++; g_at = 0; strcat(g_urls, c->url); strcat(g_urls, "\n");
    if (strstr(c->url, "/static/")) { s_len = 400; memset(s_body, 7, 400); memcpy(s_body, "\x89PNG", 4); }
    else { s_len = strlen(g_found); memcpy(s_body, g_found, s_len); }
    if (g_talk_at == g_asks) g_talk = true;
    return &one;
}
int esp_http_client_open(void *c, int n) { (void)c; (void)n; return g_status ? 0 : 1; }
int esp_http_client_get_status_code(void *c) { (void)c; return g_status; }
int esp_http_client_read(void *c, char *b, int n) { (void)c; int k = (int)s_len - g_at; if (k > n) k = n; memcpy(b, s_body + g_at, k); g_at += k; return k; }
"""


class At(C.Structure):
    _fields_ = [("lat", C.c_double), ("lon", C.c_double), ("ok", C.c_bool)]


def found(conf="exact", at=(-89.64, 39.85)):
    return json.dumps({"features": [{"geometry": {"coordinates": list(at)}, "properties": {"feature_type": "address", "match_code": {"address_number": "matched", "street": "matched", "confidence": conf}}}]}).encode()


class Asked(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        self.d = d = pathlib.Path(self.t.name)
        (d / "puffs").mkdir()
        (d / "stub.h").write_text(STUB.replace('ROOT "."', f'ROOT "{d}"'))
        (d / "main.c").write_text(MAIN)
        (d / "mapbox.c").write_text('#include "stub.h"\n' + read("mapbox.c"))
        (d / "sdkconfig.h").write_text("#define CONFIG_PUFFS_LIVE_VOICE 1\n")
        for n in re.findall(r'#include [<"]([\w/]+\.h)[>"]', read("mapbox.c")):
            if (FW / n).exists() and n in ("mapbox.h", "maps_logic.h", "map_demo.h", "live_kit_logic.h"):
                continue
            if n.split(".")[0] in ("stdatomic", "stdio", "string", "sys/stat", "time", "unistd"):
                continue
            (d / n).parent.mkdir(exist_ok=True)
            (d / n).write_text("#pragma once\n")
        subprocess.run(["cc", "-shared", "-fPIC", "-Wall", "-Wno-unused", f"-I{d}", f"-I{FW}", "-o", str(d / "m.so"), str(d / "main.c"), str(d / "mapbox.c"),
                        *(str(FW / f) for f in ("maps_logic.c", "place_logic.c", "live_kit_logic.c")), "-lm"], check=True)
        self.boot()

    def tearDown(self):
        self.t.cleanup()

    def boot(self, kit=True):                                          # (a copy each time: its memory is new, the card stays)
        self.n = getattr(self, "n", 0) + 1
        so = self.d / f"m{self.n}.so"
        so.write_bytes((self.d / "m.so").read_bytes())
        self.l = l = C.CDLL(str(so))
        for f in ("mapbox_has", "mapbox_coming", "mapbox_place", "maps_place"):
            getattr(l, f).restype = C.c_bool
        self.v = lambda n, t=C.c_int: t.in_dll(l, n)
        if kit:
            self.v("g_kit", C.c_char * 1100).value = json.dumps({"token": TOKEN, "home": "1 Made Up St, Springfield", "v": "0123"}).encode()
        self.v("g_found", C.c_char * 2048).value = found()
        l.mapbox_init()

    def place(self, name, addr):
        ask, b = C.create_string_buffer(160), C.create_string_buffer(12)
        if not self.l.maps_place(name.encode(), addr.encode(), ask, C.c_size_t(160)):
            return None
        self.l.maps_id(b, C.c_int64(0), ask)
        return b.value, ask.value

    def here(self, p):                                                 # its card is on the glass
        return self.l.mapbox_place(*p)

    def go(self, *shown, s=30):
        for _ in range(s // 5):
            self.v("g_ms", C.c_int64).value += 5000
            self.v("g_now", C.c_int64).value += 5
            for p in shown:
                self.here(p)
            self.l.mapbox_tick()

    asks = property(lambda self: self.v("g_asks").value)

    def test_what_is_asked(self):
        p = self.place
        self.assertEqual(p("The Made-Up Cafe", "85 Pike St, Rivertown")[1], b"85 Pike St, Rivertown")       # its street: never its name
        self.assertEqual(p("Lakeview Pool, North", "Rivertown, WA")[1], b"Lakeview Pool, Rivertown")
        self.assertIsNone(p("Community Center", "Rivertown"))
        self.assertIsNone(p("", "Rivertown"))

    def test_the_talk_is_over_first(self):
        p = self.place("The Made-Up Cafe", "85 Pike St, Rivertown")
        self.v("g_talk", C.c_bool).value = True
        self.go(p)
        self.assertEqual((self.asks, self.here(p)), (0, False))
        self.v("g_talk", C.c_bool).value = False
        self.go(p)
        self.assertEqual((self.asks, self.here(p)), (3, True))                                             # home, the place, the picture
        u = self.v("g_urls", C.c_char * 16384).value.decode()
        self.assertNotIn("Cafe", u)
        self.assertTrue(all(x.startswith("https://api.mapbox.com/") for x in u.split()))
        log = self.v("g_log", C.c_char * 8192).value.decode()
        self.assertIn("map: by address, here", log)
        self.assertNotRegex(log, r"Pike|Rivertown|Cafe|89\.6|39\.8|pk\.")
        self.go(p, s=600)
        self.assertEqual(self.asks, 3)

    def test_only_while_its_card_is_on_the_glass(self):
        p = self.place("The Made-Up Cafe", "85 Pike St, Rivertown")
        self.assertFalse(self.l.mapbox_has(p[0]))
        self.go()
        self.here(p)
        self.v("g_ms", C.c_int64).value += 10000
        self.go()
        self.assertEqual(self.asks, 0)

    def test_a_talk_cuts_it_short(self):
        p = self.place("The Made-Up Cafe", "85 Pike St, Rivertown")
        self.v("g_talk_at").value = 3
        self.go(p, s=5)
        self.assertEqual((self.asks, self.here(p)), (3, False))
        self.v("g_talk", C.c_bool).value = False
        self.go(p, s=10)                                               # not a failure: at once after it, and only the picture again
        self.assertEqual((self.asks, self.here(p)), (4, True))

    def test_not_sure_no_answer_no_key(self):
        p = self.place("The Made-Up Cafe", "85 Pike St, Rivertown")
        self.v("g_found", C.c_char * 2048).value = found("low")
        self.go(p, s=900)
        self.assertEqual((self.asks, self.here(p)), (2, False))        # once, never again
        self.boot()
        self.v("g_status").value = 500
        self.go(p, s=3600)
        self.assertEqual((self.asks, self.here(p)), (3, False))
        self.boot()
        self.v("g_status").value = 429
        self.go(p, s=3600)
        self.assertEqual((self.asks, self.here(p)), (1, False))
        self.boot(kit=False)
        self.go(p)
        self.assertEqual((self.asks, self.here(p)), (0, False))

    def test_the_events_map_stays(self):
        self.v("g_event", C.c_bool).value = True
        self.v("g_found", C.c_char * 2048).value = found()
        self.go(s=10)
        ev = C.create_string_buffer(12)
        self.l.maps_id(ev, C.c_int64(1800010000), b"7 Sample Rd, Rivertown")
        self.assertTrue(self.l.mapbox_has(ev.value))
        n = self.asks
        ps = [self.place("X", f"{i} Pike St, Rivertown") for i in range(1, 11)]
        for p in ps:
            self.go(p, s=10)
        self.assertTrue(self.l.mapbox_has(ev.value))
        self.assertEqual([self.l.mapbox_has(p[0]) for p in ps], [False] * 3 + [True] * 7)         # eight in all, the oldest out
        self.assertEqual(self.asks, n + 20)                                 # each: the place, its picture
        self.assertEqual(len(list((self.d / "puffs").glob("map[0-9]"))), 8)
        self.boot()                                                                                          # a restart: all still there
        self.v("g_event", C.c_bool).value = True
        self.go(ps[9], s=5)
        self.assertTrue(self.l.mapbox_has(ev.value))
        self.assertEqual([self.l.mapbox_has(p[0]) for p in ps[3:]], [True] * 7)
        self.assertNotIn("/static/", self.v("g_urls", C.c_char * 16384).value.decode())
        k = C.c_size_t()
        self.l.mapbox_png.restype = C.c_void_p
        b = self.l.mapbox_png(ev.value, C.byref(k))
        self.assertEqual((k.value, C.string_at(b, 4)), (400, b"\x89PNG"))
        self.assertFalse(self.l.mapbox_png(ps[0][0], C.byref(k)))

    def test_sixty_a_day(self):
        for i in range(1, 90):
            self.go(self.place("X", f"{i} Pike St, Rivertown"), s=5)
        self.assertEqual(self.asks, 60)


HEAD = r"""
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "event_logic.h"
#include "maps_logic.h"
#include "mapbox_logo.h"
LV_FONT_DECLARE(inter_semibold_24); LV_FONT_DECLARE(inter_regular_21); LV_FONT_DECLARE(inter_semibold_17); LV_FONT_DECLARE(inter_regular_15);
#define heap_caps_malloc(n, c) malloc(n)
#define heap_caps_free free
#define ESP_LOGI(...) ((void)0)
static size_t cpy(char *d, const char *s, size_t n) { snprintf(d, n, "%s", s); return 0; }
#define strlcpy cpy
void lv_image_cache_drop(const void *);
static bool g_here, g_still; static int g_kicks, g_asked;
static bool mapbox_place(const char *id, const char *ask) { g_asked++; return g_here; }
static bool mapbox_has(const char *id) { return g_here; }
static bool watch_now_up(void) { return false; }
#define nav_still() g_still
#define nav_chat_moving() false
static bool mapbox_coming(const char *id) { return false; }
static int now_ms(void) { return 0; }
#define nav_chat_open() true
#define nav_sheet_busy() false
#define cam_alert_showing() false
#define atomic_load(x) false
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
static char s_job_map[12], s_fail_id[12]; static int s_job_r; static bool s_job_foot, s_job_ahead; static int64_t s_fail_until;
static void kick(void) { g_kicks++; }
static void tap_cb(lv_event_t *e) {}
"""
SHOW = r"""
static uint8_t buf[466 * 100 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static lv_obj_t *row(lv_obj_t *list, int h) { lv_obj_t *r = lv_obj_create(list); lv_obj_remove_style_all(r); lv_obj_set_size(r, 466, h ? h : LV_SIZE_CONTENT); return r; }
static int y_of(lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); return a.y1; }
static void put(const char *what, card_t *k, lv_obj_t *below)
{
    lv_obj_update_layout(lv_screen_active());
    if (k->top) {   // the makers' names: on the strip, clear of the badge
        uint32_t n = lv_obj_get_child_count(k->card); lv_area_t a, b;
        lv_obj_get_coords(lv_obj_get_child(k->card, n - 1), &b); lv_obj_get_coords(lv_obj_get_child(k->card, n - (k->ask[0] ? 3 : 2)), &a);
        if (k->ask[0] && (a.x2 >= b.x1 || a.y2 >= y_of(k->card) + PLACE_MAP_H || a.x1 < 50)) abort();
    }
    printf("%s strip %d tap %d pic %d words %d below %d high %d asked %d job %s\n", what, k->top != NULL, lv_obj_has_flag(k->card, LV_OBJ_FLAG_CLICKABLE), k->top && lv_image_get_src(k->top) != NULL,
           y_of(k->col), y_of(below), (int)lv_obj_get_height(k->card), g_asked, s_job_map);
    g_asked = 0; s_job_map[0] = 0;
}
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_obj_t *list = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(list); lv_obj_set_size(list, 466, 420); lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    row(list, 500); lv_obj_t *r = row(list, 0), *o = place_card_create(r, v[1], 23), *below = row(list, 60); lv_obj_set_x(o, 50); card_t *k = find_card(o);
    lv_obj_update_layout(list); lv_obj_scroll_to_y(list, 10000, LV_ANIM_OFF);
    put("new", k, below);
    look_cb(NULL); put("waits", k, below);
    g_here = true; look_cb(NULL); put("here", k, below);
    s_top = calloc(1, place_top_bytes(23)); s_body = calloc(1, place_body_bytes(23)); s_pic_r = 23; strcpy(s_pic_id, k->id); bind_pic();   // as the task leaves it
    look_cb(NULL); put("finger", k, below);
    g_still = true; look_cb(NULL); put("still", k, below);
    look_cb(NULL); put("after", k, below); lv_refr_now(NULL);
    lv_obj_delete(o); o = place_card_create(r, v[1], 23); put("again", find_card(o), below);
    lv_obj_delete(o); g_here = g_still = false; o = place_card_create(r, v[2], 23); lv_obj_update_layout(list); look_cb(NULL); put("mac", find_card(o), below);
    lv_obj_delete(o); o = place_card_create(r, v[3], 23); lv_obj_update_layout(list); look_cb(NULL); put("none", find_card(o), below);
    return 0;
}
"""


class Card(unittest.TestCase):
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_words_then_the_strip_over_them(self):
        c = read("place_card.c")
        part = lambda a, b: c[c.index(a):c.index(b)]  # noqa: E731
        src = HEAD + part("#define CARD_W ", "static int64_t now_ms(void)") + (part("typedef struct {\n    lv_obj_t *card", "// ---- the task's jobs") + H.func(c, "static card_t *find_card(") + "\n"
            + part("// display lock held: the strip's pictures off", "void place_cards_release(void) {") + part("static void place_strip(card_t *c);", "static void tap_cb(")
            + part("static void delete_cb(", "// ---- the calendar card")).replace("static EXT_RAM_BSS_ATTR", "static") + SHOW
        base = {"place": 1, "name": "The Made-Up Cafe", "addr": "85 Pike St, Rivertown"}
        out = H.run(src, FW / "event_logic.c", FW / "place_logic.c", FW / "maps_logic.c", *(FW / f"inter_{f}.c" for f in ("semibold_24", "regular_21", "semibold_17", "regular_15")),
                    args=[json.dumps(base), json.dumps(dict(base, map="p0123456789")), json.dumps(dict(base, name="Community Center", addr=""))])
        g = {x.split()[0]: dict(zip(x.split()[1::2], x.split()[2::2])) for x in out.splitlines()}
        at = lambda n, *k: tuple(int(g[n][i]) for i in k)  # noqa: E731
        for n in ("new", "waits", "here", "finger"):                   # words only, at their own place, till it is here and nothing moves
            self.assertEqual(at(n, "strip", "tap", "words", "high"), (0, 0, *at("new", "words", "high")), out)
        self.assertEqual((g["waits"]["asked"], g["waits"].get("job", "")), ("1", ""), out)
        self.assertTrue(g["here"]["job"].startswith("m"), out)         # decoded first: never a grey strip
        self.assertEqual(at("still", "strip", "tap", "pic"), (1, 1, 1), out)
        self.assertEqual(at("still", "words", "below"), at("new", "words", "below"), out)   # what is read stays where it is
        self.assertEqual(at("still", "high")[0], at("new", "high")[0] + 150, out)
        self.assertEqual(at("after", "words", "below", "asked"), (*at("new", "words", "below"), 0), out)
        self.assertEqual(at("again", "strip", "high"), (1, at("still", "high")[0]), out)    # kept: there from the start
        self.assertEqual((at("mac", "strip", "asked"), g["mac"]["job"]), ((1, 0), "p0123456789"), out)   # the Mac's at once, and nothing asked for
        self.assertEqual(at("none", "strip", "asked"), (0, 0), out)


FULL = r"""
LV_FONT_DECLARE(inter_semibold_22); LV_FONT_DECLARE(inter_regular_17); LV_FONT_DECLARE(inter_semibold_20); LV_FONT_DECLARE(inter_bold_26); LV_FONT_DECLARE(inter_regular_19);
#include "cam_alert_logic.h"
#include "map_demo.h"
#define taskENTER_CRITICAL(x) ((void)0)
#define taskEXIT_CRITICAL(x) ((void)0)
#define ui_press_add(x) ((void)0)
#define atomic_exchange(p, v) true
#define use_log(...) ((void)0)
static lv_obj_t *s_root, *s_words, *s_line, *s_where; static bool s_still_words = true;
static char s_dest_next[96], s_dest[96];
static void down_cb(lv_event_t *e) {}
static void qr_open_cb(lv_event_t *e) {}
"""
SHOTS = r"""
int decode(const uint8_t *png, size_t n, int w, int h, int piece, uint16_t *out);
static uint16_t fb[466 * 466], map[464 * 464]; static uint8_t buf[466 * 466 * 2];
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++, p += w * 2) memcpy(fb + y * 466 + a->x1, p, w * 2); lv_display_flush_ready(d); }
static void shot(const char *dir, const char *name)
{
    lv_obj_update_layout(lv_screen_active()); lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL);
    char q[400]; snprintf(q, sizeof q, "%s/%s", dir, name); FILE *f = fopen(q, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f);
}
static void where(const char *n, lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); printf("%s %d %d %d %d\n", n, (int)a.x1, (int)a.y1, (int)a.x2, (int)a.y2); }
static lv_obj_t *logo_in(lv_obj_t *o)
{
    if (lv_obj_check_type(o, &lv_image_class) && lv_image_get_src(o) == &place_mapbox_logo) return o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) { lv_obj_t *l = logo_in(lv_obj_get_child(o, i)); if (l) return l; }
    return NULL;
}
static void strip_shot(const char *dir, const char *name, bool event, const char *json, int bottom)
{
    lv_obj_t *scr = lv_screen_active(); lv_obj_clean(scr); lv_obj_t *o = event ? event_card_create(scr, json) : place_card_create(scr, json, 23); card_t *k = find_card(o);
    const int r = event ? EV_R : 23; s_top = malloc(place_top_bytes(r)); s_body = malloc(place_body_bytes(r)); s_pic_r = r; strcpy(s_pic_id, k->id);
    rows_t c = { s_top, s_body, r, event }; if (event) place_foot_alpha(s_top, r, PLACE_FOOT); else place_top_alpha(s_top, r);
    for (int y = 0; y < 464; y++) strip_row(&c, y, map + y * 464);
    bind_pic(); lv_obj_update_layout(scr); lv_obj_set_pos(o, 50, bottom - lv_obj_get_height(o)); lv_obj_update_layout(scr);
    where(name, logo_in(o)); shot(dir, name); lv_obj_delete(o);
}
int main(int c, char **v)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_obj_t *scr = lv_screen_active(); lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    if (!decode(MAP_DEMO, sizeof MAP_DEMO, 464, 464, 4096, map)) return 1;
    g_here = true;
    strip_shot(v[1], "place", false, v[2], 388); strip_shot(v[1], "event", true, v[3], 388);
    for (int i = 0; i < 2; i++) {
        lv_obj_clean(scr); s_root = scr; snprintf(s_dest_next, 96, "%s", i ? "" : "x");
        lv_obj_t *im = lv_image_create(scr); static lv_image_dsc_t m; m = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = 464, .h = 464, .stride = 928 }, .data_size = sizeof map, .data = (uint8_t *)map };
        lv_image_set_src(im, &m); lv_obj_center(im); pill(v[4], ""); lv_obj_update_layout(scr);
        where(i ? "full2" : "full", logo_in(scr)); where("pill", s_words); where("names", s_where); shot(v[1], i ? "full2" : "full");
    }
    return 0;
}
"""


class Logo(unittest.TestCase):
    """The logo on every map of Mapbox's (their terms), as it came: both cards' strips and the full screen, drawn by the firmware's own code."""
    @unittest.skipUnless(H.available(), "no LVGL here")
    def test_whole_and_as_it_came(self):
        c, a = read("place_card.c"), read("cam_alert.c")
        part = lambda s, x, y: s[s.index(x):s.index(y, s.index(x))]  # noqa: E731
        t = read("mapbox_logo.h")
        logo = bytes(int(x) for x in re.findall(r"\d+", t[t.index("= {"):]))
        self.assertEqual(len(logo), 88 * 23 * 4)
        self.assertTrue(all(logo[i] == logo[i + 2] for i in range(0, len(logo), 4)))   # grey: R, G, B, A is LVGL's B, G, R, A too
        cards = part(c, "typedef struct {\n    lv_obj_t *card", "// ---- the task's jobs") + H.func(c, "static card_t *find_card(") + "\n" + part(c, "// display lock held: the strip's pictures off", "void place_cards_release(void) {") \
            + part(c, "typedef struct { uint8_t *top, *body; int r; bool foot; } rows_t;", "typedef struct { uint16_t *px; int side; } square_t;") + "static void place_strip(card_t *c);\nstatic void look_cb(lv_timer_t *t) {}\n" + c[c.index("static void delete_cb("):]
        box = lambda s: s.replace("static lv_obj_t *text(", "static lv_obj_t *ctext(").replace(" text(", " ctext(")  # noqa: E731
        pill = "#define CAM_LINE2_W 250\n" + box(H.func(a, "static lv_obj_t *text(")) + H.func(a, "static void dir_icon_cb(") + H.func(a, "static void dir_button(") + "static void pill(const char *line, const char *where)\n{\n" \
            + box(part(a, "    s_words = lv_obj_create(s_root);", "    // the line round the rim")) + "    lv_obj_remove_flag(s_where, LV_OBJ_FLAG_HIDDEN);\n}\n"
        src = PNG_C + HEAD + FULL + part(c, "#define CARD_W ", "static int64_t now_ms(void)") + (cards + pill).replace("static EXT_RAM_BSS_ATTR", "static") + SHOTS
        place = json.dumps({"place": 1, "name": "The Made-Up Cafe", "addr": "85 Pike St, Rivertown", "chips": ["Coffee"]})
        event = json.dumps({"event": 1, "when": "Today, 1:30 to 4:30 PM", "title": "A made-up game", "where": "Made-Up Pool", "street": "400 Example St", "map": "m0123456789", "addr": "x"}, separators=(",", ":"))
        with tempfile.TemporaryDirectory() as d:
            out = H.run(src, *(FW / f for f in ("event_logic.c", "place_logic.c", "maps_logic.c", "png_rows_logic.c")), "-lz",
                        *(FW / f"inter_{f}.c" for f in ("semibold_24", "regular_21", "semibold_17", "regular_15", "semibold_22", "regular_17", "semibold_20", "bold_26", "regular_19")),
                        args=[d, place, event, "The Made-Up Cafe \u00b7 85 Pike St, Rivertown"])
            at = [(x.split()[0], [int(v) for v in x.split()[1:]]) for x in out.splitlines()]
            to = os.environ.get("LOGO_OUT")
            for n, (x1, y1, x2, y2) in [x for x in at if x[0] in ("place", "event", "full", "full2")]:
                fb = struct.unpack("<217156H", (pathlib.Path(d) / n).read_bytes())
                rgb = [((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31) for p in fb]
                self.assertEqual((x2 - x1 + 1, y2 - y1 + 1), (88, 23), n)                      # its own size
                self.assertGreater(sum(logo[i] == 255 and logo[i + 3] == 230 for i in range(0, len(logo), 4)), 250)      # its letters' insides
                for i in range(88 * 23):
                    x, y, px = x1 + i % 88, y1 + i // 88, logo[i * 4:i * 4 + 4]
                    self.assertLess((x - 232.5) ** 2 + (y - 232.5) ** 2, 225 ** 2)              # whole on the round glass
                    if px[0] == 255 and px[3] == 230:
                        self.assertGreater(min(rgb[y * 466 + x]), 220, (n, x, y))               # drawn, in its own white, nothing over it
                if to:
                    raw = b"".join(b"\0" + b"".join(bytes(rgb[y * 466 + x]) if (x - 232.5) ** 2 + (y - 232.5) ** 2 <= 233 ** 2 else b"\x28\x28\x28" for x in range(466)) for y in range(466))
                    k = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))  # noqa: E731
                    (pathlib.Path(to) / f"{n}.png").write_bytes(b"\x89PNG\r\n\x1a\n" + k(b"IHDR", struct.pack(">2I5B", 466, 466, 8, 2, 0, 0, 0)) + k(b"IDAT", zlib.compress(raw)) + k(b"IEND", b""))
        g = [v for n, v in at if n == "names"][0]
        self.assertLess((g[0] + g[2]) / 2 + 105, 233 + 150 - 12 - 52)                          # the names end before the directions button


if __name__ == "__main__":
    unittest.main()
