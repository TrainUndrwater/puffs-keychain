"""31 Dec: Music that has closed gives back everything of its own by the sweep every app has (nav.c apps_free), and nothing that comes
late reaches what went. The whole music.c on real LVGL with the pieces it draws with, its row of nav's table and the sweep's real
code; the worker never runs, a made-up one writes what it would. Made-up rooms and music; nothing here can reach a speaker."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H
import now_host as N

FW = H.FW
M, NAV = (FW / "music.c").read_text(), (FW / "nav.c").read_text()
OWN = ("music_logic music_ask_logic music_ask_card ui_backdrop status_bubble status_bubble_logic ui_card ui_card_fmt ui_press ui_drag drag_logic ui_pager ui_carousel "
       "gesture_physics ui_grow ui_grow_logic speaker_tiles ui_sheet_pull ui_touch_tick ui_drain sonos_word recents_logic sonos_parse sonos_rooms_logic").split()
CJ = next((p for p in (Path.home() / "esp/esp-idf/components/json/cJSON", Path.home() / "puffs-clean/firmware/managed_components/espressif__cjson/cJSON") if p.exists()), None)
RTOS = """#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef void *QueueHandle_t, *TaskHandle_t, *SemaphoreHandle_t, *EventGroupHandle_t; typedef unsigned TickType_t, UBaseType_t; typedef int BaseType_t, StaticSemaphore_t, portMUX_TYPE;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define portMAX_DELAY 0xffffffffu
#define pdMS_TO_TICKS(x) (x)
#define xSemaphoreTake(a, b) 1
#define xSemaphoreGive(a) 1
#define xSemaphoreCreateMutex() ((void *)1)
#define xSemaphoreCreateBinary() ((void *)1)
#define xTaskGetCurrentTaskHandle() ((void *)1)
#define uxTaskGetStackHighWaterMark(x) 4096
#define vTaskDelay(x)
#define xTaskCreatePinnedToCoreWithCaps(...) 1
#define vTaskDeleteWithCaps(x)
int queued(const void *job);
#define xQueueCreate(n, s) ((void *)1)
#define xQueueSend(q, j, t) queued(j)
#define xQueueSendToFront(q, j, t) queued(j)
#define uxQueueMessagesWaiting(q) 0
#define xQueueReceive(q, j, t) 0
"""
STUBS = dict(N.STUBS, **{
    "esp_attr.h": "#pragma once\n#ifndef EXT_RAM_BSS_ATTR\n#define EXT_RAM_BSS_ATTR\n#endif\n#define IRAM_ATTR\n",
    "freertos/FreeRTOS.h": RTOS, "freertos/idf_additions.h": "",
    "esp_log.h": N.STUBS["esp_log.h"] + "#define ESP_LOGD(...)\n#define ESP_LOGV(...)\n",
    "esp_err.h": "#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n",
    "esp_http_client.h": """#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
typedef void *esp_http_client_handle_t; typedef int esp_http_client_method_t;
enum { HTTP_METHOD_GET, HTTP_METHOD_POST };
#define ESP_ERR_HTTP_EAGAIN 7
typedef struct { const char *url; int method, timeout_ms, buffer_size, buffer_size_tx; bool is_async, disable_auto_redirect; int (*crt_bundle_attach)(void *); } esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c); int64_t esp_http_client_fetch_headers(void *c);
""",
    "esp_crt_bundle.h": "#pragma once\nint esp_crt_bundle_attach(void *);\n", "esp_random.h": "#pragma once\n#include <stdint.h>\nuint32_t esp_random(void);\n",
    "nvs.h": "#pragma once\ntypedef int nvs_handle_t;\nenum { NVS_READONLY, NVS_READWRITE };\n",
    "esp_jpeg_dec.h": """#pragma once
