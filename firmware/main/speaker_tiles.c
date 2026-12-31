// speaker_tiles.c: see speaker_tiles.h
#include "speaker_tiles.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "gesture_physics.h"
#include "icon_tv.h"
#include "live.h"
#include "ui_backdrop.h"
#include "ui_cache.h"
#include "ui_drag.h"
#include "ui_meas.h"
#include "press_force.h"
#include "ui_grow.h"
#include "ui_sheet_pull.h"
#include "ui_slide.h"
#include "use_log.h"

LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_21);
LV_FONT_DECLARE(inter_regular_17);

#define TILE_W   186
#define TILE_H   104
#define TILE_GAP 10
#define TILE_R   34
#define TITLE_Y  36
#define ROWS_Y   76
#define UNDER    90              // room under the last row
#define TEXT_X   18
#define TEXT_W   (TILE_W - TEXT_X - 12)
#define ICON_CY  27              // the icon's middle
#define NAME_Y   45
#define LINE_H   25              // the name's lines
#define INK      0x1C1016
#define GLASS    36              // white, 14 %
#define KEEP_KB  700             // its colours stay for the next open while PSRAM has this much; else they go with it

#define GROW_MS  70              // a finger that scrolls grows nothing

typedef struct { lv_obj_t *box, *icon, *name, *line; st_room_t r; bool armed; } tile_t;
static EXT_RAM_BSS_ATTR tile_t s_t[ST_ROOMS];
static EXT_RAM_BSS_ATTR ui_slide_t s_pic;
static EXT_RAM_BSS_ATTR ui_backdrop_t s_bd;
static lv_obj_t *s_root, *s_list, *s_wait;
static int s_n;
static bool s_up, s_moving;
static int32_t s_y;                // the sheet's, 0..466
static const st_ask_t *s_ask;
static lv_point_t s_p0;           // where the finger landed ...
static int64_t s_down;            // ... and when; 0: nothing to grow (any more)

static bool pushed(lv_obj_t *box, int how);
static void gives(lv_obj_t *box, float size)   // the tile that grew under the finger goes back in
{
    (void)box;
    if (s_up && !s_moving) ui_grow_give(size);
}
static const press_kind_t TILE_PUSH = { .then = pushed, .most = PRESS_MOST, .give = gives };

static lv_obj_t *bare(lv_obj_t *par)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static lv_obj_t *text(lv_obj_t *par, const lv_font_t *f, const char *t)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_label_set_text(l, t);
    return l;
}
// t in at most `lines` lines of TEXT_W: cut with an ellipsis only if it doesn't fit
static void fit(lv_obj_t *l, const lv_font_t *f, int line_h, int lines, const char *t)
{
    char s[64];
    const int sp = line_h - lv_font_get_line_height(f);
    lv_point_t z;
    lv_snprintf(s, sizeof(s), "%s", t);
    for (int k = (int)strlen(s); k > 0;) {
        lv_text_get_size(&z, s, f, 0, sp, TEXT_W, LV_TEXT_FLAG_NONE);
        if (z.y <= lines * line_h - sp) break;   // (its lines sit closer than the font's own height)
        do k--; while (k > 0 && ((unsigned char)t[k] & 0xC0) == 0x80);
        while (k > 0 && t[k - 1] == ' ') k--;
        lv_snprintf(s, sizeof(s), "%.*s\xE2\x80\xA6", k, t);
    }
    lv_obj_set_style_text_line_space(l, sp, 0);
    lv_obj_set_width(l, TEXT_W);
    if (strcmp(lv_label_get_text(l), s)) lv_label_set_text(l, s);
}
static void look(tile_t *t)        // as its room is now
{
    static const lv_image_dsc_t TV = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = ICON_TV_W, .h = ICON_TV_H, .stride = ICON_TV_W },
                                       .data_size = sizeof(ICON_TV), .data = ICON_TV };
    const bool in = t->r.state == ST_IN, other = t->r.state == ST_OTHER, tv = other && t->r.tv;
    const lv_color_t ink = in ? lv_color_hex(INK) : lv_color_white();
    lv_obj_set_style_bg_opa(t->box, in ? LV_OPA_COVER : GLASS, 0);
    if (!t->icon || lv_obj_check_type(t->icon, &lv_image_class) != tv) {
        if (t->icon) lv_obj_delete(t->icon);
        t->icon = tv ? lv_image_create(t->box) : text(t->box, &lv_font_montserrat_28, "");
        lv_obj_remove_flag(t->icon, LV_OBJ_FLAG_CLICKABLE);
        if (tv) lv_image_set_src(t->icon, &TV);
    }
    if (tv) {
        lv_obj_set_style_image_recolor(t->icon, ink, 0);
        lv_obj_set_style_image_recolor_opa(t->icon, LV_OPA_COVER, 0);
        lv_obj_set_pos(t->icon, TEXT_X, ICON_CY - ICON_TV_H / 2);
    } else {
        lv_label_set_text_static(t->icon, other ? LV_SYMBOL_AUDIO : LV_SYMBOL_VOLUME_MAX);
        lv_obj_set_style_text_color(t->icon, ink, 0);
        lv_obj_set_pos(t->icon, TEXT_X, ICON_CY - lv_font_get_line_height(&lv_font_montserrat_28) / 2);
    }
    lv_obj_set_style_text_color(t->name, ink, 0);
    fit(t->name, &inter_semibold_21, LINE_H, other ? 1 : 2, t->r.name);   // (what it plays takes the second line)
    fit(t->line, &inter_regular_17, lv_font_get_line_height(&inter_regular_17), 1, other ? t->r.line : "");
    if (in == t->armed) {              // a room in the music has nothing to take over: no pop there
        t->armed = !in;
        if (in) press_force_disarm(t->box);
        else press_force_arm(t->box, &TILE_PUSH);
    }
    ui_grow_look(t->box);
}

