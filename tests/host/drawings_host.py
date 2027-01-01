"""Messages' drawings on the Mac: nav.c's own rows and cards and draw.c's own tick, full screen and bubble pictures, in the
firmware's LVGL, with real files for the drawings. What isn't theirs (the player, the JPEG decoder, the call) is a few lines
here: a drawing's "JPEG" is one number, its colour, so a test can ask each bubble which drawing it shows.

run(script) plays C statements in main() and returns what they printed. The helpers a script has:
  draw(w)          asked for, its waiting bubble in Messages; w is the picture it will be (a change is one too: draw.c begin)
  lands(moving)    it comes in: kept in the Gallery, full screen, its card under it (ticks between, as on Puffs)
  swipe()          full screen closed. tick(n): the main loop, 100 ms a turn. room(free, largest): PSRAM, in KB
  rows("name")     every row: D<id>=<what its bubble shows, "s" after it: the small one, "e": that enlarged once, 0: black>, Y your words, P Puffs',
                   L a small line, E "Call ended", T a stamp
  sent(w)          the picture you talk about, w its colour, as gallery_talk.c shows it at the right; mines("name"): S<id>= the same way
  check()          after a look: counts bare, black, kept_far, lost (SENT). to(y), span(): where Messages is scrolled"""
import re
import subprocess
import tempfile
from pathlib import Path

import lvgl_host as H

FW = H.FW


def cut(s, a, b):
    i = s.index(a)
    return s[i:s.index(b, i)]