typedef void *jpeg_dec_handle_t; typedef struct { int output_type; bool block_enable; } jpeg_dec_config_t; typedef struct { uint8_t *inbuf, *outbuf; int inbuf_len, out_size; } jpeg_dec_io_t;
typedef struct { int width, height; } jpeg_dec_header_info_t; enum { JPEG_ERR_OK, JPEG_PIXEL_FORMAT_RGB888 };
#define DEFAULT_JPEG_DEC_CONFIG() { 0 }
""",
    "sdkconfig.h": "#pragma once\n#define CONFIG_PUFFS_MILESTONE 5\n#define CONFIG_PUFFS_LIVE_VOICE 1\n",
})
NAV_PART = r"""
#include "lvgl.h"
#include <stdio.h>
#include <string.h>
#include "gesture_physics.h"
#include "music.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#define SPR_LEND_MUSIC 1
#define use_log(...)
#define LV_OBJ_HID LV_OBJ_FLAG_HIDDEN
bool DOWN, ALERT, SLIDING; int FREED, TOASTS, TRAY;
static lv_obj_t *s_panel, *s_music, *s_prev_panel, *s_pp_of, *s_pm_obj;
enum { DRAG_NONE, DRAG_X }; static int s_drag; static struct { int mode; lv_obj_t *panel, *scroller; } s_pd;
typedef struct { lv_obj_t **panel; const char *name; void (*build)(lv_obj_t *); void (*shown)(void), (*hidden)(void), (*tick)(void), (*landed)(void), (*leaving)(void), (*closed)(void), (*freed)(void); bool (*busy)(void); unsigned lend; bool live; } app_panel_t;
static const app_panel_t APPS[] = {
@ROW@
};
#define APPS_N 1
static bool panel_moving(lv_obj_t *o) { return o && gp_spring_running(o); }
static bool panel_showing(lv_obj_t *o) { return o && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); }
bool nav_still(void) { return !DOWN && !gp_spring_any(); }
@SWEEP@
static void put(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void up(void *o) { SLIDING = false; }
static void gone(void *o) { APPS[0].closed(); SLIDING = false; music_slid(); music_hidden(); lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); put(o, 0); }   /* panel_closed */
void nav_open_music_locked(void)
{
    if (!s_music) { s_music = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_music); lv_obj_set_size(s_music, 466, 466); APPS[0].build(s_music); FREED = 0; }
    music_shown();
    if (s_panel == s_music) return;
    s_panel = s_music; SLIDING = true; put(s_music, 466); lv_obj_remove_flag(s_music, LV_OBJ_FLAG_HIDDEN); gp_spring(s_music, put, up, 466, 0, 0, 0.4f, 0.92f);
}
void nav_open_music(void) { nav_open_music_locked(); }
void nav_home(void) { if (!s_panel) return; s_panel = NULL; gp_spring(s_music, put, gone, 0, 466, 0, 0.4f, 0.92f); }
void nav_close_now(void) { if (!s_panel) return; s_panel = NULL; gp_spring_stop(s_music); gone(s_music); }
void nav_covered(void) { s_panel = NULL; gp_spring_stop(s_music); lv_obj_add_flag(s_music, LV_OBJ_FLAG_HIDDEN); }        /* another app landed over it: only hidden */
bool nav_music_sliding(void) { return SLIDING; }
bool nav_music_open(void) { return s_music && s_panel == s_music; }
bool nav_music_on_top(void) { return nav_music_open() && !ALERT; }
void nav_music_sheet(int phase, int dy, float v) { TRAY++; }
void nav_toast(const char *t) { TOASTS++; }
bool HOME; bool nav_on_home(void) { return HOME && !s_panel; }   /* else another app is in front: home would open Music by itself while it plays */
void nav_sweep(void) { apps_free(); }
lv_obj_t *nav_music_panel(void) { return s_music; }
"""
MAIN = r"""
#include "MUSIC_C"
#include <assert.h>
#include <malloc/malloc.h>
extern bool DOWN, ALERT, SLIDING, HOME; extern int TOASTS, TRAY; void nav_home(void), nav_close_now(void), nav_covered(void), nav_sweep(void); lv_obj_t *nav_music_panel(void);
size_t FREE = 4 << 20; int64_t esp_timer_get_time(void) { return (int64_t)lv_tick_get() * 1000 + 100000000; }
bool bsp_display_lock(int ms) { return true; } void bsp_display_unlock(void) {}
void *psram_top_alloc(size_t n) { return malloc(n); } bool app_screen_awake(void) { return true; }
void use_log(const char *f, ...) {} int64_t app_idle_ms(void) { return 0; } void *bigbuf_get(size_t n, bool c) { return malloc(n); } void bigbuf_put(void *p) { free(p); } int bigbuf_fixed_free(void) { return 1; }
bool sync_connected(void) { return true; } const char *sd_room(void) { return ""; } int sp_room_cap_(const char *r) { return 45; }
ui_bar_t ui_status_says(char *o, size_t n, unsigned *v) { *o = 0; return UI_BAR_NOTHING; }
static int JOBS[16]; int queued(const void *j) { JOBS[((const job_t *)j)->k]++; return 1; }
static lv_point_t P; static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = P; d->state = DOWN ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static uint32_t buf[466 * 60]; static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { lv_display_flush_ready(d); }
static void run(int ms) { for (int k = 0; k < ms; k += 5) { lv_tick_inc(5); lv_timer_handler(); if (k % 10 == 0) { nav_sweep(); music_tick(); } } }
static void drag(int x, int y, int x1, int y1, int ms) { DOWN = true; for (int k = 0; k <= ms; k += 10) { P = (lv_point_t){ x + (x1 - x) * k / ms, y + (y1 - y) * k / ms }; run(10); } }
static uint16_t *pix(int n) { uint16_t *p = malloc(n * n * 2); for (int i = 0; i < n * n; i++) p[i] = (uint16_t)(i * 7); return p; }
static void cover(const char *id) { if (!inbox_put(id, music_pic_key(id), ART_N, pix(ART_N), false, PIC_CARD)) assert(0); }
static void thumb(const char *id) { uint16_t *p = pix(THUMB_N); if (!inbox_put(id, music_pic_key(id), THUMB_N, p, false, PIC_CARD)) free(p); }
static void hears(const char *title, const char *art, bool plays, int vol)   /* what parse_summary leaves */
{
    mnow_t *n = &s_d->now; n->ok = true; n->vol_known = true; if (!s_vol_held) n->volume = vol; snprintf(n->title, 80, "%s", title); strcpy(n->artist, "Nobody"); strcpy(n->container, "A Long Made-Up Album Name That Scrolls Round");
    snprintf(n->art, sizeof n->art, "%s", art); strcpy(n->room, "Attic"); strcpy(n->state, plays ? "playing" : "paused"); n->nmem = 2; strcpy(n->mem[0].name, "Attic"); strcpy(n->mem[1].name, "Den"); n->mem[0].volume = n->mem[1].volume = vol;
    s_d->nr = 3; const char *R[] = { "Attic", "Den", "Loft" }; for (int i = 0; i < 3; i++) { strcpy(s_d->rooms[i].name, R[i]); s_d->rooms[i].selected = i < 2; s_d->rooms[i].playing = plays && i < 2; } s_d->any_playing = plays; s_d->fresh_now = true; s_state_ms = now_ms();
}
static void list(int n, const char *tag) { s_d->nrec = n; for (int i = 0; i < n; i++) { mrec_t *r = &s_d->rec[i]; snprintf(r->id, 12, "r%d", i); snprintf(r->title, 64, "%s %d", tag, i); strcpy(r->kind, "Album"); strcpy(r->ago, "5 min"); snprintf(r->art, 16, "t%d", i); } s_d->fresh_rec = true; }
static const char *WHY = "something";
static bool all_forgotten(void)
{
    WHY = "something"; const void *one[] = { @ONE@ }; static const char *NAMES[] = { @NAMES@ };
    for (size_t i = 0; i < sizeof one / sizeof one[0]; i++) if (one[i]) { WHY = NAMES[i]; return false; }
    static const sb_music_t nb; static const ui_backdrop_t bb; for (int i = 0; i < PAGES; i++) if (s_page[i]) return false; for (int i = 0; i < MAX_REC; i++) if (s_rec_img[i]) return false; for (int i = 0; i < THUMB_SLOTS; i++) if (s_thumb[i].px) return false;
    return !memcmp(&s_bub, &nb, sizeof nb) && !memcmp(&s_bd, &bb, sizeof bb) && !s_pend.ring && !s_artpic.px && !s_vg_px && !s_rc_px && !s_rc_run && !s_jpg.buf && !s_pc[0].px;
}
static void open_(void) { nav_open_music_locked(); s_snz.on = false; run(700); assert(!SLIDING && s_open && s_panel); }
static void away(void) { DOWN = false; run(20); nav_home(); s_snz.on = true; run(500); assert(!s_open && s_panel); }     /* (left by hand: it isn't home) */
static void freed_(int line) { for (int k = 0; k < 25 && nav_music_panel(); k++) run(100);   /* (a page on its way settles first, then the second of quiet) */
    if (nav_music_panel() || !all_forgotten()) { printf("line %d: %s left\n", line, nav_music_panel() ? "all" : WHY); fflush(stdout); abort(); } }
