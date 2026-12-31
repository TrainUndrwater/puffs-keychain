"""Push to delete in the Gallery (29 Dec): gallery_menu.c and gallery.c's own list, tiles and files in real LVGL with a
finger and a card folder. Nothing on the card changes for 6 s; every way a delete becomes final happens once; the JPEG goes first; a
number is never used twice; Undo is the list, the grid, "this" and home as they were."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

import lvgl_host as H

G = (H.FW / "gallery.c").read_text()
M = (H.FW / "gallery_menu.c").read_text()


def cut(a, b, s=G):
    i = s.index(a)
    return s[i:s.index(b, i)]


PROG = r'''
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "gallery_logic.h"
#include "gallery_menu.h"
#include "home_drawing_logic.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#define EXT_RAM_BSS_ATTR
#define heap_caps_free free
#define psram_malloc_if_room(n, s) (ROOM ? malloc(n) : NULL)
#define PSRAM_ROOM_SPARE 0
#define STORAGE_ROOT "."
#define GDIR "gallery"
#define ROOT_OF "%s"
#define TOPF GDIR "/.top"
#define DRAW_ANIM_GIF "src.gif"
#define UI_DRAG_OWN_VERTICAL LV_OBJ_FLAG_USER_3
#define UI_PRESS_OWN_HAPTIC LV_OBJ_FLAG_USER_1
LV_FONT_DECLARE(inter_semibold_26) LV_FONT_DECLARE(inter_semibold_22)
static bool ROOM = true; static int CLICKS, WAKES, CALLED;
static int64_t esp_timer_get_time(void) { return lv_tick_get() * 1000LL; }
static void use_log(const char *f, ...) { va_list a; va_start(a, f); printf("log "); vprintf(f, a); va_end(a); puts(""); }
static bool ui_layer_drain(lv_layer_t *l, const char *w) { while (l->draw_task_head) { lv_draw_dispatch_wait_for_request(); lv_draw_dispatch(); } return true; }
static void ui_haptic_tap(void) { CLICKS++; } static void ui_press_squeeze(lv_obj_t *o, bool in) {}
@MENU@
typedef struct { uint32_t id; int64_t at; char name[48]; bool anim; } gitem_t;
static gitem_t s_items[GALLERY_MAX + 2]; static int s_n; static uint32_t s_next_id = 1; static bool s_sample, s_indexed, s_on = true, s_seen_open; static int64_t s_seen_us;
static uint32_t s_seen_id, s_seen_call, s_want_full, s_want_card, s_kill[4], s_full_id; static int s_kills;
static lv_obj_t *s_panel, *s_grid, *s_title, *s_foot, *s_empty, *s_view, *s_vimg, *s_tile[GALLERY_MAX]; static uint16_t *s_thumb[GALLERY_MAX], *s_full;
static lv_image_dsc_t s_tdsc[GALLERY_MAX], s_fdsc; static uint32_t s_tile_id[GALLERY_MAX], s_blank_at[GALLERY_MAX]; static int s_tiles, s_cur = -1, s_seen0, s_seen1, s_blanks, s_blank_ms;
static void *s_task = (void *)1; static int s_slides; static uint32_t s_slide_frames;
static char PAL[24] = "moss", FACE[24] = "moss"; static const char *sprites_pal(void) { return PAL; } static const char *sprites_face(void) { return FACE; }
static bool sprites_is_drawing(const char *p) { return p[0] == '.'; } static bool sprites_set_pal(const char *p) { strcpy(PAL, p); if (p[0] != '.') strcpy(FACE, p); return true; }
static bool sprites_fallback_pal(char *o, size_t n) { return false; }
static void home_drawing_forget(uint32_t id) { printf("home copies of %u go\n", id); }
static void lock(void) {} static void unlock(void) {} static void bsp_display_lock(int t) {} static void bsp_display_unlock(void) {} static void xTaskNotifyGive(void *t) { WAKES++; }
static bool storage_ready(void) { return true; } static bool live_busy(void) { return CALLED; } static bool in_call(void) { return CALLED; } static bool voicechat_bar_home(void) { return false; }
static uint16_t *CLIP; const uint16_t *camplay_frame(const lv_obj_t *i, int *side) { *side = 464; return CLIP; }
static bool s_playing; static void anim_start(void) {} static void anim_stop(void) {} static void home_mic_hide_now(void) {} static bool item_anim(uint32_t id) { return false; } static void camplay_anim_badge(lv_obj_t *t, int a, int b) {}
static unsigned gallery_rest_id(void) { return s_view && !gallery_menu_up() ? s_tile_id[s_cur] : 0; }
static void view_close(void) { if (!s_view) return; lv_obj_delete(s_view); s_view = NULL; s_cur = -1; }
static uint16_t *gallery_picture(uint32_t id) { return calloc(464 * 464, 2); } static void bigbuf_put(void *p) { free(p); }
static void draw_anim_remove(const char *p) { char c[90]; snprintf(c, 90, "%s/src.gif", p); unlink(c); rmdir(p); }
#include "press_force.h"
void press_force_arm(lv_obj_t *o, const press_kind_t *k) {} void press_force_spring(void *o, gp_apply_cb a, gp_done_cb d, float f, float t) { gp_spring(o, a, d, f, t, -6.0f * (f - t) / 1000, 0.26f, 0.58f); gp_spring_ahead(16); } void press_force_back(void *o, gp_apply_cb a, gp_done_cb d, float f, float t) { gp_spring(o, a, d, f, t, 0, 0.24f, 0.8f); }

static void path(char *p, size_t n, uint32_t id, const char *ext) { snprintf(p, n, ROOT_OF "/%08u%s", gallery_folder(id), (unsigned)id, ext); }
static bool write_all(const char *p, const void *b, size_t n) { FILE *f = fopen(p, "wb"); bool ok = f && fwrite(b, 1, n, f) == n; if (f) fclose(f); return ok; }
static void sample_files_gone(void) {} static void import_old(void) {}
#define heap_caps_calloc(a, b, c) calloc(a, b)
static void meta_read(uint32_t id, gitem_t *it) { it->id = id; snprintf(it->name, 48, id % 2 ? "[TEST] %u" : "Theirs %u", id); }
static int by_newest(const void *a, const void *b) { const gitem_t *x = a, *y = b; return x->id < y->id ? 1 : -1; }
static bool NO_JPG_UNLINK; static char FIRST[64]; static int my_unlink(const char *p) { if (!FIRST[0]) strcpy(FIRST, p); return NO_JPG_UNLINK && strstr(p, ".jpg") ? -1 : unlink(p); }
#define unlink my_unlink
#define s_ahead_ 0
static void window_update(void) {
    for (int i = 0; i < s_tiles && i < 24; i++) if (!s_thumb[i] && s_tile[i]) {
        s_thumb[i] = malloc(GALLERY_THUMB_BYTES); for (int k = 0; k < 155 * 155; k++) s_thumb[i][k] = (uint16_t)(s_tile_id[i] * 2654435761u >> 16);
        s_tdsc[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = 155, .h = 155, .stride = 310 }, .data_size = GALLERY_THUMB_BYTES, .data = (void *)s_thumb[i] };
        lv_image_set_src(s_tile[i], &s_tdsc[i]); } }
static void drop_thumb(int i) { if (!s_thumb[i]) return; if (s_tile[i]) lv_image_set_src(s_tile[i], NULL); lv_image_cache_drop(&s_tdsc[i]); free(s_thumb[i]); s_thumb[i] = NULL; }
static void slide_stop(void); static void out_final(const char *why); static bool tile_pushed(lv_obj_t *t, int how); static const press_kind_t TILE_PUSH, VIEW_PUSH; static void tile_cb(lv_event_t *e);
static int OPENED; static bool s_hold_full; static int64_t s_open_us; static void view_show(int i) { OPENED++; } static void grow_from(lv_obj_t *t) {} static int tile_at(const lv_obj_t *t);
@TILE@
static bool gallery_name(uint32_t id, char *out, size_t n, bool *anim); static void give_end(void); static void give_ready(lv_obj_t *t, bool on); static void gives(lv_obj_t *t, float size); static const char *push_no(void);
@CODE@
static uint8_t strip[466 * 466 * 2]; static uint16_t glass[466 * 466];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); for (int y = a->y1; y <= a->y2; y++) memcpy(glass + y * 466 + a->x1, p + (y - a->y1) * w * 2, w * 2); lv_display_flush_ready(d); }
static lv_point_t F; static bool down; static lv_indev_t *in; static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = F; d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void go(int ms) { for (int k = 0; k < ms; k += 10) { lv_tick_inc(10); lv_timer_handler(); } }
static void tap(int x, int y) { F = (lv_point_t){ x, y }; down = true; go(60); down = false; go(60); }
static void push(int i) { lv_area_t a; lv_obj_get_coords(s_tile[i], &a); F = (lv_point_t){ (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 }; down = true; go(300); lv_indev_wait_release(in); tile_pushed(s_tile[i], PRESS_PUSH); }
static int files(uint32_t id) { char p[64]; struct stat st; int n = 0; path(p, 64, id, ".jpg"); n += stat(p, &st) == 0; path(p, 64, id, ".thm"); n += stat(p, &st) == 0; path(p, 64, id, ".json"); n += stat(p, &st) == 0;
    snprintf(p, 64, "gallery/a%08u", id); return n + (stat(p, &st) == 0); }
static void put_files(uint32_t id) { char p[64]; path(p, 64, id, ".jpg"); write_all(p, "x", 1); path(p, 64, id, ".thm"); write_all(p, "x", 1); path(p, 64, id, ".json"); write_all(p, "x", 1);
    snprintf(p, 64, "gallery/a%08u", id); mkdir(p, 0755); strcat(p, "/src.gif"); write_all(p, "x", 1); }
static void same(int n, uint32_t gone)      /* the list, the ids and the tiles agree, in order, each where it belongs with its own picture */
{
    uint32_t g[300]; int k = gallery_ids(g, 300); char nm[48]; assert(k == n && s_tiles == n);
    for (int i = 0; i < n; i++) { assert(g[i] == s_tile_id[i] && g[i] != gone && (!i || g[i] < g[i - 1]) && s_tile[i]); assert(lv_obj_get_x(s_tile[i]) == gallery_tile_x(i) && lv_obj_get_style_translate_x(s_tile[i], 0) == 0 && lv_obj_get_style_translate_y(s_tile[i], 0) == 0);
        if (s_thumb[i]) assert(s_thumb[i][9] == (uint16_t)(g[i] * 2654435761u >> 16) && lv_image_get_src(s_tile[i]) == &s_tdsc[i]); assert(!lv_obj_has_flag(s_tile[i], LV_OBJ_FLAG_HIDDEN)); }
    if (gone) assert(!gallery_name(gone, nm, 48, NULL));
}
static void shot(const char *n) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); if (!getenv("OUT")) return; char p[200]; snprintf(p, 200, "%s/%s.565", getenv("OUT"), n); FILE *f = fopen(p, "wb"); fwrite(glass, 2, 466 * 466, f); fclose(f); }
#define DEL_X 233
#define DEL_Y 368
int main(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, strip, NULL, sizeof strip, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, flush);
    in = lv_indev_create(); lv_indev_set_type(in, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(in, rd);
    s_panel = lv_screen_active(); lv_obj_set_style_bg_color(s_panel, lv_color_black(), 0); lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    s_grid = lv_obj_create(s_panel); lv_obj_remove_style_all(s_grid); lv_obj_set_pos(s_grid, 0, 98); lv_obj_set_size(s_grid, 466, 368); lv_obj_set_scroll_dir(s_grid, LV_DIR_VER);
    s_title = lv_label_create(s_panel); s_empty = lv_label_create(s_panel); lv_obj_add_flag(s_empty, LV_OBJ_FLAG_HIDDEN);
    mkdir("gallery", 0755); for (uint32_t i = 1; i <= 20; i++) put_files(i);
    build_index(); make_tiles(); go(50); same(20, 0); assert(s_next_id == 21);

    /* a tap on a tile, by a finger: it opens, and the tile looks the same all along: only a push moves it */
    alarm(20); { lv_area_t a; lv_obj_get_coords(s_tile[4], &a); shot("still"); static uint16_t was[466 * 466]; memcpy(was, glass, sizeof was); for (int k = 1; k <= 3; k++) { F = (lv_point_t){ (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 }; down = true; go(200); shot("held"); assert(!memcmp(was, glass, sizeof was)); down = false; go(60); assert(OPENED == k); } } alarm(0); CLICKS = 0;
    /* the tile gives, and goes back; then all the way and on to the card, its picture ready */
    static uint16_t was_rest[466 * 466]; shot("still"); memcpy(was_rest, glass, sizeof glass); give_ready(s_tile[4], true); assert(s_give_card && !s_shade_n && give_side() == GALLERY_TILE); shot("rest"); assert(!memcmp(was_rest, glass, sizeof glass)); gives(s_tile[4], 0.97f); go(20); shot("sign"); assert(!s_shade && give_side() == 150); gives(s_tile[4], 0.905f); assert(s_give_card && s_shade_n == 1); go(20); shot("give-half"); gives(s_tile[4], 0.85f); assert(s_shade_n == 2); go(20); shot("give"); gives(s_tile[4], 1); assert(!s_shade_n); give_ready(s_tile[4], false); assert(!s_give_card && !s_shade && !s_give_t); go(20); same(20, 0); shot("give-back");
    give_ready(s_tile[4], true); gives(s_tile[4], 0.8775f); go(20); uint16_t *ready = s_give_card; tile_pushed(s_tile[4], PRESS_PUSH); assert(s_m.card == ready && s_m.side == 136 && !s_shade); shot("pop0"); go(40); shot("pop1"); go(40); shot("pop2"); go(60); shot("pop3"); assert(lv_obj_get_width(s_card) > GALLERY_CARD + 4); go(1000); assert(lv_obj_get_width(s_card) == GALLERY_CARD && !s_moving); gallery_menu_back(); go(60); shot("back1"); go(400); assert(!gallery_menu_up() && lv_obj_get_style_opa(s_tile[4], 0) == LV_OPA_COVER); same(20, 0);
    give_ready(s_tile[3], true); gives(s_tile[3], 0.88f); make_tiles(); go(30); assert(!s_give_t && !s_shade); same(20, 0);         /* the grid made again under it */
    push(4); assert(gallery_menu_up() && s_menu_id == 16 && lv_obj_has_flag(s_title, LV_OBJ_FLAG_HIDDEN)); assert(card_next()); go(20); down = false; go(700); assert(gallery_menu_up() && s_n == 20); shot("menu-grid");   /* the push, its lift: nothing */
    tap(60, 420); go(300); assert(!gallery_menu_up() && s_n == 20 && files(16) == 4 && !lv_obj_has_flag(s_title, LV_OBJ_FLAG_HIDDEN)); same(20, 0);          /* tapped elsewhere */
    push(4); down = false; go(320); tap(DEL_X, DEL_Y); assert(gallery_menu_up() && s_n == 20); go(600); assert(gallery_menu_up()); gallery_menu_back(); go(300); assert(!gallery_menu_up());   /* Delete too soon: nothing */
    push(4); down = false; go(700); F = (lv_point_t){ DEL_X, DEL_Y }; down = true; go(50); F.x += 40; go(50); down = false; go(400); assert(s_n == 20); if (gallery_menu_up()) { gallery_menu_back(); go(300); }   /* a slide off it */
    push(4); down = false; go(700); gallery_menu_drop(); assert(!gallery_menu_up() && s_n == 20);                       /* a call, sleep */

    strcpy(PAL, ".d00000016"); s_seen_id = s_seen_call = 16; lv_obj_scroll_to_y(s_grid, 100, LV_ANIM_OFF); go(20); CLICKS = 0;
    push(4); down = false; go(700); tap(DEL_X, DEL_Y); assert(CLICKS == 1 && s_n == 19 && !strcmp(PAL, "moss") && !s_seen_id && !s_seen_call); go(200); shot("gap"); go(500); same(19, 16); assert(files(16) == 4 && !s_kills && lv_obj_get_scroll_y(s_grid) == 100); shot("undo");
    tap(233, 368); go(400); same(20, 0); assert(s_tile_id[4] == 16 && s_seen_id == 16 && s_seen_call == 16 && !strcmp(PAL, ".d00000016") && !s_kills && lv_obj_get_scroll_y(s_grid) == 100 && s_items[4].id == 16); go(7000); assert(!s_kills && files(16) == 4);   /* Undo, all of it */

    push(4); down = false; go(700); tap(DEL_X, DEL_Y); go(500); kills(); assert(files(16) == 4); go(6000); assert(s_kills == 1 && !s_undo); FIRST[0] = 0; kills(); assert(files(16) == 0 && strstr(FIRST, "00000016.jpg") && !s_kills); go(3000); assert(!s_kills); same(19, 16);   /* its time is up: once */
    push(3); down = false; go(700); tap(DEL_X, DEL_Y); go(500); push(2); down = false; go(700); assert(!s_kills); tap(DEL_X, DEL_Y); assert(s_kills == 1 && s_kill[0] == 17); go(500); kills(); assert(!files(17) && files(18) == 4); same(17, 18);   /* another delete */
    out_final("asleep"); out_final("asleep"); assert(s_kills == 1); kills(); assert(!files(18));                         /* sleep, twice said */
    push(0); down = false; go(700); tap(DEL_X, DEL_Y); go(500); s_on = false; out_final("Gallery closed"); kills(); assert(!files(20)); s_on = true;     /* closed, and it was the newest */
    s_next_id = 1; s_indexed = false; build_index(); assert(s_next_id == 21 && s_n == 16);                              /* a restart: 20 is never given again */
    unlink("gallery/00000005.jpg"); s_next_id = 1; build_index(); assert(files(5) == 0 && files(6) == 4 && s_n == 15);  /* cut short after the JPEG: swept */
    make_tiles(); go(50); same(15, 0);
    NO_JPG_UNLINK = true; push(1); down = false; go(700); tap(DEL_X, DEL_Y); go(7000); assert(s_kills == 1); uint32_t k = s_kill[0]; kills(); assert(files(k) == 4 && !s_indexed); NO_JPG_UNLINK = false; build_index(); assert(s_n == 15);   /* the card refuses: whole, and listed again */
    ROOM = false; make_tiles(); go(50); push(0); down = false; go(700); shot("menu-no-room"); tap(DEL_X, DEL_Y); go(600); assert(s_n == 14); ROOM = true; tap(233, 368); go(400); same(15, 0);
    s_view = lv_obj_create(s_panel); s_cur = 1; s_full = calloc(464 * 464, 2); memset(s_full, 0x5a, 464 * 464 * 2); s_full_id = s_tile_id[1]; s_fdsc.header.w = 464; lv_obj_remove_style_all(s_view); lv_obj_set_size(s_view, 466, 466); s_vimg = lv_image_create(s_view); lv_obj_set_size(s_vimg, 466, 466); go(20);
    give_ready(s_view, true); assert(s_give_card && !s_shade); gives(s_view, 0.96f); assert(give_side() == 447 && !s_shade); shot("open-sign"); lv_obj_invalidate(s_view); lv_refr_now(NULL); assert(glass[233 * 466 + 12] == 0x5a5a && !glass[233 * 466 + 6] && !glass[60 * 466 + 60] && s_give_n);   /* the open one eases in like a face: round, black round it */
    gives(s_view, 1); give_ready(s_view, false); assert(!s_give_card && !s_give_t); s_playing = true; give_ready(s_view, true); assert(!s_give_card && !s_give_t); CLIP = calloc(464 * 464, 2); memset(CLIP, 0x11, 464 * 464 * 2); give_ready(s_view, true); assert(s_give_card && s_give_card[9] == 0x1111);
    gives(s_view, 0.96f); lv_obj_invalidate(s_view); lv_refr_now(NULL); assert(glass[233 * 466 + 233] == 0x1111); give_ready(s_view, false); s_playing = false; /* a moving one: the frame it shows */ give_ready(s_view, true); ready = s_give_card; gives(s_view, 0.95f); assert(s_give_card == ready); view_pushed(s_view, PRESS_PUSH); assert(s_m.card == ready && !s_give_card && s_m.side == 443 && push_no()); assert(gallery_menu_up() && !s_want_card); go(700); shot("menu-open");
    tap(DEL_X, DEL_Y); assert(!s_view); go(600); same(14, s_full_id); out_final("asleep"); kills();                      /* from an open one: onto the grid */
    lv_obj_scroll_to_y(s_grid, 9999, LV_ANIM_OFF); go(50); int n = s_n; while (s_n > 1) { push(s_tiles - 1); down = false; go(700); tap(DEL_X, DEL_Y); go(500); n--; same(n, 0); } push(0); down = false; go(700); tap(DEL_X, DEL_Y); go(500); assert(!s_n && !lv_obj_has_flag(s_empty, LV_OBJ_FLAG_HIDDEN)); shot("last");   /* down to none */
    assert(gallery_undo_tap()); go(500); same(1, 0); assert(lv_obj_has_flag(s_empty, LV_OBJ_FLAG_HIDDEN));
    /* the screen pass touches a [TEST] drawing only (odd numbers here) */
    for (uint32_t i = 30; i < 34; i++) put_files(i); build_index(); make_tiles(); go(50); assert(s_tile_id[0] == 33); assert(gallery_test_push("push") && s_menu_id == 33); go(700); gallery_menu_drop(); s_items[0].name[0] = s_items[2].name[0] = 'x';
    for (int i = 0; i < s_n; i++) s_items[i].name[0] = 'x'; assert(!gallery_test_push("push")); s_menu_id = 32; assert(!gallery_test_push("delete"));
    printf("ok\n"); return 0;
}
'''


@unittest.skipUnless(H.available(), "needs the firmware's LVGL copy")
class Delete(unittest.TestCase):
    def test_all_of_it(self):
        menu = "\n".join(x for x in M.splitlines() if not re.match(r'#include "(ui_drag|ui_press|ui_drain|src/|use_log|esp_heap|misc|gallery)', x))
        menu = menu.replace("static bool bare", "static bool bare")
        code = "\n".join([cut("// ---- a deleted drawing's files", "static void build_index(void)"), H.func(G, "static void build_index(void)\n{"),
                          H.func(G, "int gallery_ids("), H.func(G, "bool gallery_name("), H.func(G, "static int tile_at("), H.func(G, "static void make_tiles(void)\n{"),
                          cut("// ---------------------------------------------------------------- push to delete", "\n// ---------------------------------------------------------------- the worker")])
        a, inc = H.lib()
        with tempfile.TemporaryDirectory() as t:
            Path(t, "t.c").write_text(PROG.replace("@MENU@", menu).replace("@CODE@", code).replace("@TILE@", H.func(G, "static void tile_cb(lv_event_t *e)")))
            subprocess.run(["cc", "-w", "-g", "-fsanitize=address", *inc, f"-I{H.FW}", "t.c", *(str(H.FW / f) for f in ("gallery_logic.c", "camplay_logic.c", "home_drawing_logic.c",
                            "ui_motion_curve.c", "gesture_physics.c", "inter_semibold_26.c", "inter_semibold_22.c") if (H.FW / f).exists()), str(a), "-lm", "-o", "t"], cwd=t, check=True)
            r = subprocess.run(["./t"], cwd=t, capture_output=True, text=True, timeout=120)
        self.assertEqual((r.returncode, r.stdout.splitlines()[-1:]), (0, ["ok"]), r.stdout[-1500:] + r.stderr[-2500:])

    def test_no_loop_till_no_event_is_left(self):   # inside an object's own event they're only marked: it never ends (30 Dec)
        for f in H.FW.glob("*.c"):
            self.assertNotRegex(f.read_text(), r"while *\([^;{]*remove_event", f.name)

    def test_wired(self):
        self.assertIn("press_force_arm(t, &TILE_PUSH);", H.func(G, "static void make_tiles(void)\n{"))
        self.assertIn("press_force_arm(s_view, &VIEW_PUSH);", H.func(G, "static void view_show(int i)   //"))
        w = H.func(G, "static void worker(void *arg)")
        self.assertEqual(w.count("kills();"), 2)
        self.assertGreater(w.rindex("kills();"), w.index("card_next()"))
        h = H.func(G, "void gallery_hidden(void)")
        self.assertLess(h.index('out_final("Gallery closed");'), h.index("s_on = false;"))
        self.assertIn("gallery_menu_drop();", H.func(G, "void gallery_call_room(void)"))
        self.assertIn('out_final("asleep");', H.func(G, "void gallery_tick(void)\n{"))
        self.assertIn("!woke_screen && gallery_back()", (H.FW / "main.c").read_text())
        n = (H.FW / "nav.c").read_text()
        self.assertEqual(n.count("gallery_menu_up()"), 2)      # no app is pulled down over the menu, nor by the finger that pushed
        self.assertIn('"gallery_menu.c"', (H.FW / "CMakeLists.txt").read_text())
        hd = H.func((H.FW / "home_drawing.c").read_text(), "void home_drawing_forget(uint32_t id)")
        self.assertIn("if (strcmp(nm, sprites_pal())) folder_gone(nm);", hd)


if __name__ == "__main__":
    unittest.main()