HEAD = r'''
#include "lvgl.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "misc/cache/instance/lv_image_cache.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <math.h>
#include "cam_alert_logic.h"
#include "draw_logic.h"
#include "draw_wait.h"
#include "draw_wait_logic.h"
void use_log(const char *f, ...);
#include "gallery_logic.h"
#define EXT_RAM_BSS_ATTR
#define ESP_OK 0
#define MALLOC_CAP_SPIRAM 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define DRAW_TASK_PRIO 0
#define DRAW_TASK_CORE 0
#define STORAGE_ROOT "."
#define LIVE_FLOAT_PX 12
#define CAM_ALERT_PX 464
LV_FONT_DECLARE(inter_regular_26) LV_FONT_DECLARE(inter_semibold_16) LV_FONT_DECLARE(inter_semibold_20) LV_FONT_DECLARE(inter_semibold_22)
static uint32_t T = 1000; static uint32_t lvtick(void) { return T; } static long long esp_timer_get_time(void) { return T * 1000LL; }
static size_t s_free = 4000 * 1024, s_big = 2000 * 1024, s_held, s_peak;   // PSRAM as the test says; s_held: what's taken below
static size_t heap_caps_get_free_size(int c) { return s_free > s_held ? s_free - s_held : 0; }
static size_t heap_caps_get_largest_free_block(int c) { size_t f = heap_caps_get_free_size(0); return s_big < f ? s_big : f; }
void *test_alloc(size_t n) { if (n > heap_caps_get_largest_free_block(0)) return NULL; size_t *p = malloc(n + 16); *p = n; s_held += n; if (s_held > s_peak) s_peak = s_held; return (char *)p + 16; }
void test_free(void *p) { if (!p) return; size_t *q = (size_t *)((char *)p - 16); s_held -= *q; free(q); }
#define PSRAM_ROOM_SPARE (16 * 1024)
void *psram_malloc_if_room(size_t n, size_t spare) { return heap_caps_get_largest_free_block(0) < n + spare ? NULL : test_alloc(n); }
#define heap_caps_malloc(n, c) test_alloc(n)
#define heap_caps_free test_free
#include <stdarg.h>
static bool s_say; void use_log(const char *f, ...) { if (!s_say) return; va_list a; va_start(a, f); printf("log "); vprintf(f, a); puts(""); va_end(a); }
static int bsp_display_lock(int t) { return 0; } static void bsp_display_unlock(void) {}
enum { SHEET_TRAY, SHEET_CHAT }; static float s_v[2] = { 0, 1 }; static bool s_sheets_move; static bool nav_sheets_moving(void) { return s_sheets_move; } static lv_obj_t *s_gallery, *s_panel, *s_chat_sheet, *s_chat_list, *s_live;
static bool s_live_call; static int s_bubble_r, s_chat_count; static int64_t s_last_msg_ms; static lv_font_t s_chat_font; static lv_image_dsc_t s_tail_dsc[2];
static enum { TURN_NONE, TURN_LISTENING, TURN_REPLYING } s_turn; static int s_live_shown, s_live_len; static bool s_card_going;
static bool sheet_open(int w) { return s_v[w] > 0.5f; } static bool nav_chat_open(void) { return s_v[SHEET_CHAT] > 0; } static void nav_chat_open_over(void) { s_v[SHEET_CHAT] = 1; }
static bool chat_fully_out(void) { return s_v[SHEET_CHAT] >= 1; } static bool s_finger; static bool chat_finger_scroll(void) { return s_finger; } bool nav_chat_moving(void) { return s_finger; }   // a finger scrolls (the test's)
 static bool voicechat_moving(void) { return false; }
static void ui_glide_lift(lv_obj_t *o) {} static void ui_glide_go(lv_obj_t *o, int ms) {} static void ui_glide_go_newest(lv_obj_t *o, int ms, int px) {} static int ui_glide_off(lv_obj_t *o) { return 0; }
static bool ui_frost_moving(void) { return false; } static void ui_backdrop_text_shadow(lv_obj_t *o) {} static void chat_touched(void) {} static void live_flush(void) {} static void live_solid(void) {}
static void you_pace_flush(void) {} static void tw_puffs_shows(const char *w) {} static void chat_restore_once(void) {} static void make_room(void) {}
static bool live_busy(void) { return s_live_call; } static bool talk_busy(void) { return false; } static bool storage_ready(void) { return true; }
static void place_cards_release(void) {} static void gallery_talk_mine_room(void) {} static void watch_warm_free(void) {} static void watch_camera_prefetch(const char *id) {} static void watch_open_camera(const char *a, const char *b, const char *c) {}
static void call_mem_draw(bool on) { (void)on; } static void camplay_stop(lv_obj_t *o) {} static void ui_status_drawing(bool b) {} static void live_draw_landed(const char *s, bool ok, bool fell) {} static void gallery_talk_look(void) {} static void gallery_talk_count(int w) {} enum { GT_AGAIN };
static void gallery_talk_bubble_was(int ms, bool swapped) {}
static uint32_t gallery_call_drawing(void) { return 0; } static void gallery_seen(uint32_t id, bool o) {}
static uint32_t s_gal; static void gal_path(uint32_t id, char *p, size_t n) { snprintf(p, n, "g%u.jpg", (unsigned)id); }
// the player: one picture up, its own buffer
static bool s_up; static uint16_t *s_up_px;
static bool cam_alert_showing(void) { return s_up; } static bool cam_alert_waiting(void) { return false; } static void cam_alert_set_anim(const char *id, const char *c) {}
void nav_chat_camera_drop_px(void);
static bool s_roomy; static void cam_alert_make_room(bool on) { if (on && !s_roomy) nav_chat_camera_drop_px(); s_roomy = on; }
static void cam_alert_picture(const char *id, const char *t, uint16_t *px, int side) { s_up_px = px; s_up = true; printf("full %s %d\n", id, side); }
static void cam_alert_reveal(const char *id, const char *t, uint16_t *px, int side) { cam_alert_picture(id, t, px, side); }
#define bigbuf_put test_free
static void bigbuf_room_pic(size_t *f, size_t *l) { *f = heap_caps_get_free_size(0); *l = heap_caps_get_largest_free_block(0); }
static void *bigbuf_get_pic(size_t n, bool w) { return test_alloc(n); }
static int decodes;   // JPEGs decoded
static uint16_t colour(const uint8_t *j) { return (uint16_t)atoi((const char *)j + 4); }
static bool camplay_decode_scaled(const uint8_t *j, int n, uint16_t *px, int side) { decodes++; for (int i = 0; i < side * side; i++) px[i] = colour(j); return true; }
static bool camplay_decode_rows(const uint8_t *j, int n, int w, int h, draw_row_fn put, void *c) { decodes++; uint16_t r[600]; for (int i = 0; i < w; i++) r[i] = colour(j); for (int y = 0; y < h; y++) put(c, y, r); return true; }
static void vTaskDelay(int t) {} static void vTaskDeleteWithCaps(void *p) {}
static bool s_slow;   // the draw task: at once when it's started, or not yet (a slow SD card)
static int xTaskCreatePinnedToCoreWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int c, int m) { if (s_slow) return 0; f(a); return 1; }
'''