#define freed() freed_(__LINE__)
static size_t held(void) { malloc_statistics_t s; malloc_zone_statistics(NULL, &s); return s.size_in_use; }
static void full(void) { run(200); assert(s_rec_list && (int)lv_obj_get_child_count(s_rec_list) == 2 + LV_MAX(s_d->nrec, 1) && !s_d->fresh_rec && s_rc_px && ui_backdrop_ready(&s_bd)); }
/* everything that can come late, from every task and timer, one after the other, into a Music that is gone (or on its way) */
static void late(void)
{
    hears("Late", "late", true, 20); run(20); hears("Late", "", true, 20); run(20); hears("Late", "late2", false, 0); run(20);
    cover("late"); thumb("t1"); inbox_put("cc", music_pic_key("cc"), CARD_N, pix(CARD_N), true, PIC_CARD); run(20); for (int i = 0; i < INBOX; i++) assert(!s_inbox[i].px);
    list(7, "late"); run(20); s_d->rec_never = true; s_d->nrec = 0; s_d->fresh_rec = true; run(20); s_d->rec_never = false; list(5, "back");
    s_play_res = 1; run(20); s_play_res = -1; run(20); s_vol_done = s_vol_sent; s_vol_final = 12; run(20); assert(s_vol_final < 0); atomic_store(&s_room_failed, true); s_vol_done = s_vol_sent;
    music_hw_volume(HWVOL_EV_UP); run(20); music_hw_volume(HWVOL_EV_DONE); run(20); music_hw_volume(HWVOL_EV_UNDO); run(20); assert(s_btn_before < 0 && !s_vol_held);
    music_hidden(); music_drop_pictures(); music_to_now(); music_off_now(); music_wants_home(); music_perf_show("musicpage 2"); music_perf_show("musicsheet 1"); music_slid(); music_later_tick(); assert(!music_app_up());
    char a[96], b[96], c[96]; uint32_t k; bool p; int more; music_now_line(a, 96, b, 96, &k, &p); music_again_line(c, 96, a, 96, b, 96, &k); music_ask_song(a, 96, b, 96, &more); music_now_press(false); music_now_refresh(0); music_now_cover(k, 40, &k);
    lv_obj_invalidate(lv_screen_active()); run(100);
}
int main(int argc, char **argv)
{
    const int leak = argc > 1;
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    lv_indev_t *in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd); lv_timer_set_period(lv_indev_get_read_timer(in), 10);
    lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_SCROLLABLE);
    music_init(); assert(s_d); s_snz.on = true;
    hears("One", "one", true, 20); list(12, "A"); late();                      /* before it was ever opened */
    /* 20 times: all of it there, all of it gone, and nothing piles up */
    size_t base = 0, most = 0;
    for (int i = 0; i < 20; i++) {
        hears("One", "one", true, 20); if (i % 3 == 0) list(12, i % 2 ? "A" : "B");                         /* (else the list is not told again: its cards come from what is known) */
        open_(); full(); cover("one"); for (int k = 0; k < 6; k++) { char t[16]; snprintf(t, 16, "t%d", k); thumb(t); run(20); }
        assert(s_artpic.px && !lv_obj_has_flag(s_art, LV_OBJ_FLAG_HIDDEN) && lv_image_get_src(s_rec_img[0]) == &s_thumb[0].dsc && !strcmp(lv_label_get_text(s_title), "One"));
        away(); assert(all_forgotten() == false); size_t h = held(); freed(); if (i == 3) base = held(); if (i > 3 && held() > most) most = held();
        if (i == 19 && leak) printf("gives %zu KB, grown by %d B\n", (h - held()) / 1024, (int)(most - base));
    }
    if (leak) return 0;
    assert(s_cfix_key == music_pic_key("one")); open_(); assert(s_cfix_shown); away(); freed();             /* its cover is there on the first frame again */
    late(); run(5000); assert(!nav_music_panel());                              /* and nobody builds it, music playing or not */
    /* what was under way as it closed */
    open_(); full(); go_page(PG_RECENT, 0); run(30); nav_close_now(); freed(); late(); open_(); assert(s_cur == PG_NOW && s_off == 0);          /* a page on its way */
    away(); freed();
    open_(); hears("Two", "two", true, 20); cover("two"); run(60); assert(s_bd.fade); nav_close_now(); assert(!s_bd.fade); freed(); late();      /* the colours' fade */
    open_(); drag(233, 300, 200, 300, 60); nav_close_now(); run(40); DOWN = false; freed(); late();                                         /* under a finger, half a page across */
    open_(); P = (lv_point_t){ 233, 380 }; DOWN = true; run(60); nav_close_now(); run(30); DOWN = false; freed(); late();                     /* a button held in */
    open_(); full(); lv_obj_send_event(s_np_play, LV_EVENT_CLICKED, NULL); nav_close_now(); freed(); late();                                  /* and tapped */
    open_(); run(400); drag(466 - 20, 233, 446, 234, 700); assert(s_ring_held && s_vg_on); nav_close_now(); assert(!s_ring_held && !s_vg_on && !s_vg_px); DOWN = false; freed(); late();  /* the ring held, the volume screen */
    open_(); full(); zero_show(); run(50); assert(s_vg_on); nav_close_now(); freed(); run(5000); late(); open_(); full(); assert(s_ring_w == RING_W && !s_ring_knob); away(); freed();   /* its 4 s timer outlived the close */
    open_(); pick_show(true); run(30); assert(pick_open()); nav_close_now(); assert(!pick_open()); freed(); late();                             /* the Speakers sheet coming up */
    open_(); pick_show(true); run(700); hears("Two", "two", true, 30); run(50); away(); freed(); late();                                    /* and up */
    /* a side button's press that began in Music: its end comes first */
    open_(); music_hw_volume(HWVOL_EV_UP); run(30); assert(s_btn_before >= 0 && s_vg_on); nav_close_now(); run(3000); assert(nav_music_panel()); music_hw_volume(HWVOL_EV_UNDO); run(30); assert(!nav_music_panel() || s_btn_before < 0); freed();
    /* opened again within the second: the same one; taken by the sweep only once it is shut and still */
    open_(); lv_obj_t *was = nav_music_panel(); for (int i = 0; i < 10; i++) { away(); run(300); open_(); assert(nav_music_panel() == was); } run(5000); assert(nav_music_panel() == was);
    ALERT = true; run(3000); assert(nav_music_panel() == was); late(); ALERT = false; away(); DOWN = true; P = (lv_point_t){ 5, 5 }; run(3000); assert(nav_music_panel() == was); DOWN = false; freed();
    /* another app landed over it: it was only hidden, its pictures go first */
    open_(); full(); nav_covered(); assert(s_open); s_snz.on = true; run(1300); assert(!nav_music_panel() && !s_open && all_forgotten()); late();
    /* closed with half its cards; the list changed while it was gone */
    list(16, "C"); nav_open_music_locked(); s_snz.on = false; while (SLIDING) run(5); run(20); assert(s_rec_half); nav_close_now(); freed(); list(3, "D"); open_(); full(); assert(!strcmp(lv_label_get_text(ui_card_main_label(lv_obj_get_child(s_rec_list, 2))), "D 0"));
    /* a tapped Recent, then closed: it is still the one starting; and one asked for by voice, with its ring */
    s_swiped = false; lv_obj_send_event(lv_obj_get_child(s_rec_list, 3), LV_EVENT_CLICKED, NULL); assert(s_pend.on); away(); freed(); s_play_res = 0; open_(); assert(s_pend.on && !strcmp(lv_label_get_text(s_title), "D 1")); s_play_res = 1; run(50); assert(!s_pend.on); away(); freed();
    unsigned n = ask_new(); music_ask_open(n, "Some music"); run(700); assert(s_open && s_pend.ring); nav_close_now(); s_snz.on = true; freed(); assert(s_pend.on); late(); run(500); open_(); run(100); assert(s_pend.ring && !strcmp(lv_label_get_text(s_title), "Some music"));
    ask_set(n, MUSIC_ASK_SILENT); run(50); assert(!s_pend.on && !s_pend.ring); away(); freed();
    /* the card in Messages is not Music's: it goes on following with Music gone */
    lv_obj_t *row = lv_obj_create(lv_screen_active()); lv_obj_set_size(row, 466, 200); lv_obj_t *card = music_card_create(row, "{\"music\":1,\"title\":\"One\",\"room\":\"Attic\",\"art\":\"cc\",\"state\":\"playing\",\"dur\":200,\"pos\":3}"); assert(card);
    open_(); away(); freed(); hears("Three", "cc", true, 20); inbox_put("cc", music_pic_key("cc"), CARD_N, pix(CARD_N), true, PIC_CARD); run(1200); assert(!nav_music_panel() && !strcmp(lv_label_get_text(ui_card_main_label(card)), "Three") && lv_image_get_src(s_mc.img));
    lv_obj_delete(row); late(); open_(); full(); away(); freed();
    printf("ok"); return 0;
}
"""


def objects():   # every single object, timer and picture box music.c keeps a name for
    import test_app_free as A
    return sorted(A.declared(M) - {"s_page", "s_rec_img", "s_card_img"})


def build(t, *flags):
    a, inc = H.lib()
    for n, s in STUBS.items():
        (t / n).parent.mkdir(parents=True, exist_ok=True)
        (t / n).write_text(s)
    row = re.search(r'^    \{ &s_music, "Music".*$', NAV, re.M)[0]
    sweep = NAV[NAV.index("#define APP_FREE_MS"):NAV.index("static void panels_tidy(void)\n{")]
    (t / "nav_part.c").write_text(NAV_PART.replace("@ROW@", row).replace("@SWEEP@", sweep))
    (t / "t.c").write_text(MAIN.replace("MUSIC_C", str(FW / "music.c")).replace("@ONE@", ", ".join(objects())).replace("@NAMES@", ", ".join(f'"{o}"' for o in objects())))
    fonts = sorted({m for f in ("music", "status_bubble", "ui_card", "speaker_tiles", "music_ask_card") for m in re.findall(r"LV_FONT_DECLARE\((\w+)\)", (FW / f"{f}.c").read_text())} | {"montserrat_36_cut", "montserrat_48_cut"})
    fonts = [f for f in fonts if (FW / f"{f}.c").exists()]
    cmd = ["cc", *flags, f"-I{t}", *inc, f"-I{FW}", f"-I{CJ}", "-Wno-everything", "-DEXT_RAM_BSS_ATTR=", str(t / "t.c"), str(t / "nav_part.c"), str(CJ / "cJSON.c"), *[str(FW / f"{s}.c") for s in OWN], *[str(FW / f"{f}.c") for f in fonts]]
    r = subprocess.run([*cmd, str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
    miss = sorted(set(re.findall(r'"_(\w+)", referenced from', r.stderr)))
    if r.returncode and miss:                      # not Music's own screen: does nothing, says no
        (t / "rest.c").write_text("".join(f"long {m}(void) {{ return 0; }}\n" for m in miss))
        r = subprocess.run([*cmd, str(t / "rest.c"), str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError("\n".join([x for x in r.stderr.splitlines() if "error" in x or "ndefined" in x or "duplicate" in x][:40]) + r.stderr[-1500:])
    return str(t / "t"), miss


@unittest.skipUnless(H.available() and CJ, "needs the firmware's LVGL copy and cJSON")
class Gone(unittest.TestCase):
    def test_every_late_writer(self):   # freed memory is filled and any look at it from Music's code ends the run
        with tempfile.TemporaryDirectory() as t:
            exe, _ = build(Path(t), "-g", "-fsanitize=address")
            r = subprocess.run([exe], capture_output=True, text=True, timeout=100, env={"ASAN_OPTIONS": "max_free_fill_size=100000:free_fill_byte=221:detect_leaks=0"})
            self.assertEqual((r.returncode, r.stdout.splitlines()[-1:]), (0, ["ok"]), r.stdout[-1500:] + r.stderr[-4000:])

    def test_nothing_piles_up(self):
        with tempfile.TemporaryDirectory() as t:
            exe, _ = build(Path(t))
            r = subprocess.run([exe, "1"], capture_output=True, text=True, timeout=60)
            m = re.search(r"gives (\d+) KB, grown by (-?\d+) B", r.stdout)
            self.assertTrue(m, r.stdout + r.stderr[-2000:])
            self.assertGreater(int(m[1]), 20)
            self.assertLess(int(m[2]), 2048, m[0])   # 16 openings later


class Written(unittest.TestCase):
    def test_the_list_keeps_its_place(self):   # the block that split PSRAM: one, from the top, written over
        f = H.func(M, "static void recents_keep(char *buf, bool save)")
        self.assertIn("if (n > s_rec_cap) {", f)
        self.assertIn("psram_top_alloc(cap)", f)
        self.assertNotIn("heap_caps_malloc", f)
        self.assertEqual(M.count("s_rec_json = "), 1)

    def test_one_frame_hook_and_no_colours_twice(self):
        b = H.func(M, "void music_build(lv_obj_t *panel)")
        self.assertIn("if (!hooked) lv_display_add_event_cb(", b)
        self.assertNotIn("backdrop_tint(", b)
        s = H.func(M, "void music_shown(void)")
        self.assertLess(s.index("cover_from_block();"), s.index("backdrop_tint(NULL);"))


if __name__ == "__main__":
    unittest.main()