// ---- up and down: one picture of it (ui_slide.h)
static void put_y(void *o, int32_t v)
{
    (void)o;
    s_y = v;
    if (s_root) lv_obj_set_style_translate_y(s_root, v, 0);
}
static void pic_begin(const char *what)   // just before its first step
{
    s_moving = true;
    ui_grow_drop();   // a pressed tile is itself in the picture
    int64_t t0 = esp_timer_get_time();
    int bands = ui_slide_bands(live_busy());
    bool ok = ui_slide_take(&s_pic, s_root, s_root, bands);
    use_log("speakers: %s, %d rooms, %s, %d ms", what, s_n, !ok ? "no picture, live" : bands == 1 ? "one picture" : "in bands", (int)((esp_timer_get_time() - t0) / 1000));
}
static void landed(void *o)
{
    (void)o;
    ui_meas_end("speakers sheet");
    ui_slide_drop(&s_pic);
    s_moving = false;
}
static void rows_drop(void)
{
    ui_slide_drop(&s_pic);
    if (s_list) lv_obj_clean(s_list);
    s_wait = NULL;
    s_n = 0;
}
static void gone(void *o)
{
    (void)o;
    ui_meas_end("speakers sheet");
    s_moving = s_up = false;
    if (s_root) lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    put_y(NULL, 0);
    rows_drop();
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < KEEP_KB * 1024) speaker_tiles_free();
}
static void slide_to(bool open, float v)
{
    ui_meas_begin("speakers sheet");
    ui_meas_tag(open ? "open" : "close", NULL);
    gp_spring(&s_y, put_y, open ? landed : gone, s_y, open ? 0 : 466, v, UI_SHEET_RESPONSE, UI_SHEET_DAMPING);
    if (!open) gp_spring_leaves(&s_y);
}
static bool pull_can(lv_point_t p) { (void)p; return s_up && !gp_spring_running(&s_y) && lv_obj_get_scroll_y(s_list) <= 0; }   // scrolled down: it scrolls first
static void pull_begin(void)
{
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    pic_begin("pulled down");
}
static void pull_move(int32_t y) { if (s_up) put_y(NULL, y); }
static void pull_end(bool leaves, float v) { if (s_up) slide_to(!leaves, v); }
static const ui_sheet_pull_t PULL = { UI_SHEET_DOWN, 3, pull_can, pull_begin, pull_move, pull_end };

// ---- a finger on a tile
static void act(tile_t *t, st_do_t d)
{
    if (d == ST_JOIN) {
        const bool in = s_ask->join(t->r.name, t->r.state != ST_IN);
        t->r.state = in ? ST_IN : ST_QUIET;
        look(t);
    } else if (d == ST_TAKE) {
        s_ask->take(t->r.name);
        speaker_tiles_close(true);
    }
}
static bool pushed(lv_obj_t *box, int how)   // (popped already; lifting is no tap)
{
    (void)how;
    if (s_up && !s_moving) for (int i = 0; i < s_n; i++) if (s_t[i].box == box) { act(&s_t[i], ST_TAKE); return true; }
    return false;
}
static void touch_cb(lv_event_t *e)
{
    tile_t *t = lv_event_get_user_data(e);
    const lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (!in || !s_up || s_moving) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    const int64_t now = esp_timer_get_time() / 1000;
    if (c == LV_EVENT_PRESSED) { s_p0 = p; s_down = now; }
    else if (c == LV_EVENT_PRESSING && s_down && now - s_down >= GROW_MS) { s_down = 0; ui_grow_press(t->box); }
    else if (c == LV_EVENT_PRESS_LOST) { s_down = 0; ui_grow_drop(); }        // it scrolls, pulls or was pushed
    else if (c == LV_EVENT_RELEASED) { s_down = 0; ui_grow_release(); }
    else if (c == LV_EVENT_SHORT_CLICKED) act(t, st_tap(t->r.state, p.x - s_p0.x, p.y - s_p0.y));   // (a scroll or a long rest sends none)
}