FOOT = r'''
static uint8_t strip[466 * 60 * 2]; static uint16_t glass[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++) memcpy(glass + y * 466 + a->x1, p + (y - a->y1) * w * 2, w * 2); lv_display_flush_ready(d); }
static void room(int f, int big) { s_free = f * 1024 + s_held; s_big = big * 1024; }
static void tick(int n) { while (n--) { T += 100; draw_tick(); } }
static uint32_t s_last; static int s_want;
static void draw(int w) { s_want = w; begin("a thing", false, false, "", false, 0, ""); s_last = s_seq; atomic_store(&s_job_draw, 0); tick(2); }
static void file(const char *p, int w) { FILE *f = fopen(p, "wb"); fprintf(f, "JPEG%d ", w); fclose(f); }
static void lands(bool moving)
{
    char p[64], g[64]; path_of(s_last, p, sizeof(p)); file(p, s_want);
    uint32_t gid = ++s_gal; gal_path(gid, g, sizeof(g)); file(g, s_want);
    if (!moving) find(s_last)->gid = gid;
    find(s_last)->anim = moving;
    reveal_now(s_last); shown(s_last, s_first_r); tick(3);
    if (moving) { drawing_t *d = find(s_last); d->gid = gid; d->dirty = true; tick(1); }   // its frames, made later
}
static void swipe(void) { test_free(s_up_px); s_up_px = NULL; s_up = false; cam_alert_make_room(false); }
static int shows(int k) { return camcard_px(k) ? ((uint16_t *)s_camcards[k].pic.p[1])[5] : small_shows(k); }
static void rows(const char *w)
{
    printf("%s", w);
    for (int i = 0; i < (int)lv_obj_get_child_count(s_chat_list); i++) {
        lv_obj_t *r = lv_obj_get_child(s_chat_list, i); int kind = kind_of(r), k = -1;
        for (int j = 0; j < CAMCARDS; j++) if (s_camcards[j].clip && lv_obj_get_parent(lv_obj_get_parent(s_camcards[j].clip)) == r) k = j;
        if (k < 0) printf(" %c", kind == KIND_YOU ? 'Y' : kind == KIND_PAL ? 'P' : kind == KIND_LINE ? 'L' : kind == KIND_CALL ? 'E' : kind == KIND_TIME ? 'T' : '?');
        else if (s_camcards[k].dstate == DC_LOADING) printf(" D%s=wait", s_camcards[k].id + 4);
        else printf(" D%s=%d%s", s_camcards[k].id + 4, shows(k), !camcard_px(k) ? "s" : soft(k) ? "e" : "");
    }
    puts("");
}
static void gal(const char *w) { printf("%s", w); for (uint32_t i = 1; i <= s_gal; i++) { char p[64], b[32] = ""; gal_path(i, p, sizeof(p)); FILE *f = fopen(p, "rb"); if (f) { fread(b, 1, 31, f); fclose(f); } printf(" %d", colour((uint8_t *)b)); } puts(""); }
static unsigned on_glass(int k)   // the middle of its bubble, as drawn
{
    lv_obj_update_layout(s_chat_list); lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL);
    lv_area_t a; lv_obj_get_coords(s_camcards[k].clip, &a);
    return glass[((a.y1 + a.y2) / 2) * 466 + (a.x1 + a.x2) / 2];
}
static int scaled, images;   // what LVGL drew through its scaling, and all its pictures
static void task_cb(lv_event_t *e)
{
    lv_draw_task_t *t = lv_event_get_draw_task(e);
    lv_draw_image_dsc_t *d = lv_draw_task_get_image_dsc(t);
    if (d) { images++; scaled += d->scale_x != LV_SCALE_NONE || d->scale_y != LV_SCALE_NONE || d->rotation; }
}
static void watch_draws(lv_obj_t *o)
{
    lv_obj_remove_event_cb(o, task_cb); lv_obj_add_event_cb(o, task_cb, LV_EVENT_DRAW_TASK_ADDED, NULL); lv_obj_add_flag(o, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) watch_draws(lv_obj_get_child(o, i));
}
static void frame(void) { lv_obj_update_layout(s_chat_list); lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); }
static void you(void) { bubble("words", true); s_chat_count++; } static void puffs(void) { bubble("words", false); }
int main(void)
{
    lv_init(); lv_tick_set_cb(lvtick); mkdir("./puffs", 0755); mkdir("./puffs/draw", 0755);
    lv_display_t *d = lv_display_create(466, 466); lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, strip, NULL, sizeof(strip), LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    s_chat_font = inter_regular_26; s_bubble_r = (lv_font_get_line_height(&s_chat_font) + 2 * CHAT_PAD_V + 1) / 2;
    s_chat_sheet = lv_obj_create(lv_screen_active()); lv_obj_remove_style_all(s_chat_sheet); lv_obj_set_size(s_chat_sheet, 466, 466);
    s_chat_list = lv_obj_create(s_chat_sheet); lv_obj_remove_style_all(s_chat_list); lv_obj_set_size(s_chat_list, 466, 466);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN);
@@SCRIPT@@
    return 0;
}
'''


