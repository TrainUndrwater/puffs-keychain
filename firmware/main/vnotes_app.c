// vnotes_app.c: see vnotes_app.h. LVGL side only: files, the Mac and the speaker are vnotes.c's, the recorder audio.c's.
#include "ui_gone.h"
#include "vnotes_app.h"
#include "vnotes.h"
#include "audio.h"
#include "cam_alert.h"
#include "live.h"
#include "nav.h"
#include "note_icons.h"
#include "sprites.h"
#include "storage.h"
#include "talk.h"
#include "ui_backdrop.h"
#include "ui_card.h"
#include "ui_drag.h"
#include "ui_meas.h"   // the tear meter's scroll lines (27 Dec)
#include "ui_press.h"
#include "ui_status.h"
#include "use_log.h"
#include "watch.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"

LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_62_clock);
LV_FONT_DECLARE(inter_semibold_85_clock);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_24);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_17);
LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_regular_23);
LV_FONT_DECLARE(inter_regular_21);

#define C_WHITE  0xFFFFFF
#define C_GREY   0xA8A8AE
#define C_CARD   0x242428
#define C_REC    0xFF3B30
#define C_GREEN  0x30B14F
#define SCR      466
#define SLIDE_MS 280
#define SAVED_MS 1200
#define WHY_MS   3500        // Saved with something to read, or not saved
#define DIM_MS   20000       // no touch this long while recording: the screen goes dark
#define BAR_MS   85          // a new bar in the live wave
#define BAR_W    5
#define BAR_STEP 9
#define WAVE_X   325         // the newest bar's left edge; the red line is just past it
#define WAVE_H   140
#define LIVE_BARS 40
#define ASK_WAIT_MS 8000     // the answer to "take a voice note" is heard out, this long at most
#define ASK_DROP_MS 20000

typedef enum { V_LIST, V_NOTE, V_REC, V_SAVED } view_t;
static view_t s_view;
static lv_obj_t *s_panel, *s_list_pg, *s_list_bg, *s_list, *s_note_pg, *s_rec_pg;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void show(lv_obj_t *o, bool on)
{
    if (!o || on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static lv_obj_t *plain(lv_obj_t *p, int w, int h)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, t);
    return l;
}
static lv_obj_t *wrapped(lv_obj_t *p, const lv_font_t *f, uint32_t col, const char *t, int w)
{
    lv_obj_t *l = label(p, f, col, t);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w);
    return l;
}
static void set_text(lv_obj_t *l, const char *t) { if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }
static void fill(lv_obj_t *o, uint32_t col, int r)
{
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, r, 0);
}
static lv_obj_t *glyph(lv_obj_t *p, const lv_image_dsc_t *src, uint32_t col)
{
    lv_obj_t *i = lv_image_create(p);
    lv_image_set_src(i, src);
    lv_obj_set_style_image_recolor(i, lv_color_hex(col), 0);
    lv_obj_set_style_image_recolor_opa(i, LV_OPA_COVER, 0);
    lv_obj_center(i);
    return i;
}
static lv_obj_t *round_btn(lv_obj_t *p, int d, uint32_t col, lv_event_cb_t cb)   // col 0: no disc
{
    lv_obj_t *b = plain(p, d, d);
    if (col) fill(b, col, LV_RADIUS_CIRCLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    ui_press_add(b);
    return b;
}

// ---------------------------------------------------------------- pages sliding in and out
static void x_exec(void *o, int32_t v)
{
    lv_obj_set_style_translate_x(o, v, 0);
    lv_obj_set_style_translate_x(s_list_pg, -140 + v * 140 / SCR, 0);   // as Settings under Haptics
}
static void y_exec(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void slid(lv_anim_t *a)   // at rest: only the page that shows is drawn
{
    ui_meas_end("notes slide");
    (void)a;
    show(s_list_pg, s_view == V_LIST);
    show(s_note_pg, s_view == V_NOTE);
    show(s_rec_pg, s_view == V_REC || s_view == V_SAVED);
    lv_obj_set_style_translate_x(s_list_pg, 0, 0);
    if (s_view != V_NOTE) lv_obj_clean(s_note_pg);
}
static void slide(lv_obj_t *o, bool sideways, bool in)
{
    lv_anim_delete(o, NULL);
    show(o, true);
    if (sideways) show(s_list_pg, true);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, sideways ? x_exec : y_exec);
    lv_anim_set_values(&a, in ? SCR : 0, in ? 0 : SCR);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, slid);
    ui_meas_begin("notes slide");   // the player or the recorder in and out (tear meter, 27 Dec)
    ui_meas_tag(o == s_note_pg ? "player" : "page", in ? "in" : "out");
    lv_anim_start(&a);
}
static void view_now(view_t v)   // no slide: the app itself is sliding, or nobody is looking
{
    s_view = v;
    lv_anim_delete(s_note_pg, NULL);
    lv_anim_delete(s_rec_pg, NULL);
    lv_obj_set_style_translate_x(s_note_pg, 0, 0);
    lv_obj_set_style_translate_y(s_rec_pg, 0, 0);
    slid(NULL);
}

// ---------------------------------------------------------------- a note as a card

