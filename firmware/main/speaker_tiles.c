// speaker_tiles.c: see speaker_tiles.h
#include "speaker_tiles.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "audio.h"
#include "cam_alert.h"
#include "gesture_physics.h"
#include "haptic.h"
#include "icon_tv.h"
#include "live.h"
#include "music_logic.h"
#include "sonos_parse.h"
#include "ui_backdrop.h"
#include "ui_cache.h"
#include "ui_drag.h"
#include "ui_meas.h"
#include "ui_press.h"
#include "press_force.h"
#include "ui_grow.h"
#include "ui_sheet_pull.h"
#include "ui_slide.h"
#include "use_log.h"

#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"

LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_21);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_17);
LV_FONT_DECLARE(inter_regular_17);

#define TILE_W   186
#define TILE_H   104
#define TILE_GAP 10
#define TILE_R   34
#define BAR_W    268             // the bar over them: every room in the music
#define BAR_H    62
#define BAR_Y    38
#define ROWS_Y   112
#define UNDER    90              // room under the last row
#define TEXT_X   18
#define TEXT_W   (TILE_W - TEXT_X - 12)
#define ICON_CY  27              // the icon's middle
#define NAME_Y   45
#define LINE_H   25              // the name's lines
#define INK      0x1C1016
#define GLASS    36              // white, 14 %
#define UNFILLED 102             // white, 40 %: a room in the music, where its volume doesn't reach
#define TRACK    46              // white, 18 %: the bar's
#define SAY_MS   150             // the held room's name and number go
#define PCT_R    12              // each tile's volume while a finger moves one: a column of its own, in the name's first line, this far from the right edge
#define PCT_D    13              // a digit's place, all alike
#define PCT_S    17              // the sign's
#define PCT_W    (3 * PCT_D + PCT_S)
#define NAME_W   (TILE_W - TEXT_X - PCT_R - PCT_W - 2)   // a name never reaches it, number or none
#define PCT_MS   600             // it stays this long after the finger, then goes as the held room's does

#define GROW_MS  70              // a finger that scrolls grows nothing

