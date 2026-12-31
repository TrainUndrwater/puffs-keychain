// The thin Sonos card in Messages: 366 x 76 at the column, black, one circle, two lines and the wordmark. One card a request,
// changed in place; while it moves only its circle is drawn again. It asks nobody: music.c's one status word tells it all.
#include "music_ask_card.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "music.h"
#include "nav.h"
#include "live.h"
#include "ui_meas.h"
#include "ui_press.h"
#include "use_log.h"
#include "esp_timer.h"

LV_FONT_DECLARE(inter_semibold_24);
LV_FONT_DECLARE(inter_regular_17);
extern const lv_image_dsc_t sonos_word;

#define W_CARD   366
#define H_CARD   76
#define X_CARD   40
#define D_CIRCLE 54
#define X_CIRCLE 12
#define X_WORDS  (X_CIRCLE + D_CIRCLE + 14)
#define R_WORD   20                     // the wordmark's place from the right
#define TICK_MS  33
#define BARS_MS  30000                  // the bars rest after this: a card left open draws nothing
#define COL_SUB  0xB4B4BA
#define COL_GREY 0x8E8E93

typedef struct {
    lv_obj_t *card, *circle, *main, *sub, *word;
    lv_timer_t *tick;
    unsigned number;
    char asked[128];
    ma_view_t view;
    ma_face_t f;
    uint32_t since, step;               // this view's start; ticks
    int drawn, us;                      // the circle's drawings in it, and what they took
} mac_t;
static lv_obj_t *_Atomic s_card;        // the newest card
static atomic_uint s_card_n;

// ------------------------------------------------------------------ the circle
static void arc(lv_layer_t *l, int cx, int cy, int r, int w, uint32_t col, int from, int to)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center = (lv_point_t){ cx, cy };
    d.radius = (uint16_t)r;
    d.width = w;
    d.color = lv_color_hex(col);
    d.start_angle = from;
    d.end_angle = to;
    d.rounded = 1;
    lv_draw_arc(l, &d);
}
static void bar(lv_layer_t *l, int x, int y, int w, int h, uint32_t col)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(col);
    d.radius = w / 2;
    lv_draw_rect(l, &d, &(lv_area_t){ x, y, x + w - 1, y + h - 1 });
}
static void play(lv_layer_t *l, int cx, int cy, uint32_t col)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(col);
    d.p[0] = (lv_point_precise_t){ cx - 6, cy - 11 };
    d.p[1] = (lv_point_precise_t){ cx + 12, cy };
    d.p[2] = (lv_point_precise_t){ cx - 6, cy + 11 };
    lv_draw_triangle(l, &d);
}
static void circle_draw_now(lv_event_t *e)
{
    mac_t *m = lv_event_get_user_data(e);
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(m->circle, &a);
    int cx = (a.x1 + a.x2 + 1) / 2, cy = (a.y1 + a.y2 + 1) / 2;
    uint32_t col = m->f.grey ? COL_GREY : 0xFFFFFF;
    if (m->f.glyph == MA_G_BARS) {
        static const uint8_t RISE[16] = { 8, 11, 15, 19, 22, 24, 23, 20, 16, 13, 10, 9, 12, 17, 14, 10 };
        for (int i = 0; i < 4; i++) {
            int h = RISE[(m->step / 2 + (uint32_t)i * 5) & 15];
            bar(l, cx - 13 + i * 7, cy - h / 2, 5, h, col);
        }
        return;
    }
    if (m->f.glyph == MA_G_RETRY) {     // most of a circle, and the arrow at its end
        arc(l, cx, cy, 13, 3, col, 320, 250);
        lv_draw_triangle_dsc_t d;
        lv_draw_triangle_dsc_init(&d);
        d.color = lv_color_hex(col);
        d.p[0] = (lv_point_precise_t){ cx + 3, cy - 18 };
        d.p[1] = (lv_point_precise_t){ cx + 3, cy - 5 };
        d.p[2] = (lv_point_precise_t){ cx - 5 + 15, cy - 11 };
        lv_draw_triangle(l, &d);
        return;
    }
    play(l, cx, cy, col);
    if (m->f.glyph == MA_G_RING) {
        int at = (int)(m->step * 12 % 360);
        arc(l, cx, cy, D_CIRCLE / 2 - 1, 3, 0xFFFFFF, at, (at + 90) % 360);
    }
}