def source(fw=FW):
    n, d = (fw / "nav.c").read_text(), (fw / "draw.c").read_text()
    f = lambda head: H.func(n, head)

    def one(head):
        i = n.index(head)
        return n[i:n.index("\n", i) + 1]
    code = "".join(re.findall(r"^#define (?:CHAT_(?:MIC_ROOM|COL_\w+|LIST_W|BUBBLE_\w+|PAD_\w+|LINE_GAP|GAP_\w+|TAIL_(?:OUT|UP)|C_\w+|FONT_\w+|CONV_GAP_MS)|VC_CAP_TOP|UI_MOTION_GLIDE_MS)\s.*\n", n, re.M))
    code += "#ifndef VC_CAP_TOP\n#define VC_CAP_TOP 330\n#endif\n#ifndef CHAT_PAD_TOP_MIN\n#define CHAT_PAD_TOP_MIN 56\n#endif\n#ifndef CHAT_PAD_BOTTOM_MIN\n#define CHAT_PAD_BOTTOM_MIN 78\n#endif\n#ifndef CHAT_GAP_GROUP\n#define CHAT_GAP_GROUP 21\n#endif\n"
    code += "#undef CHAT_PAD_BOTTOM_MIN\n#define CHAT_PAD_BOTTOM_MIN 78\n" + one("enum { KIND_NONE") + "static lv_obj_t *s_wait_clip;\n"
    code += f("static lv_obj_t *label(") + f("static lv_obj_t *box(") + cut(n, "static int chat_span(void)", "static void glide_rest(void);")
    code += f("static void chat_show_row(lv_obj_t *row)") + "static const char *s_scroll_why;\n" + f("static void scroll_newest_ms(int ms)")
    code += "static void scroll_newest(void) { scroll_newest_ms(300); }\n" + (f("static bool card_seen(void)") if "static bool card_seen(void)" in n else "") + f("static void follow(void)")
    code += cut(n, "static float s_tail_lap", "// a row's user data: its kind")
    code += one("static int kind_of(lv_obj_t *o) {") + f("static void regroup(void)") + one("static void row_room_cb(") + f("static lv_obj_t *chat_row(") + f("static void maybe_timestamp(void)") + f("static lv_obj_t *bubble(")
    code += "static void reply_dots_end(void) { s_live = NULL; }\nvoid draw_card_tap(const char *id); void draw_card_reveal(const char *id); bool draw_card_reloads(const char *id); int nav_chat_bubble_r(void);\n"
    code += H.func(n, "int nav_chat_off(lv_obj_t *o)") if "int nav_chat_off(" in n else ""
    code += cut(n, "#define CAMCARD_SRC_PX", "void nav_chat_watch_pills_gone(void)")
    code += H.func(n, re.search(r"^static \S+ \*?nav_chat_live_line_locked\(const char \*text\)\n\{", n, re.M).group(0))
    # (30 Dec: the "Sending..." line is gone in a newer program: then nothing comes or goes here)
    code += cut(n, "static lv_obj_t *s_sending_row;", "static void live_tick(void)") if "void nav_chat_sending(" in n else "static void nav_chat_sending(bool on) {}\n"
    code += "static int small_shows(int k) { return " + ("s_camcards[k].small ? ((uint16_t *)s_camcards[k].small)[MEDIA_SMALL_W * 20 + 30] : 0" if "MEDIA_SMALL_W" in n else "0") + "; }\n"
    code += "static bool soft(int k) { return " + ("s_camcards[k].soft" if "bool soft, lent;" in n else "false") + "; }\n"
    code += 'static const char *TAG = "draw";\n' + cut(d, "#define DRAWS ", "static EXT_RAM_BSS_ATTR char s_chunk[")
    code += cut(d, "static int64_t now_ms(void)", "static bool cancelled(") + cut(d, "static void id_of(uint32_t seq", "// an animated one's GIF while")
    code += 'static void clip_of(uint32_t g, char *id, size_t n) { snprintf(id, n, "g%08u", (unsigned)g); }\n'
    code += H.func(d, "static uint8_t *jpeg_get(") + "static void jpeg_drop(uint8_t *b) { test_free(b); }\nstatic int s_first_r = -2;\n"
    code += H.func(d, "bool draw_card_reloads(const char *id)") if "bool draw_card_reloads(" in d else ""
    if "static int est_of(" in d:   # (31 Dec: the bar's estimate, and the picture they send)
        code += "static int64_t s_first_at; static int s_first_kb; static atomic_bool s_kept_any, s_job_kept; static void kept_make(void) {}\n"
        code += "\n".join(re.findall(r"^(?:#define TEST_EST_MS|static int est_of\().*", d, re.M)) + "\n"
    code += cut(d, "static bool card_pic_alloc(", "// The screen test's GIF") + "static int full_show(uint32_t, bool); static void shown(uint32_t, int);\n"
    code += H.func(d, "static void reveal_now(uint32_t seq)") + cut(d, "#define AHEAD_FLOOR" if "#define AHEAD_FLOOR" in d else "static void shown(uint32_t seq, int r)   //", "static void open_gid(uint32_t gid)")
    code += "static void draw_one(uint32_t s) {} static void tail_read(void) {} static void open_gid(uint32_t g) {}\n" + H.func(d, "static void draw_task(void *arg)")
    code += "static char s_reply[360]; static struct { bool on, anim; char subject[DRAW_SUBJECT_MAX + 1], added[48], change[DRAW_CHANGE_MAX + 1]; } s_q;\n#define shutdown(a, b)\n"
    code += "static bool draw_start_change(const char *s, bool a, const char *c) { return false; } static bool start_as(const char *s, bool a, bool t, const char *c) { return false; }\n"
    code += H.func(d, "bool draw_busy(void)") + H.func(d, "static bool begin(") + cut(d, "void draw_card_tap(const char *id)", "// ---- the main loop") + cut(d, "static void when_now(", "#endif")
    g = (fw / "gallery_talk.c").read_text()
    if "static bool mine_soften(" in g:   # (31 Dec: the pictures you sent come and go as the drawings' own)
        code += "#define MINE_DARK 0x111111\n" + "".join(re.findall(r"^#define GALLERY_MINE.*\n", (fw / "gallery_talk.h").read_text(), re.M))
        code += "static bool gallery_file(uint32_t id, bool gif, char *p, size_t n) { gal_path(id, p, n); return access(p, F_OK) == 0; } static void gallery_thumb_path(uint32_t id, char *p, size_t n) { snprintf(p, n, \"none\"); } static void draw_open_gallery(uint32_t id) {}\n"
        code += H.func(d, "bool draw_load_mine(uint32_t gid)") + cut(g, "#define MINES 8", "void gallery_talk_end(") + SENT
    return code