// What fills with a volume: white up to w, by its own drawing, and over that a second, dark copy of its words, cut off at w
typedef struct { lv_obj_t *box, *dark; int w; bool mute; char pct[6]; } fill_t;   // pct: its volume as last shown, "": none
typedef struct { lv_obj_t *box, *icon, *name, *line, *icon2, *name2; fill_t f; st_room_t r; bool armed; } tile_t;
static EXT_RAM_BSS_ATTR tile_t s_t[ST_ROOMS];
static EXT_RAM_BSS_ATTR struct { fill_t f; lv_obj_t *n, *n2; int vol, cap; } s_bar;
static const tile_t *s_say_t;
static lv_obj_t *s_say, *s_say_name, *s_say_n;   // which room is held, and its number: in the bar's place, clear of the finger
static EXT_RAM_BSS_ATTR ui_slide_t s_pic;
static EXT_RAM_BSS_ATTR ui_backdrop_t s_bd;
static EXT_RAM_BSS_ATTR struct { int opa; bool live; } s_pct;     // the tiles' numbers: 0 = away; live: a finger moves them. After it they stand: an older answer doesn't pull them back
static lv_obj_t *s_root, *s_list, *s_wait;
static int s_n;
static bool s_up, s_moving;
static lv_timer_t *s_finger;       // while it is up
static EXT_RAM_BSS_ATTR struct {   // the finger, from landing to lifting
    bool down, ends;               // ends: it is at its limit or at 0
    st_way_t way;
    lv_point_t p0;
    int x, scroll, from, now, n;
    tile_t *t;                     // on this one; NULL: the bar, or neither
    bool bar;
    vol_drag_t d;
    int base[ST_ROOMS];
} s_v;
static void way_look(lv_timer_t *timer);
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
static bool fits(const char *s, const lv_font_t *f, int sp, int w, int h)   // whole words only
{
    lv_point_t z;
    char one[64];
    for (const char *p = s; *p; p += strspn(p, " ")) {
        const int n = (int)strcspn(p, " ");
        lv_snprintf(one, sizeof(one), "%.*s", n, p);
        lv_text_get_size(&z, one, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (z.x > w) return false;
        p += n;
    }
    lv_text_get_size(&z, s, f, 0, sp, w, LV_TEXT_FLAG_NONE);
    return z.y <= h;               // (its lines sit closer than the font's own height)
}
// t in at most `lines` lines of w, breaking between words: a step smaller (small) if that takes, cut with an ellipsis only if it still doesn't fit
static void fit_in(lv_obj_t *l, const lv_font_t *f, const lv_font_t *small, int line_h, int lines, int w, const char *t)
{
    char s[64];
    int sp = line_h - lv_font_get_line_height(f);
    lv_snprintf(s, sizeof(s), "%s", t);
    if (small && !fits(s, f, sp, w, lines * line_h - sp)) {
        f = small;
        sp = line_h - lv_font_get_line_height(f);
    }
    for (int k = (int)strlen(s); k > 0 && !fits(s, f, sp, w, lines * line_h - sp);) {
        do k--; while (k > 0 && ((unsigned char)t[k] & 0xC0) == 0x80);
        while (k > 0 && t[k - 1] == ' ') k--;
        lv_snprintf(s, sizeof(s), "%.*s\xE2\x80\xA6", k, t);
    }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_line_space(l, sp, 0);
    lv_obj_set_width(l, w);
    if (strcmp(lv_label_get_text(l), s)) lv_label_set_text(l, s);
}
static void name_in(lv_obj_t *l, const st_room_t *r)
{
    const bool other = r->state == ST_OTHER;   // (no number there, and what it plays takes the second line)
    fit_in(l, &inter_semibold_21, &inter_semibold_17, LINE_H, other ? 1 : 2, other ? TEXT_W : NAME_W, r->name);
}
static void slash(lv_layer_t *l, const lv_area_t *a, uint32_t ink)   // the speaker crossed out
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(ink);
    d.width = 3;
    d.round_start = d.round_end = 1;
    d.p1.x = a->x1 + TEXT_X + 1;   d.p1.y = a->y1 + ICON_CY - 15;     // past the icon at both ends, or it reads as part of it
    d.p2.x = a->x1 + TEXT_X + 31;  d.p2.y = a->y1 + ICON_CY + 15;
    lv_draw_line(l, &d);
}
static void pct_area(const lv_area_t *a, lv_area_t *n)
{
    const int h = lv_font_get_line_height(&inter_semibold_20);
    n->x2 = a->x2 - PCT_R;
    n->x1 = n->x2 - PCT_W + 1;
    n->y1 = a->y1 + NAME_Y + lv_font_get_line_height(&inter_semibold_21) - inter_semibold_21.base_line - (h - inter_semibold_20.base_line);   // on the name's own baseline
    n->y2 = n->y1 + h - 1;
}
// Drawn by the tile itself, no label: a changed number is this one area again, no layout, and the tile's picture (ui_cache.c) stays good
static void pct_draw(lv_layer_t *l, const lv_area_t *a, const char *t, uint32_t ink)
{
    lv_area_t n, c;
    pct_area(a, &n);
    if (!lv_area_intersect(&c, &n, &l->_clip_area)) return;
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = &inter_semibold_20;
    d.color = lv_color_hex(ink);
    d.opa = s_pct.opa;
    static const char G[11][2] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "%" };
    for (int i = (int)strlen(t) - 1, x = n.x2 + 1; i >= 0; i--) {   // each in its own place: a changing digit moves none beside it
        const bool sign = t[i] == '%';
        const int w = sign ? PCT_S : PCT_D;
        c = (lv_area_t){ x -= w, n.y1, x + w - 1, n.y2 };
        d.align = sign ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_CENTER;
        d.text = G[sign ? 10 : t[i] - '0'];
        lv_draw_label(l, &d, &c);
    }
}
static void over(lv_layer_t *l, const lv_area_t *a, const fill_t *f, uint32_t ink)
{
    if (f->mute) slash(l, a, ink);
    if (s_pct.opa && *f->pct) pct_draw(l, a, f->pct, ink);
}
static void fill_cb(lv_event_t *e)
{
    const fill_t *f = lv_event_get_user_data(e);
    const bool post = lv_event_get_code(e) == LV_EVENT_DRAW_POST;
    if (post ? !f->mute && !(s_pct.opa && *f->pct) : !f->w) return;
    lv_layer_t *l = lv_event_get_layer(e);
    const lv_area_t was = l->_clip_area;
    lv_area_t a, part, c;
    lv_obj_get_coords(f->box, &a);
    part = a;
    part.x2 = a.x1 + f->w - 1;
    if (lv_area_intersect(&c, &was, &part)) {
        l->_clip_area = c;
        if (post) over(l, &a, f, INK);
        else {
            lv_draw_rect_dsc_t d;
            lv_draw_rect_dsc_init(&d);
            d.radius = lv_obj_get_style_radius(f->box, 0);
            d.bg_color = lv_color_white();
            lv_draw_rect(l, &d, &a);       // the whole shape, only as far as w: its corners stay its own
        }
    }
    part = (lv_area_t){ a.x1 + f->w, a.y1, a.x2, a.y2 };
    if (post && lv_area_intersect(&c, &was, &part)) { l->_clip_area = c; over(l, &a, f, 0xFFFFFF); }
    l->_clip_area = was;
}
static void fill_make(fill_t *f, lv_obj_t *box)
{
    *f = (fill_t){ .box = box };
    lv_obj_add_event_cb(box, fill_cb, LV_EVENT_DRAW_MAIN_END, f);
    lv_obj_add_event_cb(box, fill_cb, LV_EVENT_DRAW_POST, f);
}
static void fill_to(fill_t *f, int w)      // only the strip between the two is drawn again
{
    if (w == f->w) return;
    lv_area_t a;
    lv_obj_get_coords(f->box, &a);
    const int x = a.x1, lo = LV_MIN(w, f->w), hi = LV_MAX(w, f->w);
    f->w = w;
    if (f->dark) lv_obj_set_width(f->dark, w);
    a.x1 = x + lo - 1;
    a.x2 = x + hi;
    lv_obj_invalidate_area(f->box, &a);
}
static lv_obj_t *dark_in(lv_obj_t *box, int h)
{
    lv_obj_t *o = bare(box);
    lv_obj_set_size(o, 0, h);
    lv_obj_set_pos(o, 0, 0);
    return o;
}
static void ink_of(lv_obj_t *l, uint32_t c) { lv_obj_set_style_text_color(l, lv_color_hex(c), 0); }
static void pct_again(const fill_t *f)
{
    lv_area_t a, n;
    lv_obj_get_coords(f->box, &a);
    pct_area(&a, &n);
    lv_obj_invalidate_area(f->box, &n);
}
static void pct_to(fill_t *f, int v)       // -1: none. Only a number that changed is drawn again
{
    char b[sizeof(f->pct)] = "";
    if (v >= 0) {
        if (!s_pct.live) return;
        lv_snprintf(b, sizeof(b), "%d%%", v > 100 ? 100 : v);
    }
    if (!strcmp(f->pct, b)) return;
    strcpy(f->pct, b);
    if (s_pct.opa) pct_again(f);
}
static void pct_opa(void *o, int32_t v)
{
    (void)o;
    if (v == s_pct.opa) return;
    s_pct.opa = v;
    for (int i = 0; i < s_n; i++) if (*s_t[i].f.pct) pct_again(&s_t[i].f);
}
static void pct_drop(void)                 // at once: the sheet itself moves, or goes
{
    lv_anim_delete(&s_pct, NULL);
    s_pct.live = false;
    pct_opa(NULL, 0);
}
static void volume_look(tile_t *t)         // how far it is filled
{
    const bool in = t->r.state == ST_IN, mute = in && !t->r.guess && t->r.vol == 0;
    if (mute != t->f.mute) { t->f.mute = mute; lv_obj_invalidate(t->box); }
    fill_to(&t->f, in ? st_fill(TILE_W, t->r.vol, t->r.cap) : 0);
    pct_to(&t->f, in && !t->r.guess ? t->r.vol : -1);   // (not known yet: no number)
}
static void look(tile_t *t)        // as its room is now
{
    static const lv_image_dsc_t TV = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = ICON_TV_W, .h = ICON_TV_H, .stride = ICON_TV_W },
                                       .data_size = sizeof(ICON_TV), .data = ICON_TV };
    const bool in = t->r.state == ST_IN, other = t->r.state == ST_OTHER, tv = other && t->r.tv;
    const lv_color_t ink = lv_color_white();
    lv_obj_set_style_bg_opa(t->box, in ? UNFILLED : GLASS, 0);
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
    name_in(t->name, &t->r);
    if (in && !t->f.dark) {
        t->f.dark = dark_in(t->box, TILE_H);
        t->icon2 = text(t->f.dark, &lv_font_montserrat_28, LV_SYMBOL_VOLUME_MAX);
        lv_obj_set_pos(t->icon2, TEXT_X, ICON_CY - lv_font_get_line_height(&lv_font_montserrat_28) / 2);
        t->name2 = text(t->f.dark, &inter_semibold_21, "");
        lv_obj_set_pos(t->name2, TEXT_X, NAME_Y);
        name_in(t->name2, &t->r);
        ink_of(t->icon2, INK);
        ink_of(t->name2, INK);
        lv_obj_set_width(t->f.dark, t->f.w);
    } else if (!in && t->f.dark) { lv_obj_delete(t->f.dark); t->f.dark = NULL; }
    volume_look(t);
    fit_in(t->line, &inter_regular_17, NULL, lv_font_get_line_height(&inter_regular_17), 1, TEXT_W, other ? t->r.line : "");
    if (in == t->armed) {              // a room in the music has nothing to take over: no pop there
        t->armed = !in;
        if (in) press_force_disarm(t->box);
        else press_force_arm(t->box, &TILE_PUSH);
    }
    ui_grow_look(t->box);
}