static void rows_make(const st_room_t *r, int n)
{
    lv_obj_set_pos(text(s_list, &inter_bold_28, "Speakers"), 0, TITLE_Y);
    lv_obj_align(lv_obj_get_child(s_list, 0), LV_ALIGN_TOP_MID, 0, TITLE_Y);
    s_n = n > ST_ROOMS ? ST_ROOMS : n;
    if (!s_n) {
        s_wait = text(s_list, &inter_regular_17, "Looking for your speakers\xE2\x80\xA6");
        lv_obj_align(s_wait, LV_ALIGN_TOP_MID, 0, 220);
    }
    for (int i = 0; i < s_n; i++) {
        tile_t *t = &s_t[i];
        *t = (tile_t){ .r = r[i], .box = bare(s_list) };
        lv_obj_set_size(t->box, TILE_W, TILE_H);
        lv_obj_set_pos(t->box, 233 - TILE_GAP / 2 - TILE_W + i % 2 * (TILE_W + TILE_GAP), ROWS_Y + i / 2 * (TILE_H + TILE_GAP));
        lv_obj_set_style_radius(t->box, TILE_R, 0);
        lv_obj_set_style_bg_color(t->box, lv_color_white(), 0);
        lv_obj_add_flag(t->box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t->box, touch_cb, LV_EVENT_ALL, t);
        t->name = text(t->box, &inter_semibold_21, "");
        t->line = text(t->box, &inter_regular_17, "");
        lv_obj_set_pos(t->name, TEXT_X, NAME_Y);
        lv_obj_set_pos(t->line, TEXT_X, NAME_Y + LINE_H + 1);
        look(t);
    }
}
static void build(lv_obj_t *over)
{
    if (s_root) { if (lv_obj_get_parent(s_root) != over) lv_obj_set_parent(s_root, over); return; }
    s_root = bare(over);
    lv_obj_set_size(s_root, 466, 466);
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);   // touches stop here
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    ui_backdrop_create(&s_bd, s_root, 466);
    s_list = bare(s_root);
    lv_obj_set_size(s_list, 466, 466);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(s_list, UNDER, 0);
    ui_scroll_rubber(s_list);
    ui_meas_scroll(s_list, "speakers scroll");
    ui_cache_list(s_list);             // a tile's icon and words are drawn once and then copied: they were three quarters of a frame (30 Dec: 18 fps)
    ui_cache_only(s_list, true);       // (pictures are off elsewhere in this build)
    ui_sheet_pull_add(&PULL);
}
void speaker_tiles_open(lv_obj_t *over, const uint32_t col[3], const st_room_t *r, int n, const st_ask_t *ask)
{
    if (s_up) return;
    build(over);
    s_ask = ask;
    s_up = true;
    const uint32_t c[3] = { st_dark(col[0]), st_dark(col[1]), st_dark(col[2]) };
    int64_t t0 = esp_timer_get_time();
    const bool bands = ui_backdrop_set(&s_bd, c[0], c[1], c[2], UI_SLIDE_FLOOR_KB * 1024 + 450 * 1024);   // once a song; no room: one colour
    lv_obj_set_style_bg_color(s_root, lv_color_hex(c[2]), 0);
    if (bands) lv_obj_remove_flag(s_bd.box, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_bd.box, LV_OBJ_FLAG_HIDDEN);
    rows_make(r, n);
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    lv_obj_move_foreground(s_root);
    put_y(NULL, 466);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(s_root);
    use_log("speakers: made in %d ms%s", (int)((esp_timer_get_time() - t0) / 1000), bands ? "" : ", one colour");
    pic_begin("open");
    slide_to(true, 0);
}
void speaker_tiles_cost(int without)
{
    for (int i = 0; i < s_n; i++) {
        lv_obj_t *o[] = { s_t[i].icon, s_t[i].name, s_t[i].line };
        for (int k = 0; k < 3; k++) lv_obj_set_flag(o[k], LV_OBJ_FLAG_HIDDEN, without & 1);
        lv_obj_set_style_bg_opa(s_t[i].box, without & 2 ? 0 : s_t[i].r.state == ST_IN ? LV_OPA_COVER : GLASS, 0);
    }
    lv_obj_set_flag(s_bd.box, LV_OBJ_FLAG_HIDDEN, without & 4);
}
void speaker_tiles_set(const st_room_t *r, int n)
{
    if (!s_up) return;
    if (!s_n && n && !gp_spring_running(&s_y)) {   // it was empty: the speakers have answered
        rows_drop();
        rows_make(r, n);
        return;
    }
    for (int i = 0; i < s_n; i++)
        for (int k = 0; k < n; k++) {
            tile_t *t = &s_t[i];
            if (strcmp(t->r.name, r[k].name)) continue;
            if (t->r.state == r[k].state && t->r.tv == r[k].tv && !strcmp(t->r.line, r[k].line)) break;
            t->r = r[k];
            look(t);
            break;
        }
}
void speaker_tiles_close(bool slide)
{
    if (!s_up) return;
    if (!slide) { gp_spring_stop(&s_y); gone(NULL); return; }
    if (!s_pic.over) pic_begin("close");
    slide_to(false, 0);
}
bool speaker_tiles_up(void) { return s_up; }
void speaker_tiles_free(void)
{
    if (s_bd.box) lv_obj_add_flag(s_bd.box, LV_OBJ_FLAG_HIDDEN);
    ui_backdrop_free(&s_bd);
}