SENT = r'''
static int shows(int k);
static void sent(int w)
{
    char p[64]; uint32_t id = ++s_gal; gal_path(id, p, sizeof(p)); FILE *f = fopen(p, "wb"); fprintf(f, "JPEG%d ", w); fclose(f);
    uint16_t *px = malloc(464 * 464 * 2); for (int i = 0; i < 464 * 464; i++) px[i] = w;
    gallery_talk_mine(id, px, 464); free(px);
    lv_obj_t *row = chat_row(KIND_YOU); lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW); lv_obj_set_flex_align(row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    gallery_talk_bubble(row, id, s_bubble_r); regroup();
}
static int mine_shows(int k) { mine_t *m = &s_mine[k]; return media_pic_ok(&m->pic) ? ((uint16_t *)m->pic.p[1])[5] : m->small ? ((uint16_t *)m->small)[MINE_SW * 20 + 30] : 0; }
static void mines(const char *w) { printf("%s", w); for (int k = 0; k < MINES; k++) if (s_mine[k].b) printf(" S%d=%d%s", k + 1, mine_shows(k), !media_pic_ok(&s_mine[k].pic) ? "s" : s_mine[k].sharp ? "" : "e"); puts(""); }
static int count(bool mine) { int n = 0; if (mine) for (int k = 0; k < MINES; k++) n += media_pic_ok(&s_mine[k].pic); else for (int k = 0; k < CAMCARDS; k++) n += camcard_px(k); return n; }
// after each look: bare: bubbles on the glass with nothing at their size; black: with nothing at all; far: pictures held a screen
// away; lost: a picture that went while its bubble was on the glass, then and now
static int bare, black, kept_far, lost; static bool was_in[CAMCARDS + 8];
static void check1(int i, int off, bool px, int colour) { bool on = !off; bare += on && !px; black += on && !colour; kept_far += off > DRAW_PIC_FAR && px; lost += on && was_in[i] && !px; was_in[i] = on && px; }
static void check(void)
{
    lv_obj_update_layout(s_chat_list);
    for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].clip && s_camcards[k].shown) check1(k, nav_chat_off(s_camcards[k].clip), camcard_px(k), shows(k));
    for (int k = 0; k < MINES; k++) if (s_mine[k].b) check1(CAMCARDS + k, nav_chat_off(s_mine[k].b), media_pic_ok(&s_mine[k].pic), mine_shows(k));
}
static int span(void) { lv_obj_update_layout(s_chat_list); return lv_obj_get_scroll_top(s_chat_list) + lv_obj_get_scroll_bottom(s_chat_list); }
static void to(int y) { for (int k = 0; k < CAMCARDS + 8; k++) was_in[k] = false; lv_obj_scroll_to_y(s_chat_list, y, LV_ANIM_OFF); }   // (was_in: only between looks at one place)
'''
FILES = ("draw_logic.c", "draw_wait.c", "draw_wait_logic.c", "gallery_logic.c", "inter_regular_26.c", "inter_semibold_16.c", "inter_semibold_20.c", "inter_semibold_22.c")