static void bar_words(lv_obj_t *par, uint32_t ink, lv_obj_t **n)
{
    lv_obj_t *i = text(par, &lv_font_montserrat_28, LV_SYMBOL_VOLUME_MAX);
    lv_obj_t *w = text(par, &inter_semibold_22, "Volume");
    *n = text(par, &inter_semibold_22, "");
    lv_obj_set_pos(i, 20, (BAR_H - lv_font_get_line_height(&lv_font_montserrat_28)) / 2);
    lv_obj_set_pos(w, 62, (BAR_H - lv_font_get_line_height(&inter_semibold_22)) / 2);
    lv_obj_set_pos(*n, BAR_W - 24 - 70, (BAR_H - lv_font_get_line_height(&inter_semibold_22)) / 2);
    lv_obj_set_width(*n, 70);
    lv_obj_set_style_text_align(*n, LV_TEXT_ALIGN_RIGHT, 0);
    ink_of(i, ink);
    ink_of(w, ink);
    ink_of(*n, ink);
}
static lv_obj_t *pill(lv_obj_t *par, lv_opa_t opa)
{
    lv_obj_t *o = bare(par);
    lv_obj_set_size(o, BAR_W, BAR_H);
    lv_obj_set_pos(o, 233 - BAR_W / 2, BAR_Y);
    lv_obj_set_style_radius(o, BAR_H / 2, 0);
    lv_obj_set_style_bg_color(o, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    return o;
}
static void number(lv_obj_t *l, int v)
{
    char b[8] = "";
    if (v >= 0) lv_snprintf(b, sizeof(b), "%d%%", v);
    if (strcmp(lv_label_get_text(l), b)) lv_label_set_text(l, b);
}
static void bar_look(void)
{
    if (!s_bar.f.box) return;
    const int v = s_bar.vol, cap = s_bar.cap;
    fill_to(&s_bar.f, v <= 0 || cap <= 0 ? 0 : v >= cap ? BAR_W : BAR_W * v / cap);
    number(s_bar.n, v);
    number(s_bar.n2, v);
}
static void bar_make(void)
{
    lv_obj_t *box = pill(s_list, TRACK);
    fill_make(&s_bar.f, box);
    bar_words(box, 0xFFFFFF, &s_bar.n);
    s_bar.f.dark = dark_in(box, BAR_H);
    bar_words(s_bar.f.dark, INK, &s_bar.n2);
    bar_look();
}
void speaker_tiles_group(int vol, int cap)
{
    s_bar.vol = vol;
    s_bar.cap = cap;
    bar_look();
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
    pct_drop();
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
    pct_drop();
    memset(&s_bar.f, 0, sizeof(s_bar.f));
    if (s_list) lv_obj_clean(s_list);
    s_wait = NULL;
    s_n = 0;
}
static void gone(void *o)
{
    (void)o;
    ui_meas_end("speakers sheet");
    s_moving = s_up = false;
    if (s_finger) { lv_timer_delete(s_finger); s_finger = NULL; }
    rows_drop();
    if (s_root) lv_obj_delete(s_root);       // all of it goes: a closed sheet keeps nothing (31 Dec)
    s_root = s_list = s_say = NULL;
    s_say_t = NULL;
    ui_backdrop_free(&s_bd);
    memset(&s_bd, 0, sizeof(s_bd));
    s_y = 0;
}
static void slide_to(bool open, float v)
{
    ui_meas_begin("speakers sheet");
    ui_meas_tag(open ? "open" : "close", NULL);
    gp_spring(&s_y, put_y, open ? landed : gone, s_y, open ? 0 : 466, v, UI_SHEET_RESPONSE, UI_SHEET_DAMPING);
    if (!open) gp_spring_leaves(&s_y);
}
static bool pull_can(lv_point_t p) { (void)p; way_look(NULL); return s_v.way <= ST_WAY_LIST && s_v.way != ST_WAY_VOLUME && s_up && !gp_spring_running(&s_y) && lv_obj_get_scroll_y(s_list) <= 0; }   // scrolled down: it scrolls first
static void pull_begin(void)
{
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
    pic_begin("pulled down");
}
static void pull_move(int32_t y) { if (s_up) put_y(NULL, y); }
static void pull_end(bool leaves, float v) { if (s_up) slide_to(!leaves, v); }
static const ui_sheet_pull_t PULL = { UI_SHEET_DOWN, 3, pull_can, pull_begin, pull_move, pull_end, ST_WAY_PX };

// ---- a finger on a tile
static void say_who(const tile_t *t)
{
    if (!s_say) {
        s_say = pill(s_root, LV_OPA_COVER);
        s_say_name = text(s_say, &inter_semibold_22, "");
        s_say_n = text(s_say, &inter_semibold_22, "");
        const int y = (BAR_H - lv_font_get_line_height(&inter_semibold_22)) / 2;
        lv_obj_set_pos(s_say_n, BAR_W - 24 - 70, y);
        lv_obj_set_width(s_say_n, 70);
        lv_obj_set_style_text_align(s_say_n, LV_TEXT_ALIGN_RIGHT, 0);
        ink_of(s_say_name, INK);
        ink_of(s_say_n, INK);
    }
    lv_anim_delete(s_say, NULL);
    lv_obj_set_style_opa(s_say, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_say, LV_OBJ_FLAG_HIDDEN);
    if (s_say_t != t) {
        s_say_t = t;
        fit_in(s_say_name, &inter_semibold_21, &inter_semibold_17, 23, 2, BAR_W - 48 - 70, t->r.name);
        lv_obj_align(s_say_name, LV_ALIGN_LEFT_MID, 24, 0);
    }
    number(s_say_n, t->r.vol);
}
static void say_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, v, 0); }
static void say_gone(lv_anim_t *a) { lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN); }
static void say_over(void)
{
    if (!s_say || lv_obj_has_flag(s_say, LV_OBJ_FLAG_HIDDEN)) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_say);
    lv_anim_set_exec_cb(&a, say_opa);
    lv_anim_set_completed_cb(&a, say_gone);
    lv_anim_set_values(&a, LV_OPA_COVER, 0);
    lv_anim_set_duration(&a, SAY_MS);
    lv_anim_start(&a);
}
static void pct_show(void)
{
    lv_anim_delete(&s_pct, NULL);
    s_pct.live = true;
    for (int i = 0; i < s_n; i++) volume_look(&s_t[i]);
    pct_opa(NULL, LV_OPA_COVER);
}
static void pct_over(void)
{
    s_pct.live = false;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_pct);
    lv_anim_set_exec_cb(&a, pct_opa);
    lv_anim_set_values(&a, LV_OPA_COVER, 0);
    lv_anim_set_delay(&a, PCT_MS);
    lv_anim_set_duration(&a, SAY_MS);
    lv_anim_start(&a);
}
static bool on_it(const lv_obj_t *o, lv_point_t p)
{
    lv_area_t a;
    if (!o) return false;
    lv_obj_get_coords(o, &a);
    return p.x >= a.x1 && p.x <= a.x2 && p.y >= a.y1 && p.y <= a.y2;
}
static void rooms_follow(void)     // the bar moves: each room in proportion, up to its own limit, as the speakers will be asked to
{
    int cap[ST_ROOMS], nv[ST_ROOMS];
    static const bool still[ST_ROOMS];
    for (int i = 0; i < s_n; i++) cap[i] = s_t[i].r.cap;
    sp_vol_group(s_v.base, still, cap, s_n, s_v.now, s_v.from, nv);
    for (int i = 0; i < s_n; i++) if (nv[i] >= 0 && nv[i] != s_t[i].r.vol) { s_t[i].r.vol = nv[i]; volume_look(&s_t[i]); }
}
static void bar_follows(void)      // a room moves: the group's number is its rooms' average
{
    int sum = 0, n = 0;
    for (int i = 0; i < s_n; i++) if (s_t[i].r.state == ST_IN) { if (s_t[i].r.guess) return; sum += s_t[i].r.vol; n++; }
    if (n) { s_bar.vol = (sum + n / 2) / n; bar_look(); }
}
static void hold_over(void)
{
    s_ask->vol(s_v.t ? s_v.t->r.name : "", s_v.now, s_v.from, true);
    use_log("speakers: %s %d -> %d", s_v.t ? "one" : "all", s_v.from, s_v.now);
    say_over();
    pct_over();
    if (s_v.t) ui_meas_end("speakers tile");
    else ui_meas_end("speakers bar");
}
static void hold_begin(lv_point_t p)
{
    const int v = s_v.t ? s_v.t->r.vol : s_bar.vol, cap = s_v.t ? s_v.t->r.cap : s_bar.cap;
    s_v.from = s_v.now = v;
    s_v.x = p.x;                   // counted from here: nothing jumps to the finger
    s_v.ends = v <= 0 || v >= cap;
    for (int i = 0; i < s_n; i++) s_v.base[i] = s_t[i].r.state == ST_IN && !s_t[i].r.guess ? s_t[i].r.vol : -1;
    music_vdrag_begin(&s_v.d, v, cap, esp_timer_get_time() / 1000);
    music_vdrag_even(&s_v.d);
    if (s_v.t) say_who(s_v.t);
    pct_show();
    if (s_v.t) ui_meas_begin("speakers tile");
    else ui_meas_begin("speakers bar");
}
static void hold_move(lv_point_t p)
{
    const int w = s_v.t ? TILE_W : BAR_W, cap = s_v.t ? s_v.t->r.cap : s_bar.cap;
    const int v = music_vdrag_move(&s_v.d, (p.x - s_v.x) * 100.0f / w, esp_timer_get_time() / 1000);
    s_v.x = p.x;
    if (v != s_v.now) {
        s_v.now = v;
        if (s_v.t) { s_v.t->r.vol = v; volume_look(s_v.t); say_who(s_v.t); bar_follows(); }
        else { s_bar.vol = v; bar_look(); rooms_follow(); }
        const bool ends = v <= 0 || v >= cap;
        if (ends && !s_v.ends && !cam_quiet_now() && !audio_incognito()) haptic_click("detent", false);   // one light tick, as the side buttons'
        s_v.ends = ends;
    }
    s_ask->vol(s_v.t ? s_v.t->r.name : "", v, s_v.from, false);
}
static void way_look(lv_timer_t *timer)   // every 10 ms while the sheet is up: which way did the finger go first? Said once, till it lifts
{
    (void)timer;
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in || !s_up) return;
    if (lv_indev_get_state(in) != LV_INDEV_STATE_PRESSED) {
        if (s_v.down && s_v.way == ST_WAY_VOLUME) hold_over();
        s_v.down = false;
        s_v.way = ST_WAY_OPEN;
        return;
    }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (!s_v.down) {
        s_v.down = true;
        s_v.way = s_moving ? ST_WAY_NONE : ST_WAY_OPEN;
        s_v.p0 = p;
        s_v.t = NULL;
        s_v.scroll = lv_obj_get_scroll_y(s_list);
        s_v.bar = on_it(s_bar.f.box, p);
        for (int i = 0; i < s_n && !s_v.bar; i++) if (on_it(s_t[i].box, p)) s_v.t = &s_t[i];
        return;
    }
    if (s_v.way == ST_WAY_VOLUME) { hold_move(p); return; }
    if (s_v.way != ST_WAY_OPEN || s_moving) return;
    s_v.way = st_way(p.x - s_v.p0.x, p.y - s_v.p0.y);
    if (s_v.way == ST_WAY_OPEN || s_v.way == ST_WAY_LIST) return;   // still a tap; or LVGL's scroll, or the pull (ui_sheet_pull)
    const bool can = s_v.bar ? s_bar.vol >= 0 : s_v.t && s_v.t->r.state == ST_IN && !s_v.t->r.guess;
    if (s_v.way == ST_WAY_VOLUME && !can) s_v.way = ST_WAY_NONE;
    s_down = 0;
    ui_grow_drop();
    ui_press_cancel();
    lv_indev_reset(in, NULL);      // no tap, no scroll, no push from here on
    lv_indev_wait_release(in);
    lv_obj_scroll_to_y(s_list, s_v.scroll, LV_ANIM_OFF);
    if (s_v.way == ST_WAY_VOLUME) hold_begin(p);
}
static void act(tile_t *t, st_do_t d)
{
    if (d == ST_JOIN) {
        const bool in = s_ask->join(t->r.name, t->r.state != ST_IN);
        if (in && t->r.state != ST_IN) {     // it comes in at the group's volume, and shows it at once
            t->r.vol = s_bar.vol < t->r.cap ? s_bar.vol : t->r.cap;
            t->r.guess = true;
        }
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
    if (n) bar_make();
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
        fill_make(&t->f, t->box);
        t->name = text(t->box, &inter_semibold_21, "");
        t->line = text(t->box, &inter_regular_17, "");
        lv_obj_set_pos(t->name, TEXT_X, NAME_Y);
        lv_obj_set_pos(t->line, TEXT_X, NAME_Y + LINE_H + 1);
        look(t);
    }
}
static void build(lv_obj_t *over)
{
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
    ui_sheet_pull_add(&PULL);          // (once)
    memset(&s_v, 0, sizeof(s_v));
    s_finger = lv_timer_create(way_look, 10, NULL);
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
        lv_obj_set_style_bg_opa(s_t[i].box, without & 2 ? 0 : s_t[i].r.state == ST_IN ? UNFILLED : GLASS, 0);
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
            const bool same = t->r.state == r[k].state && t->r.tv == r[k].tv && !strcmp(t->r.line, r[k].line);
            t->r = r[k];
            if (same) volume_look(t);
            else look(t);
            break;
        }
}
void speaker_tiles_close(bool slide)
{
    if (!s_up) return;
    if (s_v.way == ST_WAY_VOLUME) { hold_over(); s_v.way = ST_WAY_NONE; }   // under a finger: its last value is sent, then it goes
    if (!slide) { gp_spring_stop(&s_y); gone(NULL); return; }
    if (!s_pic.over) pic_begin("close");
    slide_to(false, 0);
}
bool speaker_tiles_up(void) { return s_up; }
