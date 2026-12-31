// status_bubble.c: see status_bubble.h
#include "status_bubble.h"
#include <string.h>
#include "gesture_physics.h"
#include "ui_grow.h"
#include "src/core/lv_obj_event_private.h"   // the hit test's point and answer

LV_FONT_DECLARE(inter_semibold_17);
#define FILL     61                // white, 24 %
#define EDGE     86                // 1.5 px of white at 45 %, as 2 px of the same light
#define EDGE_W   2                 // (it takes the lines in with it)

static lv_obj_t *bare(lv_obj_t *par)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static void show(lv_obj_t *o, bool on)
{
    if (on != lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static lv_obj_t *text(lv_obj_t *par, const lv_font_t *f, const char *t)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_label_set_text(l, t);
    return l;
}
int sb_text_w(const char *t)
{
    lv_point_t z;
    lv_text_get_size(&z, t, &inter_semibold_17, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return z.x;
}
static const char *sign(ui_bar_t what)
{
    switch (what) {
    case UI_BAR_UPDATING: return LV_SYMBOL_DOWNLOAD;
    case UI_BAR_DRAWING:  return LV_SYMBOL_EDIT;
    case UI_BAR_MUSIC:    return LV_SYMBOL_AUDIO;
    case UI_BAR_LOW:      return LV_SYMBOL_BATTERY_EMPTY;
    case UI_BAR_NOTHING:  break;
    }
    return "";
}
lv_obj_t *sb_icon(lv_obj_t *parent, ui_bar_t what)
{
    lv_obj_t *o = bare(parent);
    lv_obj_set_size(o, SB_ICON, SB_ICON);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(sb_colour(what)), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_center(text(o, &lv_font_montserrat_14, sign(what)));
    return o;
}

// ---- Music's
static int glyph_w(lv_obj_t *l)
{
    lv_point_t z;
    lv_text_get_size(&z, lv_label_get_text(l), lv_obj_get_style_text_font(l, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return z.x;
}
#define LINE_Y(at) ((at) - SB_LINE / 2 - 1 - EDGE_W)   // its top, from its middle
static lv_obj_t *line(lv_obj_t *par, int mid, int gap)
{
    lv_obj_t *r = bare(par);
    lv_obj_set_size(r, LV_SIZE_CONTENT, SB_LINE);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, gap, 0);
    lv_obj_align(r, LV_ALIGN_TOP_MID, -2, LINE_Y(mid));   // (-2: less room at its left than at its right)
    return r;
}
static void size_put(sb_music_t *b, int w, int h)
{
    const int v = sb_grown(h);
    lv_obj_set_size(b->box, w, h);
    lv_obj_set_pos(b->box, SB_C - w / 2, SB_TOP);
    lv_obj_set_style_radius(b->box, sb_mid(SB_ALONE.round, SB_SAID.round, v), 0);
    lv_obj_align(b->rooms, LV_ALIGN_TOP_MID, -2, LINE_Y(sb_mid(SB_ALONE_AT, SB_ROOMS_AT, v)));
    lv_obj_set_style_opa(b->say, v < 400 ? 0 : (v - 400) * 255 / 600, 0);   // its words come as the speakers leave their row
}
static void grow_apply(void *o, int32_t v)
{
    sb_music_t *b = o;
    if (v < 0) v = 0;
    if (v > 1000) v = 1000;
    size_put(b, sb_mid(b->w0, b->w1, v), sb_mid(b->h0, b->h1, v));
}
static void grow_done(void *o)
{
    sb_music_t *b = o;
    size_put(b, b->w1, b->h1);
    if (!b->what) show(b->say, false);
}
static void size_to(sb_music_t *b, bool grow)   // as big as what it says
{
    const sb_size_t *s = b->what ? &SB_SAID : &SB_ALONE;
    const bool x = !lv_obj_has_flag(b->rooms_x, LV_OBJ_FLAG_HIDDEN);
    int w = glyph_w(b->rooms_icon) + glyph_w(b->rooms_l) + glyph_w(lv_obj_get_child(b->rooms, -1)) + 2 * SB_ROOM_GAP + (x ? glyph_w(b->rooms_x) + 1 : 0);
    if (b->what) w = LV_MAX(w, SB_ICON + SB_GAP + glyph_w(b->say_l));
    w += s->left + s->right;
    if (b->what && b->h1 == s->h && b->w1 > w) w = b->w1;   // other words in it: no smaller till it closes
    if (w == b->w1 && s->h == b->h1) return;
    const bool going = gp_spring_running(b);
    b->w0 = lv_obj_get_style_width(b->box, 0);
    b->h0 = lv_obj_get_style_height(b->box, 0);
    b->w1 = w;
    b->h1 = s->h;
    if (grow || going) ui_grow_spring(b, grow_apply, grow_done, 0, 1000);
    else grow_done(b);
}
static void hit_cb(lv_event_t *e)              // its own shape: what's round it is the volume ring's
{
    lv_hit_test_info_t *i = lv_event_get_hit_test_info(e);
    i->res = sb_music_has(lv_event_get_user_data(e), i->point->x, i->point->y);
}
bool sb_music_has(const sb_music_t *b, int x, int y)
{
    if (!b->box) return false;
    lv_area_t a;
    lv_obj_get_coords(b->box, &a);
    return sb_takes(lv_area_get_width(&a), lv_area_get_height(&a), lv_obj_get_style_radius(b->box, 0), x - a.x1, y - a.y1);
}
static void gone_cb(lv_event_t *e)
{
    sb_music_t *b = lv_event_get_user_data(e);
    if (lv_event_get_target_obj(e) != b->box) return;
    gp_spring_stop(b);
    b->box = NULL;
}
void sb_music_build(sb_music_t *b, lv_obj_t *page)
{
    *b = (sb_music_t){ .what = UI_BAR_NOTHING };
    b->box = bare(page);
    lv_obj_set_style_bg_color(b->box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b->box, FILL, 0);
    lv_obj_set_style_border_color(b->box, lv_color_white(), 0);
    lv_obj_set_style_border_opa(b->box, EDGE, 0);
    lv_obj_set_style_border_width(b->box, EDGE_W, 0);
    lv_obj_add_flag(b->box, LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_set_ext_click_area(b->box, SB_SAID.h - SB_ALONE.h);   // (hit_cb says which of it)
    lv_obj_add_event_cb(b->box, hit_cb, LV_EVENT_HIT_TEST, b);
    lv_obj_add_event_cb(b->box, gone_cb, LV_EVENT_DELETE, b);
    b->say = line(b->box, SB_SAY_AT, SB_GAP);
    b->say_l = text(b->say, &inter_semibold_17, "");
    show(b->say, false);
    b->rooms = line(b->box, SB_ALONE_AT, SB_ROOM_GAP);
    b->rooms_icon = text(b->rooms, &lv_font_montserrat_20, LV_SYMBOL_VOLUME_MAX);
    b->rooms_x = text(b->rooms, &lv_font_montserrat_14, LV_SYMBOL_CLOSE);   // at 0: the speaker crossed out
    lv_obj_set_style_margin_left(b->rooms_x, 1 - SB_ROOM_GAP, 0);
    show(b->rooms_x, false);
    b->rooms_l = text(b->rooms, &inter_semibold_17, "Speakers");
    text(b->rooms, &lv_font_montserrat_16, LV_SYMBOL_DOWN);                 // it opens the Speakers sheet
    size_to(b, false);
}
static char s_first[40], s_second[40];         // as last told: laid out again as the room for them changes
static int s_count;
static void rooms_put(sb_music_t *b, bool grow)
{
    char t[96];
    const sb_size_t *s = b->what ? &SB_SAID : &SB_ALONE;
    const bool x = !lv_obj_has_flag(b->rooms_x, LV_OBJ_FLAG_HIDDEN);
    const int most = s->most - s->left - s->right - glyph_w(b->rooms_icon) - glyph_w(lv_obj_get_child(b->rooms, -1)) - 2 * SB_ROOM_GAP - (x ? glyph_w(b->rooms_x) + 1 : 0);
    sb_rooms(s_first, s_second, s_count, most, sb_text_w, t, sizeof(t));
    if (strcmp(lv_label_get_text(b->rooms_l), t)) lv_label_set_text(b->rooms_l, t);
    size_to(b, grow);
}
void sb_music_zero(sb_music_t *b, bool zero)
{
    if (zero != lv_obj_has_flag(b->rooms_x, LV_OBJ_FLAG_HIDDEN)) return;
    lv_label_set_text(b->rooms_icon, zero ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX);
    show(b->rooms_x, zero);
    rooms_put(b, false);
}
void sb_music_rooms(sb_music_t *b, const char *first, const char *second, int count)
{
    lv_snprintf(s_first, sizeof(s_first), "%s", first ? first : "");
    lv_snprintf(s_second, sizeof(s_second), "%s", second ? second : "");
    s_count = count;
    rooms_put(b, false);
}
void sb_music_say(sb_music_t *b, ui_bar_t what, const char *ways, bool grow)
{
    if ((int)what == b->what && !strcmp(ways, b->words)) return;
    if (what) {                                // (nothing any more: the old words go as it closes over them)
        char t[64];
        if (b->say_icon) lv_obj_delete(b->say_icon);
        b->say_icon = sb_icon(b->say, what);
        lv_obj_move_to_index(b->say_icon, 0);
        sb_say(ways, SB_SAID.most - SB_SAID.left - SB_SAID.right - SB_ICON - SB_GAP, sb_text_w, t, sizeof(t));
        lv_label_set_text(b->say_l, t);
        show(b->say, true);
    }
    b->what = what;
    lv_snprintf(b->words, sizeof(b->words), "%s", ways);
    rooms_put(b, grow);
}