def run(script, fw=FW):
    a, inc = H.lib()
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        head = HEAD
        if "static bool mine_soften(" in (fw / "gallery_talk.c").read_text():
            for x in ("gallery_talk_mine_room", "gallery_talk_look"):
                head = head.replace(f"static void {x}(void) {{}}", f"void {x}(void);")
            head += "void gallery_talk_mine_load(uint32_t);\n"
        else:
            head += "static void gallery_talk_mine_load(uint32_t id) {}\n"
        (t / "t.c").write_text(head + source(fw) + FOOT.replace("@@SCRIPT@@", script))
        # (the bubble's parts are PSRAM too: counted)
        m = (fw / "cam_alert_logic.c").read_text()
        (t / "m.c").write_text("#include <stddef.h>\nvoid *test_alloc(size_t n); void test_free(void *p);\n" + m.replace("return malloc(n);", "return test_alloc(n);").replace(" free(p);", " test_free(p);"))
        r = subprocess.run(["cc", "-w", "-g", "-fsanitize=address", *inc, f"-I{fw}", str(t / "t.c"), str(t / "m.c"), *(str(fw / x) for x in FILES), str(a), "-lm", "-o", str(t / "t")],
                           capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stderr[:6000])
        r = subprocess.run([str(t / "t")], cwd=t, capture_output=True, text=True, env={"ASAN_OPTIONS": "detect_leaks=0"})
        if r.returncode:
            raise AssertionError(r.stdout + r.stderr[-5000:])
        return r.stdout