static void circle_draw(lv_event_t *e)
{
    mac_t *m = lv_event_get_user_data(e);
    int64_t t0 = esp_timer_get_time();
    circle_draw_now(e);
    m->drawn++;
    m->us += (int)(esp_timer_get_time() - t0);
}

// ------------------------------------------------------------------ what it says
static void words(lv_obj_t *l, const char *t) { if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }
static void show(mac_t *m)
{
    music_ask_t st;
    bool latest = music_ask_status(&st) == m->number && m->number;
    ma_view_t v = ma_view(st, latest, live_busy() && !live_hung());
    char song[96] = "", room[40] = "", zero[48] = "";
    int more = 0;
    if (v == MA_PLAY) { music_ask_song(song, sizeof(song), room, sizeof(room), &more); music_ask_zero(zero, sizeof(zero)); }
    ma_face_t f;
    ma_face(v, st == MUSIC_ASK_SILENT, m->asked, song, room, more, v == MA_PLAY ? zero : v == MA_NOT || v == MA_FIND ? music_ask_why() : "", &f);
    if (v != m->view) {
        static const char *const NAME[] = { "old", "talk", "finding", "playing", "not started", "can't tell", "stopped" };
        int ms = (int)lv_tick_elaps(m->since);
        if (m->drawn) use_log("music card: %s, circle drawn %d times in %d ms, %d us each; now %s", NAME[m->view], m->drawn, ms, m->us / m->drawn, NAME[v]);
        m->view = v; m->since = lv_tick_get(); m->step = 0; m->drawn = m->us = 0;
    }
    if (f.glyph != m->f.glyph || f.grey != m->f.grey) lv_obj_invalidate(m->circle);
    m->f = f;
    words(m->main, f.main);
    words(m->sub, f.sub);
    lv_obj_set_style_text_color(m->main, lv_color_hex(f.grey ? COL_GREY : 0xFFFFFF), 0);
    if (lv_obj_has_flag(m->word, LV_OBJ_FLAG_HIDDEN) != f.wide) {
        if (f.wide) lv_obj_add_flag(m->word, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(m->word, LV_OBJ_FLAG_HIDDEN);
        int w = W_CARD - X_WORDS - R_WORD - (f.wide ? 0 : sonos_word.header.w + 10);
        lv_obj_set_width(m->main, w);
        lv_obj_set_width(m->sub, w);
    }
}
static void tick(lv_timer_t *t)
{
    mac_t *m = lv_timer_get_user_data(t);
    if (m->step++ % 6 == 0) show(m);    // five times a second
    if (!nav_chat_open() || ui_meas_busy() || !lv_obj_is_visible(m->circle)) return;   // a scroll has the frame to itself
    if (m->f.glyph == MA_G_RING || (m->f.glyph == MA_G_BARS && m->step % 2 == 0 && lv_tick_elaps(m->since) < BARS_MS)) lv_obj_invalidate(m->circle);
}
void music_ask_card_look(void)
{
    lv_obj_t *c = atomic_load(&s_card);
    if (c) show(lv_obj_get_user_data(c));
}
lv_obj_t *music_ask_card_last(void) { return atomic_load(&s_card); }
bool music_ask_card_up(void)
{
    music_ask_t st;
    return atomic_load(&s_card) && music_ask_status(&st) == atomic_load(&s_card_n) && nav_chat_open();
}

static void tapped(lv_event_t *e)
{
    mac_t *m = lv_event_get_user_data(e);
    show(m);                            // what it is now, not at the last look
    if (m->f.tap == MA_T_AGAIN) { if (music_ask_again(m->number)) show(m); return; }
    music_ask_open(m->f.tap == MA_T_WAIT ? m->number : 0, m->asked);   // the request goes on whatever happens here
}
static void gone(lv_event_t *e)
{
    mac_t *m = lv_event_get_user_data(e);
    if (lv_event_get_target(e) != m->card) return;
    if (atomic_load(&s_card) == m->card) atomic_store(&s_card, NULL);
    if (m->tick) lv_timer_delete(m->tick);
    heap_caps_free(m);
}

static lv_obj_t *part(lv_obj_t *par, int x, int y, int w, int h, uint32_t bg)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static lv_obj_t *line(lv_obj_t *par, int y, const lv_font_t *font, uint32_t col)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(l, X_WORDS, y);
    lv_obj_set_size(l, W_CARD - X_WORDS - R_WORD - sonos_word.header.w - 10, lv_font_get_line_height(font));
    lv_label_set_text(l, "");
    return l;
}
lv_obj_t *music_ask_card_create(lv_obj_t *parent, unsigned number, const char *asked)
{
    mac_t *m = heap_caps_calloc(1, sizeof(*m), MALLOC_CAP_SPIRAM);
    if (!m) return NULL;
    m->number = number;
    strlcpy(m->asked, asked, sizeof(m->asked));
    m->view = MA_STOPPED;
    lv_obj_t *c = m->card = part(parent, X_CARD, 0, W_CARD, H_CARD, 0);
    lv_obj_set_style_radius(c, 28, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(c, m);
    m->circle = part(c, X_CIRCLE, (H_CARD - D_CIRCLE) / 2, D_CIRCLE, D_CIRCLE, 0x2C2C2E);
    lv_obj_set_style_radius(m->circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(m->circle, circle_draw, LV_EVENT_DRAW_MAIN_END, m);
    int h1 = lv_font_get_line_height(&inter_semibold_24), h2 = lv_font_get_line_height(&inter_regular_17), y = (H_CARD - h1 - h2 - 1) / 2;
    m->main = line(c, y, &inter_semibold_24, 0xFFFFFF);
    m->sub = line(c, y + h1 + 1, &inter_regular_17, COL_SUB);
    m->word = lv_image_create(c);
    lv_image_set_src(m->word, &sonos_word);
    lv_obj_set_style_image_recolor(m->word, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(m->word, LV_OPA_COVER, 0);
    lv_obj_align(m->word, LV_ALIGN_RIGHT_MID, -R_WORD, 0);
    ui_press_add(c);
    lv_obj_add_event_cb(c, tapped, LV_EVENT_CLICKED, m);
    lv_obj_add_event_cb(c, gone, LV_EVENT_DELETE, m);
    show(m);
    if (number) {
        atomic_store(&s_card_n, number);
        atomic_store(&s_card, c);
        m->tick = lv_timer_create(tick, TICK_MS, m);
    }
    return c;
}

// ------------------------------------------------------------------ the ring on Music's play button, the same turn
typedef struct { lv_obj_t *o; lv_timer_t *t; int w; uint32_t col, track, step; } ring_t;
static void ring_draw(lv_event_t *e)
{
    ring_t *r = lv_event_get_user_data(e);
    lv_area_t a;
    lv_obj_get_coords(r->o, &a);
    int cx = (a.x1 + a.x2 + 1) / 2, cy = (a.y1 + a.y2 + 1) / 2, rad = lv_area_get_width(&a) / 2, at = (int)(r->step * 12 % 360);
    lv_layer_t *l = lv_event_get_layer(e);
    arc(l, cx, cy, rad, r->w, r->track, 0, 360);
    arc(l, cx, cy, rad, r->w, r->col, at, (at + 90) % 360);
}
static void ring_tick(lv_timer_t *t) { ring_t *r = lv_timer_get_user_data(t); r->step++; if (lv_obj_is_visible(r->o)) lv_obj_invalidate(r->o); }
static void ring_gone(lv_event_t *e) { ring_t *r = lv_event_get_user_data(e); lv_timer_delete(r->t); heap_caps_free(r); }
lv_obj_t *music_ask_ring(lv_obj_t *on, int d, int w, uint32_t col, uint32_t track)
{
    ring_t *r = heap_caps_calloc(1, sizeof(*r), MALLOC_CAP_SPIRAM);
    if (!r) return NULL;
    lv_obj_t *o = r->o = lv_obj_create(on);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_size(o, d, d);
    lv_obj_center(o);
    r->w = w; r->col = col; r->track = track;
    r->t = lv_timer_create(ring_tick, TICK_MS, r);
    lv_obj_add_event_cb(o, ring_draw, LV_EVENT_DRAW_MAIN, r);
    lv_obj_add_event_cb(o, ring_gone, LV_EVENT_DELETE, r);
    return o;
}