static void card_set(lv_obj_t *c, const vn_item_t *it)
{
    char len[16], when[40], meta[72];
    vn_dur(len, sizeof(len), it->secs);
    vn_when(when, sizeof(when), (time_t)it->at, time(NULL));
    vn_meta(meta, sizeof(meta), it->state, when, it->left);
    ui_card_set_top(c, "", len);
    ui_card_set_main(c, it->title[0] ? it->title : it->state == VN_EMPTY ? "Voice note" : "New voice note");
    ui_card_set_sub(c, meta);
    lv_obj_t *sub = ui_card_sub_label(c), *spin = lv_obj_get_child(sub, 0);
    bool busy = it->state == VN_WRITING;
    if (busy && !spin) {
        spin = lv_spinner_create(sub);
        lv_obj_remove_style_all(spin);
        lv_obj_set_size(spin, 16, 16);
        lv_obj_set_style_arc_width(spin, 3, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(spin, lv_color_hex(C_WHITE), LV_PART_INDICATOR);
        lv_obj_remove_flag(spin, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(spin, LV_ALIGN_LEFT_MID, -25, 0);
    } else if (!busy && spin) lv_obj_delete(spin);
    lv_obj_set_style_pad_left(sub, busy ? 25 : 0, 0);
}

static vn_item_t *items(int *n)   // the store's list as last read here
{
    static EXT_RAM_BSS_ATTR vn_item_t it[VN_MAX];
    static uint32_t rev;
    static int count = -1;
    uint32_t r = vnotes_rev();
    if (count < 0 || r != rev) { rev = r; count = vnotes_list(it, VN_MAX); }
    *n = count;
    return it;
}
static const vn_item_t *item(const char *id)
{
    int n;
    vn_item_t *it = items(&n);
    for (int i = 0; i < n; i++) if (!strcmp(it[i].id, id)) return &it[i];
    return NULL;
}

// The cards up in Messages that still follow their note: the newest few
#define CHAT_CARDS 4
static struct { lv_obj_t *o; char id[VN_ID_MAX]; } s_cc[CHAT_CARDS];
static void open_note(const char *id);
static void chat_card_gone(lv_event_t *e) { for (int i = 0; i < CHAT_CARDS; i++) if (s_cc[i].o == lv_event_get_target(e)) s_cc[i].o = NULL; }
static void chat_card_cb(lv_event_t *e)
{
    lv_obj_t *c = lv_event_get_target(e);
    for (int i = 0; i < CHAT_CARDS; i++)
        if (s_cc[i].o == c) { nav_notes_open(); if (s_view == V_LIST) open_note(s_cc[i].id); return; }
}
lv_obj_t *vnapp_card(lv_obj_t *parent, const char *id, int w)
{
    lv_obj_t *c = ui_card_create(parent, w);
    lv_obj_set_style_margin_bottom(c, 0, 0);
    ui_card_set_lead(c, 20);
    const vn_item_t *it = item(id);
    vn_item_t blank = { .state = VN_SAVED };
    card_set(c, it ? it : &blank);
    memmove(&s_cc[1], &s_cc[0], sizeof(s_cc) - sizeof(s_cc[0]));
    s_cc[0].o = c;
    snprintf(s_cc[0].id, sizeof(s_cc[0].id), "%s", id);
    lv_obj_add_event_cb(c, chat_card_gone, LV_EVENT_DELETE, NULL);
    ui_press_add_then(c, chat_card_cb, NULL);
    return c;
}

// ---------------------------------------------------------------- the list
static EXT_RAM_BSS_ATTR vn_item_t s_on[VN_MAX];   // what the cards show
static int s_on_n = -1, s_on_day = -1;
static lv_obj_t *s_empty;

static void card_cb(lv_event_t *e)
{
    int i = lv_obj_get_index(lv_event_get_target(e)) - 1;   // after the title
    if (i >= 0 && i < s_on_n && s_view == V_LIST) open_note(s_on[i].id);
}
static void list_fill(void)
{
    if (!s_list || !vnotes_listed()) return;
    int n;
    vn_item_t *it = items(&n);
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    bool day = s_on_day != tm.tm_yday;   // "Today" moved on
    bool same = n == s_on_n;
    for (int i = 0; same && i < n; i++) same = !strcmp(it[i].id, s_on[i].id);
    if (!same) {   // cards already there are used again, in order; only what's missing is made
        int have = (int)lv_obj_get_child_count(s_list) - 1;
        for (; have < n; have++) {
            lv_obj_t *c = ui_card_create(s_list, 386);
            lv_obj_set_style_margin_bottom(c, 0, 0);
            ui_card_set_lead(c, 20);
            ui_press_add_then(c, card_cb, NULL);
        }
        for (; have > n; have--) lv_obj_delete(lv_obj_get_child(s_list, have));
    }
    for (int i = 0; i < n; i++)
        if (!same || day || memcmp(&it[i], &s_on[i], sizeof(it[i]))) card_set(lv_obj_get_child(s_list, i + 1), &it[i]);
    memcpy(s_on, it, n * sizeof(*it));
    s_on_n = n;
    s_on_day = tm.tm_yday;
    show(s_empty, n == 0);
}

static void record_cb(lv_event_t *e);
static void list_build(void)
{
    s_list_pg = plain(s_panel, SCR, SCR);
    s_list_bg = ui_backdrop_create(nav_chat_bands(), s_list_pg, SCR);   // Messages' and the drawer's own bands
    nav_chat_bands_view(s_list_bg);   // one showing keeps the bands (freed while none does: 27 Dec)
    s_list = plain(s_list_pg, SCR, SCR);
    lv_obj_add_flag(s_list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    ui_meas_scroll(s_list, "notes list scroll");   // tear meter (27 Dec)
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_top(s_list, UI_SHEET_TOP, 0);
    lv_obj_set_style_pad_bottom(s_list, 150, 0);
    lv_obj_set_style_pad_row(s_list, UI_CARD_GAP, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_page_follow(s_list);
    ui_sheet_title(label(s_list, &inter_bold_28, C_WHITE, "Voice notes"));
    s_empty = plain(s_list_pg, 340, 90);
    lv_obj_align(s_empty, LV_ALIGN_CENTER, 0, -20);
    lv_obj_align(label(s_empty, &inter_semibold_26, C_WHITE, "No voice notes yet"), LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_align(label(s_empty, &inter_regular_23, 0xC4C4C9, "Tap the red button to record"), LV_ALIGN_TOP_MID, 0, 40);
    show(s_empty, false);
    // the cards fade out under the button
    lv_obj_t *fade = plain(s_list_pg, SCR, 130);
    lv_obj_align(fade, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(fade, lv_color_hex(PUFFS_PURPLE_B), 0);
    lv_obj_set_style_bg_grad_color(fade, lv_color_hex(PUFFS_PURPLE_B), 0);
    lv_obj_set_style_bg_grad_dir(fade, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(fade, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(fade, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_stop(fade, 190, 0);
    lv_obj_set_style_bg_opa(fade, LV_OPA_COVER, 0);
    lv_obj_t *b = round_btn(s_list_pg, 80, 0, record_cb);
    lv_obj_set_pos(b, 193, 362);
    lv_obj_set_style_border_width(b, 4, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(C_WHITE), 0);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_t *dot = plain(b, 62, 62);
    fill(dot, C_REC, LV_RADIUS_CIRCLE);
    lv_obj_center(dot);
}

// ---------------------------------------------------------------- a note's page
static vn_note_t *s_note;                       // the page's words
static EXT_RAM_BSS_ATTR char s_note_id[VN_ID_MAX];
static lv_obj_t *s_scrub, *s_pos, *s_play_icon;
static uint32_t s_at_ms;                        // where it plays from
static bool s_was_playing;

static void note_drop(void)
{
    vnotes_play_stop();
    vnotes_open("");
    vnotes_free(s_note);
    s_note = NULL;
    s_note_id[0] = 0;
    s_scrub = s_pos = s_play_icon = NULL;
    s_was_playing = false;
}
static uint32_t note_ms(void) { return s_note && s_note->it.secs ? s_note->it.secs * 1000 : 1000; }
#define SCRUB_W (VN_BARS * 8 - 4)
static void scrub_draw(lv_event_t *e)
{
    if (!s_note) return;
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target(e), &o);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = 2;
    for (int i = 0; i < VN_BARS; i++) {
        int h = 6 + s_note->bars[i] * 80 / 100, y = o.y1 + (92 - h) / 2;
        d.bg_color = lv_color_hex((uint64_t)i * note_ms() < (uint64_t)s_at_ms * VN_BARS ? C_WHITE : 0x6B6B71);
        lv_draw_rect(lv_event_get_layer(e), &d, &(lv_area_t){ o.x1 + i * 8, y, o.x1 + i * 8 + 3, y + h - 1 });
    }
}
static void pos_show(void)
{
    if (!s_pos) return;
    static int bar;
    char b[16];
    vn_dur(b, sizeof(b), s_at_ms / 1000);
    set_text(s_pos, b);
    int k = (int)((uint64_t)s_at_ms * VN_BARS / note_ms());
    if (k != bar) { bar = k; lv_obj_invalidate(s_scrub); }
}
static void play_from(uint32_t ms)
{
    uint32_t end = note_ms();
    s_at_ms = ms < end ? ms : end - 1;
    lv_obj_invalidate(s_scrub);
    pos_show();
}
static void play_cb(lv_event_t *e)
{
    (void)e;
    if (!s_note) return;
    if (vnotes_playing()) { vnotes_play_stop(); s_at_ms = vnotes_play_ms(); return; }
    if (audio_incognito()) { nav_toast("Silent is on"); return; }
    if (!vnotes_play(s_note->it.id, s_at_ms)) nav_toast("Not while Puffs is talking");
}
static void jump(int32_t by)
{
    if (!s_note) return;
    bool on = vnotes_playing();
    int64_t at = (int64_t)(on ? vnotes_play_ms() : s_at_ms) + by;
    play_from(at > 0 ? (uint32_t)at : 0);
    if (on) vnotes_play(s_note->it.id, s_at_ms);
}
static void back_cb(lv_event_t *e) { (void)e; jump(-15000); }
static void fwd_cb(lv_event_t *e) { (void)e; jump(15000); }
static void scrub_cb(lv_event_t *e)   // a tap on the wave goes there
{
    lv_area_t o;
    lv_point_t p;
    lv_obj_get_coords(lv_event_get_target(e), &o);
    lv_indev_get_point(lv_indev_active(), &p);
    int x = LV_CLAMP(0, p.x - o.x1, SCRUB_W - 1);
    jump((int32_t)((int64_t)x * note_ms() / SCRUB_W) - (int32_t)(vnotes_playing() ? vnotes_play_ms() : s_at_ms));
}

static void todo_paint(lv_obj_t *row, bool done)
{
    lv_obj_t *ring = lv_obj_get_child(row, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(done ? 0x30D158 : 0x8E8E93), 0);
    lv_obj_set_style_bg_opa(ring, done ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(row, 1), lv_color_hex(done ? 0x8E8E93 : 0xDCDCE0), 0);
}
static void todo_cb(lv_event_t *e)
{
    lv_obj_t *row = lv_event_get_target(e);
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_note || i >= s_note->todos) return;
    s_note->done[i] = !s_note->done[i];
    todo_paint(row, s_note->done[i]);
    vnotes_tick_todo(s_note->it.id, i, s_note->done[i]);
}

static lv_obj_t *section(lv_obj_t *p, const char *head)
{
    lv_obj_t *s = plain(p, 366, LV_SIZE_CONTENT);
    fill(s, C_CARD, 28);
    lv_obj_set_style_pad_hor(s, 22, 0);
    lv_obj_set_style_pad_ver(s, 18, 0);
    lv_obj_set_style_pad_row(s, 8, 0);
    lv_obj_set_style_margin_bottom(s, 12, 0);
    lv_obj_set_flex_flow(s, LV_FLEX_FLOW_COLUMN);
    label(s, &inter_semibold_24, C_WHITE, head);
    return s;
}
static void words(lv_obj_t *s, const char *t)
{
    lv_obj_t *l = wrapped(s, &inter_regular_23, 0xDCDCE0, t, 322);
    lv_obj_set_style_text_line_space(l, 4, 0);
}
static void note_fill(const vn_item_t *it)   // s_note may still be on its way: the title and the date are already known
{
    int32_t y = lv_obj_get_scroll_y(s_note_pg);
    lv_obj_clean(s_note_pg);
    char b[48];
    const char *title = it->title[0] ? it->title : it->state == VN_EMPTY ? "Voice note" : "New voice note";
    lv_obj_t *t = wrapped(s_note_pg, &inter_bold_28, C_WHITE, title, 340);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    vn_when(b, sizeof(b), (time_t)it->at, time(NULL));
    lv_obj_set_style_margin_top(label(s_note_pg, &inter_regular_21, C_GREY, b), 4, 0);
    s_scrub = s_pos = s_play_icon = NULL;
    if (!s_note) return;
    if (s_note->audio) {
        s_scrub = plain(s_note_pg, SCRUB_W, 92);
        lv_obj_set_style_margin_top(s_scrub, 10, 0);
        lv_obj_add_flag(s_scrub, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_event_cb(s_scrub, scrub_draw, LV_EVENT_DRAW_MAIN, NULL);
        lv_obj_add_event_cb(s_scrub, scrub_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t *r = plain(s_note_pg, SCRUB_W, 22);
        s_pos = label(r, &inter_semibold_17, 0xC4C4C9, "0:00");
        vn_dur(b, sizeof(b), it->secs);
        lv_obj_align(label(r, &inter_semibold_17, 0xC4C4C9, b), LV_ALIGN_TOP_RIGHT, 0, 0);
        r = plain(s_note_pg, 268, 88);
        lv_obj_set_style_margin_top(r, 6, 0);
        lv_obj_set_style_margin_bottom(r, 20, 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        for (int i = 0; i < 3; i++) {
            lv_obj_t *k = round_btn(r, i == 1 ? 80 : 60, i == 1 ? C_WHITE : 0, i == 0 ? back_cb : i == 1 ? play_cb : fwd_cb);
            if (i == 1) { s_play_icon = glyph(k, &note_icon_play, 0x111111); continue; }
            glyph(k, i ? &note_icon_fwd : &note_icon_back, C_WHITE);
            lv_obj_align(label(k, &inter_semibold_16, C_WHITE, "15"), LV_ALIGN_CENTER, 0, 3);
        }
        s_was_playing = false;
        pos_show();
    }
    if (it->state == VN_SAVED || it->state == VN_WRITING) {
        words(section(s_note_pg, it->state == VN_SAVED ? "Waiting for your Mac" : "Writing it up"),
              "Your Mac adds the title, summary, to-dos and transcript.");
    } else if (it->state == VN_EMPTY) words(section(s_note_pg, "No words heard"), "The sound is kept. Play it to check.");
    if (s_note->summary[0]) words(section(s_note_pg, "Summary"), s_note->summary);
    if (s_note->todos) {
        lv_obj_t *s = section(s_note_pg, "To do");
        for (int i = 0; i < s_note->todos; i++) {
            lv_obj_t *row = plain(s, 322, LV_SIZE_CONTENT);
            lv_obj_set_style_min_height(row, 48, 0);
            lv_obj_set_style_pad_column(row, 14, 0);
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_t *ring = plain(row, 28, 28);
            fill(ring, 0x30D158, LV_RADIUS_CIRCLE);
            lv_obj_set_style_border_width(ring, 2, 0);
            wrapped(row, &inter_regular_23, 0xDCDCE0, s_note->todo[i], 280);
            todo_paint(row, s_note->done[i]);
            lv_obj_add_event_cb(row, todo_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            ui_press_add(row);
        }
    }
    if (s_note->transcript[0]) words(section(s_note_pg, "Transcript"), s_note->transcript);
    lv_obj_update_layout(s_note_pg);
    lv_obj_scroll_to_y(s_note_pg, y, LV_ANIM_OFF);
}
static void open_note(const char *id)
{
    const vn_item_t *it = item(id);
    if (!it) return;
    note_drop();
    snprintf(s_note_id, sizeof(s_note_id), "%s", id);
    s_at_ms = 0;
    lv_obj_scroll_to_y(s_note_pg, 0, LV_ANIM_OFF);
    note_fill(it);
    vnotes_open(id);
    s_view = V_NOTE;
    slide(s_note_pg, true, true);
}
static bool bk_can(void) { return s_view == V_NOTE; }
static lv_obj_t *bk_under(void) { show(s_list_pg, true); return s_list_pg; }
static void bk_commit(void) { note_drop(); view_now(V_LIST); }
static void bk_cancel(void) { show(s_list_pg, false); }
static void note_build(void)
{
    static const ui_back_t back = { .can = bk_can, .under = bk_under, .commit = bk_commit, .cancel = bk_cancel };
    s_note_pg = plain(s_panel, SCR, SCR);
    lv_obj_set_style_bg_color(s_note_pg, lv_color_hex(0x26262B), 0);
    lv_obj_set_style_bg_grad_color(s_note_pg, lv_color_black(), 0);
    lv_obj_set_style_bg_grad_dir(s_note_pg, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_grad_stop(s_note_pg, 148, 0);
    lv_obj_set_style_bg_opa(s_note_pg, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_note_pg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    ui_meas_scroll(s_note_pg, "notes player scroll");
    lv_obj_set_scroll_dir(s_note_pg, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_note_pg, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_top(s_note_pg, UI_SHEET_TOP + 10, 0);
    lv_obj_set_style_pad_bottom(s_note_pg, 96, 0);
    lv_obj_set_flex_flow(s_note_pg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_note_pg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_page_follow_back(s_note_pg, &back);
    show(s_note_pg, false);
}

// ---------------------------------------------------------------- recording
static lv_obj_t *s_live_box, *s_say, *s_dot, *s_wave, *s_clock, *s_pause_icon, *s_saved, *s_saved_disc, *s_saved_t, *s_saved_sub;
static uint8_t s_bar[LIVE_BARS];   // newest first
static int64_t s_bar_at, s_saved_until, s_start_at;
static lv_timer_t *s_fast;         // the wave and the player's position: only while either shows and moves
static bool s_chat;                // this note was asked for in Messages: it goes back there

static bool recording(void) { return audio_note_active(); }
static bool rec_up(void) { return s_panel && nav_notes_showing() && s_view == V_REC; }

static void wave_draw(lv_event_t *e)
{
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target(e), &o);
    lv_layer_t *l = lv_event_get_layer(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(0x3A3A3E);
    lv_draw_rect(l, &d, &(lv_area_t){ o.x1, o.y1 + 69, o.x2, o.y1 + 70 });
    bool held = audio_note_paused();
    int64_t in = now_ms() - s_bar_at;
    int off = held ? 0 : (int)(LV_CLAMP(0, in, BAR_MS) * BAR_STEP / BAR_MS);   // slides on between bars
    d.bg_color = lv_color_hex(C_WHITE);
    d.bg_opa = held ? 115 : LV_OPA_COVER;
    d.radius = BAR_W / 2;
    for (int i = 0; i < LIVE_BARS; i++) {
        int x = o.x1 + WAVE_X + BAR_STEP - i * BAR_STEP - off, h = 6 + s_bar[i] * 122 / 100;
        if (!s_bar[i] || x + BAR_W > o.x1 + 332) continue;
        if (x + BAR_W < o.x1) break;
        lv_draw_rect(l, &d, &(lv_area_t){ x, o.y1 + 70 - h / 2, x + BAR_W - 1, o.y1 + 70 - h / 2 + h - 1 });
    }
    d.bg_opa = LV_OPA_COVER;
    d.bg_color = lv_color_hex(0xFF453A);
    d.radius = 1;
    lv_draw_rect(l, &d, &(lv_area_t){ o.x1 + 332, o.y1 + 4, o.x1 + 334, o.y1 + 135 });
}
static void clock_show(void)
{
    char b[16];
    vn_dur(b, sizeof(b), recording() ? audio_session_ms() / 1000 : 0);
    set_text(s_clock, b);
}
static void fast_cb(lv_timer_t *t)
{
    (void)t;
    if (rec_up()) {
        if (audio_note_paused() || !recording()) return;
        int64_t now = now_ms();
        if (now - s_bar_at >= BAR_MS) {
            memmove(&s_bar[1], &s_bar[0], LIVE_BARS - 1);
            int v = audio_note_level();
            s_bar[0] = (uint8_t)(v > 1 ? v : 1);
            s_bar_at = now - s_bar_at > 2 * BAR_MS ? now : s_bar_at + BAR_MS;
        }
        lv_obj_invalidate(s_wave);
    } else if (s_view == V_NOTE && vnotes_playing()) {
        s_at_ms = vnotes_play_ms();
        pos_show();
    }
}
static void fast_run(bool on)
{
    if (!s_fast) { if (!on) return; s_fast = lv_timer_create(fast_cb, 33, NULL); }
    if (on) lv_timer_resume(s_fast);
    else lv_timer_pause(s_fast);
}
static void rec_paint(void)
{
    bool held = audio_note_paused();
    uint32_t c = held ? C_GREY : 0xFF5B50;
    set_text(s_say, held ? "Paused" : "Recording");
    lv_obj_set_style_text_color(s_say, lv_color_hex(c), 0);
    lv_obj_set_style_bg_color(s_dot, lv_color_hex(c), 0);
    // paused, the button takes the note up again: the red dot, as the list's
    lv_image_set_src(s_pause_icon, held ? NULL : &note_icon_pause);
    show(s_pause_icon, !held);
    show(lv_obj_get_sibling(s_pause_icon, 1), held);
    lv_obj_invalidate(s_wave);
}
static void rec_view(bool slide_in)
{
    show(s_live_box, true);
    show(s_saved, false);
    rec_paint();
    clock_show();
    if (slide_in) { s_view = V_REC; slide(s_rec_pg, false, true); }
    else view_now(V_REC);
}
static void begin(bool chat, bool slide_in)
{
    memset(s_bar, 0, sizeof(s_bar));
    s_bar_at = now_ms();
    s_chat = chat;
    s_start_at = now_ms();
    vnotes_play_stop();
    audio_note_start(chat);
    rec_view(slide_in);
}
static void record_cb(lv_event_t *e)
{
    (void)e;
    if (s_view != V_LIST || recording()) return;
    if (live_busy() || talk_busy()) { nav_toast("Not while Puffs is talking"); return; }
    begin(false, true);
}
static void pause_cb(lv_event_t *e) { (void)e; if (recording()) { audio_note_pause(!audio_note_paused()); s_bar_at = now_ms(); rec_paint(); clock_show(); } }
static void stop_cb(lv_event_t *e) { (void)e; if (recording()) audio_note_stop(VN_END_STOP); }

static void rec_build(void)
{
    s_rec_pg = plain(s_panel, SCR, SCR);
    fill(s_rec_pg, 0, 0);
    lv_obj_add_flag(s_rec_pg, LV_OBJ_FLAG_CLICKABLE);
    s_live_box = plain(s_rec_pg, SCR, SCR);
    lv_obj_t *r = plain(s_live_box, LV_SIZE_CONTENT, 30);
    lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 74);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    s_dot = plain(r, 12, 12);
    fill(s_dot, C_REC, LV_RADIUS_CIRCLE);
    s_say = label(r, &inter_semibold_22, C_WHITE, "Recording");
    s_wave = plain(s_live_box, SCR, WAVE_H);
    lv_obj_set_pos(s_wave, 0, 116);
    lv_obj_add_event_cb(s_wave, wave_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_clock = label(s_live_box, &inter_semibold_62_clock, C_WHITE, "0:00");
    lv_obj_align(s_clock, LV_ALIGN_TOP_MID, 0, 274);
    lv_obj_t *p = round_btn(s_live_box, 78, 0x3A3A3F, pause_cb), *s = round_btn(s_live_box, 78, C_REC, stop_cb);
    lv_obj_set_pos(p, 138, 346);
    lv_obj_set_pos(s, 250, 346);
    s_pause_icon = glyph(p, &note_icon_pause, C_WHITE);
    lv_obj_t *again = plain(p, 30, 30);
    fill(again, C_REC, LV_RADIUS_CIRCLE);
    lv_obj_center(again);
    lv_obj_t *sq = plain(s, 28, 28);
    fill(sq, C_WHITE, 7);
    lv_obj_center(sq);

    s_saved = plain(s_rec_pg, SCR, SCR);
    s_saved_disc = plain(s_saved, 136, 136);
    lv_obj_align(s_saved_disc, LV_ALIGN_CENTER, 0, -34);
    fill(s_saved_disc, C_GREEN, LV_RADIUS_CIRCLE);
    glyph(s_saved_disc, &note_icon_check, C_WHITE);
    s_saved_t = label(s_saved, &inter_bold_28, C_WHITE, "Saved");
    lv_obj_align(s_saved_t, LV_ALIGN_CENTER, 0, 68);
    s_saved_sub = wrapped(s_saved, &inter_regular_23, 0xC4C4C9, "", 340);
    lv_obj_set_style_text_align(s_saved_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_saved_sub, LV_ALIGN_TOP_MID, 0, 324);
    show(s_saved, false);
    show(s_rec_pg, false);
}

// ---------------------------------------------------------------- the end of a recording
static void why_text(char *b, size_t n, const vn_rec_t *r)   // "" when all went as asked
{
    b[0] = 0;
    if (!r->saved) snprintf(b, n, "%s", !storage_ready() ? "Puffs can't see its memory card" :
                            storage_free_bytes() < (16ULL << 20) ? "The memory card is full" : "The memory card didn't take it");
    else if (r->end == VN_END_CARD) snprintf(b, n, "The memory card filled up, so it stopped");
    else if (r->end == VN_END_LIMIT) snprintf(b, n, "It stopped at the longest a note can be");
    else if (r->end == VN_END_BATTERY) snprintf(b, n, "Stopped: the battery is almost empty");
    else if (r->lost_ms >= 1000) snprintf(b, n, "%lu seconds are missing", (unsigned long)(r->lost_ms / 1000));
}
static void ended(const vn_rec_t *r)
{
    char why[72];
    why_text(why, sizeof(why), r);
    if (r->saved && s_chat) nav_chat_vnote(r->id);   // its card is in Messages when they're back there
    if (!nav_notes_showing() || s_view != V_REC) {   // they were elsewhere: a word, not a screen
        nav_toast(!r->saved ? "Voice note not saved" : why[0] ? why : "Voice note saved");
        s_chat = false;
        if (s_view == V_REC) view_now(V_LIST);
        return;
    }
    s_view = V_SAVED;
    set_text(s_saved_t, r->saved ? "Saved" : "Not saved");
    set_text(s_saved_sub, why);
    lv_obj_set_style_bg_color(s_saved_disc, lv_color_hex(r->saved ? C_GREEN : C_REC), 0);
    show(s_saved_disc, r->saved);
    lv_obj_align(s_saved_t, LV_ALIGN_CENTER, 0, r->saved ? 68 : -24);   // no disc: the words take the middle
    lv_obj_align(s_saved_sub, LV_ALIGN_TOP_MID, 0, r->saved ? 324 : 232);
    show(s_live_box, false);
    show(s_saved, true);
    s_saved_until = now_ms() + (why[0] ? WHY_MS : SAVED_MS);
}
static void saved_over(void)
{
    if (s_chat) { s_chat = false; view_now(V_LIST); nav_notes_to_chat(); return; }
    list_fill();
    lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);   // the new one is at the top
    show(s_list_pg, true);
    s_view = V_LIST;
    slide(s_rec_pg, false, false);
}

// ---------------------------------------------------------------- the red pill, and the dark screen
static lv_obj_t *s_pill, *s_pill_t, *s_dim, *s_dim_row, *s_dim_t;
static bool s_dim_on;
static int64_t s_lit_at;           // a button lit it: the touch clock doesn't know
static atomic_bool s_dim_ask;

static void pill_set(bool on)
{
    ui_status_hold(UI_STATUS_HOLD_NOTE, on);   // Puffs' own pill steps aside
    if (!on) { show(s_pill, false); return; }
    static int held;   // what its colour says; made again it is red
    if (!s_pill) {
        held = -1;   // never clickable: a pull down that starts on it is the screen's. A tap is seen in pill_tap
        s_pill = plain(lv_layer_top(), LV_SIZE_CONTENT, 34);
        fill(s_pill, 0xD62F26, LV_RADIUS_CIRCLE);
        lv_obj_align(s_pill, LV_ALIGN_TOP_MID, 0, 12);
        lv_obj_set_style_pad_hor(s_pill, 14, 0);
        lv_obj_set_style_pad_column(s_pill, 8, 0);
        lv_obj_set_flex_flow(s_pill, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(s_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        fill(plain(s_pill, 10, 10), C_WHITE, LV_RADIUS_CIRCLE);
        s_pill_t = label(s_pill, &inter_semibold_17, C_WHITE, "");
    }
    char b[16];
    vn_dur(b, sizeof(b), audio_session_ms() / 1000);
    set_text(s_pill_t, b);
    if (held != audio_note_paused()) {
        held = audio_note_paused();
        lv_obj_set_style_bg_color(s_pill, lv_color_hex(held ? 0x4A4A4F : 0xD62F26), 0);
    }
    if (lv_obj_has_flag(s_pill, LV_OBJ_FLAG_HIDDEN)) lv_obj_move_foreground(s_pill);
    show(s_pill, true);
}
static bool pill_tap(void)   // a press that began and ended on the pill, without moving
{
    static bool down, on_it;
    static lv_point_t p0;
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in) return false;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    bool pressed = lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED, tap = false;
    if (pressed && !down) { p0 = p; on_it = p.y < 56 && LV_ABS(p.x - SCR / 2) < 70; }
    else if (LV_ABS(p.x - p0.x) > 10 || LV_ABS(p.y - p0.y) > 10) on_it = false;
    if (!pressed && down) tap = on_it;
    down = pressed;
    return tap && s_pill && !lv_obj_has_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
}
static void dim_set(bool on);
static void dim_cb(lv_event_t *e) { (void)e; dim_set(false); }
static void dim_set(bool on)
{
    if (on == s_dim_on) return;
    s_dim_on = on;
    s_lit_at = now_ms();
    sprites_hold(SPRITES_HOLD_NOTE, on);   // the face under it stays still
    if (on && !s_dim) {
        s_dim = plain(lv_layer_top(), SCR, SCR);
        fill(s_dim, 0, 0);
        lv_obj_add_flag(s_dim, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_dim, dim_cb, LV_EVENT_PRESSED, NULL);
        s_dim_row = plain(s_dim, LV_SIZE_CONTENT, 104);
        lv_obj_set_flex_flow(s_dim_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(s_dim_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(s_dim_row, 18, 0);
        fill(plain(s_dim_row, 18, 18), 0xC9342B, LV_RADIUS_CIRCLE);
        s_dim_t = label(s_dim_row, &inter_semibold_85_clock, C_WHITE, "");   // the recording screen's clock, larger
    }
    if (!s_dim) return;
    if (on) lv_obj_move_foreground(s_dim);
    show(s_dim, on);
}
static void dim_tick(bool rec)
{
    bool other = live_busy() || talk_busy() || cam_alert_showing() || watch_active();   // they need the screen
    bool ask = atomic_exchange(&s_dim_ask, false);
    if (!rec || other) { dim_set(false); return; }
    if (ask) dim_set(true);
    else if (!s_dim_on && lv_display_get_inactive_time(NULL) > DIM_MS && now_ms() - s_lit_at > DIM_MS && now_ms() - s_start_at > DIM_MS) dim_set(true);
    if (!s_dim_on) return;
    char b[16];
    uint32_t s = audio_session_ms() / 1000;
    vn_dur(b, sizeof(b), s);
    set_text(s_dim_t, b);
    // a meeting long: the digits move a little each minute, so the glass doesn't keep them
    static const int8_t DX[] = { 0, 8, 14, 8, 0, -8, -14, -8 }, DY[] = { -14, -8, 0, 8, 14, 8, 0, -8 };
    lv_obj_align(s_dim_row, LV_ALIGN_CENTER, DX[s / 60 % 8], DY[s / 60 % 8]);
}

// ---------------------------------------------------------------- asked for in chat
static atomic_llong s_ask_at;      // 0: nothing asked
void vnotes_app_ask(void) { atomic_store(&s_ask_at, now_ms()); }
static void ask_tick(void)
{
    static bool heard;
    int64_t at = atomic_load(&s_ask_at), t = now_ms() - at;
    if (!at) return;
    if (recording() || t > ASK_DROP_MS) { atomic_store(&s_ask_at, 0); heard = false; if (recording()) nav_notes_open(); return; }
#if CONFIG_PUFFS_LIVE_VOICE
    if (live_busy()) {   // it has the mics: the answer is said, then the call ends
        heard = heard || live_speaking();
        if ((heard && !live_speaking()) || t > ASK_WAIT_MS) live_stop_by("a voice note");
        return;
    }
#endif
    if (talk_busy()) return;
    atomic_store(&s_ask_at, 0);
    heard = false;
    nav_notes_open();
    begin(true, false);
}

// ---------------------------------------------------------------- nav's side
void vnapp_build(lv_obj_t *panel)
{
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    list_build();
    note_build();
    rec_build();
}
void vnapp_shown(void)
{
    vnotes_want_list();
    show(s_list_bg, nav_chat_bands_take());   // taken now if freed while shut (27 Dec)
    if (recording()) { s_bar_at = now_ms(); rec_view(false); }
    else {
        list_fill();
        lv_obj_scroll_to_y(s_list, 0, LV_ANIM_OFF);
        view_now(V_LIST);
    }
}
void vnapp_hidden(void)
{
    note_drop();
    fast_run(false);
    if (!recording()) { s_chat = false; view_now(V_LIST); }
}
bool vnapp_busy(void)   // a recording's screen stays, whatever is open over it, till its end was shown
{
    return recording() || (s_view == V_REC && now_ms() - s_start_at < 5000);
}
void vnapp_freed(void)
{
    if (s_fast) lv_timer_delete(s_fast);
    if (s_pill) lv_obj_delete(s_pill);   // these two on the top layer
    if (s_dim) lv_obj_delete(s_dim);
    GONE(s_fast); GONE(s_pill); GONE(s_pill_t); GONE(s_dim); GONE(s_dim_row); GONE(s_dim_t);
    GONE(s_panel); GONE(s_list_pg); GONE(s_list_bg); GONE(s_list); GONE(s_note_pg); GONE(s_rec_pg); GONE(s_empty);
    GONE(s_scrub); GONE(s_pos); GONE(s_play_icon); GONE(s_live_box); GONE(s_say); GONE(s_dot); GONE(s_wave); GONE(s_clock);
    GONE(s_pause_icon); GONE(s_saved); GONE(s_saved_disc); GONE(s_saved_t); GONE(s_saved_sub);
    s_on_n = s_on_day = -1;   // no card shows anything
    s_view = V_LIST;
}
void vnapp_tick(void)
{
    static bool was;
    static uint32_t rev;
    bool rec = recording();
    ask_tick();
    vn_rec_t r;
    if (vnotes_result(&r)) ended(&r);
    if (!s_panel && !rec && !was) return;   // never opened, nothing recording: nothing to do
    bool up = s_panel && nav_notes_showing();
    if (rec != was) {
        was = rec;
        if (!rec) { pill_set(false); dim_set(false); s_start_at = now_ms(); }   // (its result is due any moment)
    }
    if (rec) {
        dim_tick(rec);
        pill_set(!rec_up() && !s_dim_on && !cam_alert_showing());
        if (pill_tap()) nav_notes_open();
        if (rec_up()) clock_show();
    }
    if (up && s_view == V_SAVED && now_ms() >= s_saved_until) saved_over();
    if (!rec && up && s_view == V_REC && now_ms() - s_start_at > 4000) view_now(V_LIST);   // it never began, or its end was never heard of
    vn_note_t *n = vnotes_opened();
    if (n && s_view == V_NOTE && !strcmp(n->it.id, s_note_id)) {
        vnotes_free(s_note);
        s_note = n;
        note_fill(&n->it);
    } else vnotes_free(n);
    if (up && s_view == V_NOTE && s_play_icon && vnotes_playing() != s_was_playing) {
        s_was_playing = !s_was_playing;
        lv_image_set_src(s_play_icon, s_was_playing ? &note_icon_pause : &note_icon_play);
        if (!s_was_playing) {
            s_at_ms = vnotes_play_ended() ? 0 : vnotes_play_ms();
            lv_obj_invalidate(s_scrub);
            pos_show();
        }
    }
    fast_run(up && ((s_view == V_REC && rec) || (s_view == V_NOTE && s_was_playing)));
    uint32_t v = vnotes_rev();
    if (v == rev) return;
    rev = v;
    if (up && s_view == V_LIST) list_fill();
    for (int i = 0; i < CHAT_CARDS; i++) {
        const vn_item_t *it = s_cc[i].o ? item(s_cc[i].id) : NULL;
        if (it) card_set(s_cc[i].o, it);
    }
}

void vnotes_app_button(void)
{
    bsp_display_lock(-1);
    if (recording()) {
        if (rec_up() && !s_dim_on) audio_note_stop(VN_END_STOP);
        else { dim_set(false); nav_notes_open(); }
    }
    bsp_display_unlock();
}
bool vnotes_app_dim(void)
{
    if (!recording()) return false;
    atomic_store(&s_dim_ask, true);
    return true;
}
