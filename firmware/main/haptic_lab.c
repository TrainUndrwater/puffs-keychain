// The Haptics lab (experimental app, the person 16 Dec 5:58 PM, approved mockup of 4 screens):
//   Library      every preset as a card with its waveform; tap plays it, long-press opens it
//   Feel & rate  the waveform large, Feel it, thumbs down / up (logged), Edit (built-ins)
//   Edit         Strength, Tempo, Sharpness, Crisp stop; Update saves over the preset, Reset restores it
//   Make your own  Strength, Length, Gap, Repeats, Sharpness, Crisp stop, Shape; Save as preset
// The "<" chevron and title go back one level (the library goes back to the drawer); a swipe
// right does too. A panel like Music: nav.c opens it, and the idle minute closes it like any app.
// The maths is haptic_lab_logic.c (host-tested); the buzzing is haptic.c.
#include "haptic_lab.h"
#include "ui_drag.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "haptic.h"
#include "audio.h"
#include "nav.h"
#include "storage.h"
#include "ui_card.h"
#include "ui_press.h"

LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_regular_17);
LV_FONT_DECLARE(inter_regular_22);
extern const lv_image_dsc_t icon_thumb_36;

static const char *TAG = "hlab";
#define LOG_FILE   "/sdcard/puffs/haptics.log"

#define C_CARD     0x1C1C1E
#define C_CARD_ON  0x2A2140
#define C_PURPLE   0x9B6BFF
#define C_SUB      0xB4B4B9
#define C_ORANGE   0xFF9F0A
#define C_TRACK    0x2C2C2E
#define C_FILL     0xE5E5EA
#define C_PILL     0x8A5CF6
#define C_NO       0xFF453A   // the shared pills: red every no / cancel
#define C_YES      0x30D158   //                   green every yes / confirm
#define CARD_W     420
#define CARD_H     76
#define WAVE_MAX_W 150        // a card's dots and pills (Heartbeat is 96 px), clipped past this
#define C_DOT      0xE5E5EA
#define C_DOT_ON   0xB48CFF
#define SLIDER_W   380
#define SLIDER_H   50

enum { PG_LIB, PG_FEEL, PG_EDIT, PG_MAKE, PG_N };
#define MINE_MAX 8
#define MINE_BASE 100          // item ids: presets 0.., saved ones MINE_BASE + k

static lv_obj_t *s_panel, *s_scroll, *s_page[PG_N];
static int s_cur = PG_LIB, s_item;
static hl_tune_t s_edit;                 // Edit's sliders, unsaved until Update
static hl_make_t s_make = { 80, 30, 80, 3, 0, HL_SHAPE_NONE, HL_SHARP_MID };
static hl_make_t s_mine[MINE_MAX];
static int s_mine_n;
static lv_obj_t *s_preview, *s_caption;  // Edit / Make: the live waveform and its caption
static lv_obj_t *s_playing;              // the card lit while it buzzes
static lv_timer_t *s_play_timer;

static void show(int page);
static void show_dir(int page, int dir);   // dir 1: in from the right, -1: back (out to the right)

// ------------------------------------------------------------------ small parts
static lv_obj_t *plain(lv_obj_t *par)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return o;
}
static lv_obj_t *box(lv_obj_t *par, int w, int h, int r, uint32_t col)
{
    lv_obj_t *o = plain(par);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static lv_obj_t *text(lv_obj_t *par, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, t);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    return l;
}
static lv_obj_t *row(lv_obj_t *par, int h)
{
    lv_obj_t *r = plain(par);
    lv_obj_set_size(r, 466, h);
    return r;
}
static lv_obj_t *pill(lv_obj_t *par, int w, int h, uint32_t col, const char *word, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = box(par, w, h, h / 2, col);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    if (word) lv_obj_center(text(b, &inter_semibold_22, 0xFFFFFF, word));
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    ui_press_add(b);
    return b;
}

// one glyph: Morse-style dots and pills (hl_dots), each as bright as its pulse is strong, in a box
// as wide as they are (at most max_w), centred or right-aligned by the caller. A card's glyph and
// the big ones on Feel, Edit and Make all use it.
static int wave_fill(lv_obj_t *w, const hl_seq_t *q, const hl_dot_style_t *st, int max_w, uint32_t col)
{
    lv_obj_clean(w);
    hl_dot_t d[HL_DOT_MAX];
    int width = 0, n = hl_dots(q, st, d, HL_DOT_MAX, &width);
    if (width > max_w) width = max_w;
    lv_obj_set_size(w, width < st->d ? st->d : width, st->d);
    for (int i = 0; i < n && d[i].x < max_w; i++) {
        lv_obj_t *b = box(w, d[i].w, st->d, st->d / 2, col);
        lv_obj_set_style_bg_opa(b, d[i].opa, 0);
        lv_obj_set_pos(b, d[i].x, 0);
    }
    return width;
}
static lv_obj_t *wave(lv_obj_t *par)
{
    return plain(par);   // children are clipped to it: a long pattern stops at the edge
}
static void wave_recolor(lv_obj_t *w, uint32_t col)
{
    uint32_t n = lv_obj_get_child_count(w);
    for (uint32_t i = 0; i < n; i++) lv_obj_set_style_bg_color(lv_obj_get_child(w, i), lv_color_hex(col), 0);
}

// ------------------------------------------------------------------ items: presets and saved ones
static void mine_load(void)
{
    s_mine_n = 0;
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READONLY, &h) != ESP_OK) return;
    size_t sz = sizeof(s_mine);
    // "hl_mine2" since Sharpness; the older "hl_mine" (same size, sharp was padding) plays at resonance
    bool v2 = nvs_get_blob(h, "hl_mine2", s_mine, &sz) == ESP_OK;
    if (!v2) { sz = sizeof(s_mine); if (nvs_get_blob(h, "hl_mine", s_mine, &sz) != ESP_OK) sz = 0; }
    s_mine_n = (int)(sz / sizeof(hl_make_t));
    if (!v2) for (int k = 0; k < s_mine_n; k++) s_mine[k].sharp = HL_SHARP_MID;
    nvs_close(h);
    for (int k = 0; k < s_mine_n; k++) s_mine[k] = hl_make_clamp(s_mine[k]);
}
static void mine_save(void)
{
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "hl_mine2", s_mine, s_mine_n * sizeof(hl_make_t));
    nvs_commit(h);
    nvs_close(h);
}
static bool is_mine(int item) { return item >= MINE_BASE; }
static void item_seq(int item, hl_seq_t *q)
{
    if (is_mine(item)) hl_make_build(&s_mine[item - MINE_BASE], q);
    else haptic_lab_seq(item, q);
}
static void item_name(int item, char *buf, size_t n)
{
    if (is_mine(item)) snprintf(buf, n, "Mine %d", item - MINE_BASE + 1);
    else snprintf(buf, n, "%s", hl_preset(item)->name);
}

// a line in /sdcard/puffs/haptics.log: time, preset, steps, strength, what (up, down, updated, reset, saved)
static void log_it(const char *name, const hl_seq_t *q, const char *what)
{
    char when[32];
    time_t now = time(NULL);
    if (now > 1735689600) {
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
    } else {
        snprintf(when, sizeof(when), "+%llds", (long long)(esp_timer_get_time() / 1000000));
    }
    char line[640];
    hl_log_line(line, sizeof(line), when, name, q, haptic_strength(), what);
    ESP_LOGI(TAG, "%s", line);
    if (!storage_ready()) return;
    FILE *f = fopen(LOG_FILE, "a");
    if (!f) { ESP_LOGW(TAG, "can't open %s", LOG_FILE); return; }
    fputs(line, f);
    fclose(f);
}

static void play(const hl_seq_t *q, const char *name)
{
    if (!haptic_present()) { nav_toast("No haptic motor found"); return; }
    if (name && !strcmp(name, HL_CLICK)) audio_click_warm();   // keeps the speaker awake while in the app
    haptic_play_seq(q, name);
}

// ------------------------------------------------------------------ the title: "< Name" goes back
static void back_cb(lv_event_t *e) { (void)e; hlab_back(); }
static void title(lv_obj_t *pg, const char *t)
{
    lv_obj_t *h = row(pg, 64);
    lv_obj_t *b = plain(h);   // chevron and title together: one tap target, at least 60 x 60
    lv_obj_set_size(b, LV_SIZE_CONTENT, 60);
    lv_obj_set_style_min_width(b, 60, 0);
    lv_obj_set_style_pad_hor(b, 10, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 10, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 12);
    lv_obj_add_event_cb(b, back_cb, LV_EVENT_CLICKED, NULL);
    text(b, &lv_font_montserrat_28, 0xA0A0A0, LV_SYMBOL_LEFT);
    text(b, &inter_bold_28, 0xF2F2F2, t);
    lv_obj_center(b);
}

// ------------------------------------------------------------------ Library
static void play_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (haptic_busy()) return;
    if (s_playing) {
        lv_obj_set_style_bg_color(s_playing, lv_color_hex(C_CARD), 0);
        lv_obj_set_style_border_width(s_playing, 0, 0);
        lv_obj_t *w = lv_obj_get_user_data(s_playing);
        if (w) wave_recolor(w, C_DOT);
    }
    s_playing = NULL;
    lv_timer_pause(s_play_timer);
}
static void card_cb(lv_event_t *e)
{
    int item = (int)(intptr_t)lv_event_get_user_data(e);
    lv_obj_t *c = lv_event_get_current_target(e);
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
        s_item = item;
        show_dir(PG_FEEL, 1);
        return;
    }
    hl_seq_t q;
    char name[24];
    item_seq(item, &q);
    item_name(item, name, sizeof(name));
    if (s_playing && s_playing != c) play_timer_cb(NULL);
    s_playing = c;
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD_ON), 0);
    lv_obj_set_style_border_color(c, lv_color_hex(C_PURPLE), 0);
    lv_obj_set_style_border_width(c, 2, 0);
    lv_obj_t *w = lv_obj_get_user_data(c);
    if (w) wave_recolor(w, C_DOT_ON);
    play(&q, name);
    lv_timer_resume(s_play_timer);
}
static void make_open_cb(lv_event_t *e) { (void)e; show_dir(PG_MAKE, 1); }

static lv_obj_t *card(lv_obj_t *pg, const char *name, const char *sub)
{
    lv_obj_t *c = ui_card_create(pg, CARD_W);
    ui_card_set_height(c, CARD_H);
    ui_card_set_lead(c, 22);
    lv_obj_set_style_radius(c, 22, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_margin_bottom(c, 10, 0);
    ui_card_set_main(c, name);
    lv_obj_set_style_text_font(ui_card_sub_label(c), &inter_regular_17, 0);
    lv_obj_set_height(ui_card_sub_label(c), lv_font_get_line_height(&inter_regular_17));
    ui_card_set_sub(c, sub);
    ui_press_add(c);
    return c;
}

// ---- Chip features (owner, 16 Dec 7:01 PM): the DA7280's extras, switchable to compare by feel
static lv_obj_t *s_res_card;
static void res_sub(void)
{
    char t[64];
    haptic_info_t h;   // the chip's own readings (7:09 PM): supply during the last buzz, motor impedance
    haptic_info(&h);
    snprintf(t, sizeof(t), "%d Hz %s \xC2\xB7 %d.%02d V \xC2\xB7 %d.%d ohms", haptic_resonance_hz(),
             haptic_resonance_measured() ? "measured" : "datasheet", h.vdd_mv / 1000, h.vdd_mv % 1000 / 10,
             h.imp_mohm / 1000, h.imp_mohm % 1000 / 100);
    if (s_res_card) ui_card_set_sub(s_res_card, t);
}
static void res_gone(lv_event_t *e) { (void)e; s_res_card = NULL; }
static void res_done(lv_timer_t *t) { (void)t; res_sub(); }
static void res_cb(lv_event_t *e)
{
    (void)e;
    haptic_remeasure();
    lv_timer_set_repeat_count(lv_timer_create(res_done, 600, NULL), 1);
}
static void chip_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_obj_get_user_data(lv_event_get_current_target(e));
    int bit = (int)(intptr_t)lv_event_get_user_data(e);
    bool on = !lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    else lv_obj_remove_state(sw, LV_STATE_CHECKED);
    haptic_set_chip(on ? haptic_chip() | bit : haptic_chip() & ~bit);
}
static void chip_card(lv_obj_t *pg, const char *name, const char *sub, int bit)
{
    lv_obj_t *c = card(pg, name, sub);
    lv_obj_t *sw = lv_switch_create(c);
    lv_obj_set_size(sw, 56, 32);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -18, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x2E2E2E), 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x2E2E2E), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_YES), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xF2F2F2), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
    lv_obj_set_style_anim_duration(sw, 120, 0);
    lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE);   // the whole card is the switch
    if (haptic_chip() & bit) lv_obj_add_state(sw, LV_STATE_CHECKED);
    ui_card_set_trail(c, 56 + 18 + 18);
    lv_obj_set_user_data(c, sw);
    lv_obj_add_event_cb(c, chip_cb, LV_EVENT_CLICKED, (void *)(intptr_t)bit);
}
static void click_vol_slider(lv_obj_t *pg);
static void chip_section(lv_obj_t *pg)
{
    lv_obj_t *r = row(pg, 44);
    lv_obj_set_style_margin_top(r, 14, 0);
    lv_obj_center(text(r, &inter_semibold_16, C_ORANGE, "CHIP FEATURES"));
    s_res_card = card(pg, "Resonance", "");
    lv_obj_add_event_cb(s_res_card, res_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_res_card, res_gone, LV_EVENT_DELETE, NULL);
    res_sub();
    chip_card(pg, "Steady strength", "Amplitude PID; LRAs rarely need it", HAPTIC_CHIP_PID);
    chip_card(pg, "Play from chip memory", "Off: streamed step by step", HAPTIC_CHIP_MEMORY);
    chip_card(pg, "Frequency tracking", "Follows the motor; needed for crisp stop", HAPTIC_CHIP_TRACKING);
    chip_card(pg, "Kick start", "Overdrive at each pulse's start", HAPTIC_CHIP_KICK);
    chip_card(pg, "Smooth drive", "A sine wave; no tracking or crisp stop", HAPTIC_CHIP_SMOOTH);
    chip_card(pg, "Click sound", "A tiny tick with Click (not in Silent)", HAPTIC_CHIP_CLICK);
    click_vol_slider(pg);
    card(pg, "Sharpness", "In Edit and Make your own");
}

static void build_library(lv_obj_t *pg)
{
    title(pg, "Haptics");
    lv_obj_t *r = row(pg, 30);
    lv_obj_center(text(r, &inter_semibold_16, C_ORANGE, "EXPERIMENTAL \xE2\x80\xA2 TAP A ROW TO FEEL IT"));
    lv_obj_set_style_margin_bottom(r, 12, 0);
    int n = hl_preset_count();
    int on = hl_preset_find("Purr on"), off = hl_preset_find("Purr off");
    for (int i = 0; i < n + s_mine_n; i++) {
        int item = i < n ? i : MINE_BASE + i - n;
        // Purr off shows right below Purr on (owner, 16 Dec 10:17 PM); it stays last in the table
        if (on >= 0 && off > on && i > on && i <= off) item = i == on + 1 ? off : i - 1;
        char name[24], sub[64];
        item_name(item, name, sizeof(name));
        if (is_mine(item)) {
            hl_seq_t q;
            int reps = hl_make_build(&s_mine[item - MINE_BASE], &q);
            hl_make_caption(&s_mine[item - MINE_BASE], reps, sub, sizeof(sub));
        } else {
            hl_tune_t t = haptic_lab_tune(item);
            snprintf(sub, sizeof(sub), "%s%s", hl_preset(item)->sub, hl_tune_is_default(hl_preset(item), &t) ? "" : " \xC2\xB7 Edited");
        }
        lv_obj_t *c = card(pg, name, sub);
        lv_obj_t *w = wave(c);
        hl_seq_t q;
        item_seq(item, &q);
        ui_card_set_trail(c, wave_fill(w, &q, &HL_DOTS_CARD, WAVE_MAX_W, C_DOT) + 18);
        lv_obj_align(w, LV_ALIGN_RIGHT_MID, -18, 0);
        lv_obj_set_user_data(c, w);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)item);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)item);
    }
    lv_obj_t *c = card(pg, "Make your own", "Strength, length, gap, repeats");
    lv_obj_t *plus = text(c, &lv_font_montserrat_28, C_PURPLE, LV_SYMBOL_PLUS);
    lv_obj_align(plus, LV_ALIGN_RIGHT_MID, -26, 0);
    lv_obj_add_event_cb(c, make_open_cb, LV_EVENT_CLICKED, NULL);
    chip_section(pg);
}

// ------------------------------------------------------------------ sliders and toggles
typedef struct {
    lv_obj_t *track, *fill, *val[2];
    int min, max, *v;
    const char *unit;
    void (*changed)(void);
    int (*disp)(int);   // what the value reads as (Sharpness: its Hz), NULL: the value itself
    void (*done)(void); // when the finger lifts (Click volume: one click at the new level)
} slider_t;
#define SLIDERS 6
static slider_t s_sl[SLIDERS];
static int s_sl_n;
static int s_tmp[SLIDERS];   // the sliders work on ints; changed() copies them back

static void slider_show(slider_t *s)
{
    int w = (int)((long)SLIDER_W * (*s->v - s->min) / (s->max - s->min));
    lv_obj_set_width(s->fill, w < 0 ? 0 : w);
    int v = s->disp ? s->disp(*s->v) : *s->v;
    for (int k = 0; k < 2; k++) lv_label_set_text_fmt(s->val[k], "%d%s", v, s->unit);
}
static void slider_cb(lv_event_t *e)
{
    slider_t *s = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) lv_obj_remove_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);   // the finger drives the slider
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        lv_obj_add_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);
        if (s->done) s->done();
        return;
    }
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(s->track, &a);
    int v = s->min + (int)((long)(p.x - a.x1) * (s->max - s->min) / SLIDER_W);
    v = v < s->min ? s->min : v > s->max ? s->max : v;
    if (v == *s->v) return;
    *s->v = v;
    slider_show(s);
    if (s->changed) s->changed();
}
// label left, value right, white on the dark track and black where the fill covers it
static slider_t *slider(lv_obj_t *pg, const char *name, int *v, int min, int max, const char *unit, void (*changed)(void))
{
    if (s_sl_n >= SLIDERS) return NULL;
    slider_t *s = &s_sl[s_sl_n++];
    *s = (slider_t){ .min = min, .max = max, .v = v, .unit = unit, .changed = changed };
    lv_obj_t *r = row(pg, SLIDER_H + 12);
    s->track = box(r, SLIDER_W, SLIDER_H, 14, C_TRACK);
    lv_obj_center(s->track);
    lv_obj_set_style_clip_corner(s->track, true, 0);
    lv_obj_add_flag(s->track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s->track, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_ext_click_area(s->track, 14);
    int lh = lv_font_get_line_height(&inter_semibold_22);
    lv_obj_t *layer[2] = { s->track, NULL };
    s->fill = box(s->track, 0, SLIDER_H, 0, C_FILL);
    lv_obj_set_pos(s->fill, 0, 0);
    layer[1] = s->fill;
    for (int k = 0; k < 2; k++) {
        uint32_t ink = k ? 0x000000 : 0xFFFFFF;
        lv_obj_t *l = text(layer[k], &inter_semibold_22, ink, name);
        lv_obj_set_pos(l, 18, (SLIDER_H - lh) / 2);
        s->val[k] = text(layer[k], &inter_regular_22, ink, "");
        lv_obj_set_width(s->val[k], 110);
        lv_obj_set_style_text_align(s->val[k], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(s->val[k], SLIDER_W - 18 - 110, (SLIDER_H - lh) / 2);
    }
    lv_obj_move_foreground(s->fill);
    lv_obj_add_event_cb(s->track, slider_cb, LV_EVENT_PRESSED, s);
    lv_obj_add_event_cb(s->track, slider_cb, LV_EVENT_PRESSING, s);
    lv_obj_add_event_cb(s->track, slider_cb, LV_EVENT_RELEASED, s);
    lv_obj_add_event_cb(s->track, slider_cb, LV_EVENT_PRESS_LOST, s);
    slider_show(s);
    return s;
}

static lv_obj_t *toggle(lv_obj_t *pg, const char *name, bool on, lv_event_cb_t cb)
{
    lv_obj_t *r = row(pg, 64);
    lv_obj_t *l = text(r, &inter_semibold_22, 0xF2F2F2, name);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 233 - SLIDER_W / 2 + 6, 0);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 56, 32);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -(233 - SLIDER_W / 2 + 6), 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x2E2E2E), 0);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x2E2E2E), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_YES), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xF2F2F2), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
    lv_obj_set_style_anim_duration(sw, 120, 0);
    lv_obj_remove_flag(sw, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return sw;
}

static void big_wave(lv_obj_t *pg, const hl_seq_t *q, int h, bool scale)
{
    lv_obj_t *r = row(pg, h + (scale ? 30 : 10));
    s_preview = wave(r);
    wave_fill(s_preview, q, &HL_DOTS_BIG, 380, C_DOT_ON);
    lv_obj_align(s_preview, LV_ALIGN_CENTER, 0, scale ? -15 : -5);
    if (scale) {   // how long it all takes, under the dots
        lv_obj_t *b = text(r, &inter_regular_17, C_SUB, "");
        lv_label_set_text_fmt(b, "%d ms", hl_seq_ms(q));
        lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, 0);
    }
}
static void preview_set(const hl_seq_t *q)
{
    if (!s_preview) return;
    wave_fill(s_preview, q, &HL_DOTS_BIG, 380, C_DOT_ON);
    lv_obj_align(s_preview, LV_ALIGN_CENTER, 0, -5);
}

// ------------------------------------------------------------------ Feel & rate
static void feel_cb(lv_event_t *e)
{
    (void)e;
    hl_seq_t q;
    char name[24];
    item_seq(s_item, &q);
    item_name(s_item, name, sizeof(name));
    play(&q, name);
}
static void rate_cb(lv_event_t *e)
{
    bool up = (intptr_t)lv_event_get_user_data(e);
    hl_seq_t q;
    char name[24];
    item_seq(s_item, &q);
    item_name(s_item, name, sizeof(name));
    log_it(name, &q, up ? "up" : "down");
    nav_toast(up ? "Noted: you like it" : "Noted: not this one");
}
static void edit_open_cb(lv_event_t *e) { (void)e; show_dir(PG_EDIT, 1); }

static void thumb_pill(lv_obj_t *par, bool up)
{
    lv_obj_t *b = pill(par, 120, 60, up ? 0x1F3D27 : C_TRACK, NULL, rate_cb, (void *)(intptr_t)up);
    lv_obj_t *im = lv_image_create(b);
    lv_image_set_src(im, &icon_thumb_36);
    lv_obj_set_style_image_recolor(im, lv_color_hex(up ? C_YES : C_SUB), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    if (!up) lv_image_set_rotation(im, 1800);
    lv_obj_center(im);
}

static void build_feel(lv_obj_t *pg)
{
    char name[24];
    item_name(s_item, name, sizeof(name));
    title(pg, name);
    hl_seq_t q;
    item_seq(s_item, &q);
    big_wave(pg, &q, 40, true);
    lv_obj_t *r = row(pg, 190);
    lv_obj_t *b = pill(r, 150, 150, 0xA77BFF, NULL, feel_cb, NULL);
    lv_obj_set_style_bg_grad_color(b, lv_color_hex(0x6A3FD6), 0);
    lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_outline_width(b, 8, 0);
    lv_obj_set_style_outline_pad(b, 6, 0);
    lv_obj_set_style_outline_color(b, lv_color_hex(C_PURPLE), 0);
    lv_obj_set_style_outline_opa(b, LV_OPA_30, 0);
    lv_obj_center(text(b, &inter_semibold_22, 0xFFFFFF, "Feel it"));
    lv_obj_center(b);
    lv_obj_t *t = row(pg, 76);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(t, 24, 0);
    thumb_pill(t, false);
    thumb_pill(t, true);
    if (!is_mine(s_item)) {
        lv_obj_t *er = row(pg, 70);
        lv_obj_t *eb = pill(er, 120, 48, C_TRACK, NULL, edit_open_cb, NULL);
        lv_obj_center(text(eb, &inter_semibold_22, 0xF2F2F2, "Edit"));
        lv_obj_center(eb);
    }
}

// Sharpness (owner, 16 Dec 6:39 PM): soft on the left, crisp on the right, read as the drive
// frequency; the middle is the motor's own resonance, where the chip tracks and brakes
static int sharp_hz(int v) { return hl_sharp_hz(v - HL_SHARP_MID, haptic_resonance_hz()); }
// Click volume (owner, 16 Dec 10:15 PM): the clack's loudness, previewed with a Click as it changes
static int s_click_vol_ui;
static void click_vol_changed(void) { audio_set_click_volume(s_click_vol_ui); }
static void click_vol_done(void)   // one click where the finger lifts, at that level (owner, 16 Dec 10:20 PM)
{
    int i = hl_preset_find(HL_CLICK);
    if (i < 0 || haptic_busy()) return;
    hl_seq_t q;
    haptic_lab_seq(i, &q);
    play(&q, HL_CLICK);
}
static void click_vol_slider(lv_obj_t *pg)
{
    s_click_vol_ui = audio_click_volume();
    slider(pg, "Click volume", &s_click_vol_ui, 0, 100, " %", click_vol_changed)->done = click_vol_done;
}
static void sharp_slider(lv_obj_t *pg, int *v, void (*changed)(void))
{
    slider(pg, "Sharpness", v, 0, 100, " Hz", changed)->disp = sharp_hz;
}

// ------------------------------------------------------------------ Edit (built-in presets)
static void edit_changed(void)
{
    s_edit.strength = (uint8_t)s_tmp[0];
    s_edit.tempo = (uint8_t)s_tmp[1];
    s_edit.sharp = (uint8_t)s_tmp[2];
    hl_seq_t q;
    hl_tune_apply(hl_preset(s_item), &s_edit, &q);
    preview_set(&q);
}
static void edit_brake_cb(lv_event_t *e)
{
    s_edit.brake = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    edit_changed();
}
static void edit_feel_cb(lv_event_t *e)
{
    (void)e;
    hl_seq_t q;
    hl_tune_apply(hl_preset(s_item), &s_edit, &q);
    play(&q, hl_preset(s_item)->name);
}
static void edit_save_cb(lv_event_t *e)
{
    bool reset = (intptr_t)lv_event_get_user_data(e);
    const hl_preset_t *p = hl_preset(s_item);
    haptic_lab_set_tune(s_item, reset ? NULL : &s_edit);
    hl_seq_t q;
    haptic_lab_seq(s_item, &q);
    log_it(p->name, &q, reset ? "reset" : "updated");
    nav_toast(reset ? "Back to the default" : s_item == HL_SILENT ? "Silent on updated" : "Updated");
    show_dir(reset ? PG_EDIT : PG_FEEL, reset ? 0 : -1);   // Reset: the sliders go back; Update: back to the preset
}

static void build_edit(lv_obj_t *pg)
{
    const hl_preset_t *p = hl_preset(s_item);
    char t[32];
    snprintf(t, sizeof(t), "Edit %s", p->name);
    title(pg, t);
    s_edit = haptic_lab_tune(s_item);
    hl_seq_t q;
    hl_tune_apply(p, &s_edit, &q);
    big_wave(pg, &q, 30, false);
    s_tmp[0] = s_edit.strength;
    s_tmp[1] = s_edit.tempo;
    slider(pg, "Strength", &s_tmp[0], 0, HL_STRENGTH_MAX, "%", edit_changed);
    slider(pg, "Tempo", &s_tmp[1], HL_TEMPO_MIN, HL_TEMPO_MAX, "%", edit_changed);
    s_tmp[2] = s_edit.sharp;
    sharp_slider(pg, &s_tmp[2], edit_changed);
    toggle(pg, "Crisp stop", s_edit.brake, edit_brake_cb);
    lv_obj_t *r = row(pg, 76);
    lv_obj_center(pill(r, 180, 56, C_PILL, "Feel it", edit_feel_cb, NULL));
    r = row(pg, 80);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 20, 0);
    pill(r, 150, 60, C_NO, "Reset", edit_save_cb, (void *)(intptr_t)1);
    pill(r, 150, 60, C_YES, "Update", edit_save_cb, (void *)(intptr_t)0);
}

// ------------------------------------------------------------------ Make your own
static void make_changed(void)
{
    s_make.strength = (uint8_t)s_tmp[0];
    s_make.len = (uint16_t)s_tmp[1];
    s_make.gap = (uint16_t)s_tmp[2];
    s_make.repeats = (uint8_t)s_tmp[3];
    s_make.sharp = (uint8_t)s_tmp[4];
    hl_seq_t q;
    int reps = hl_make_build(&s_make, &q);
    preview_set(&q);
    if (s_caption) {
        char c[64];
        hl_make_caption(&s_make, reps, c, sizeof(c));
        lv_label_set_text(s_caption, c);
    }
}
static void make_feel_cb(lv_event_t *e)
{
    (void)e;
    hl_seq_t q;
    hl_make_build(&s_make, &q);
    play(&q, "Make your own");
}
static void make_brake_cb(lv_event_t *e)
{
    s_make.brake = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    make_changed();
}
static lv_obj_t *s_shape_btn[HL_SHAPE_N];
static void shape_show(void)
{
    for (int i = 0; i < HL_SHAPE_N; i++)
        lv_obj_set_style_bg_color(s_shape_btn[i], lv_color_hex(i == s_make.shape ? C_PILL : C_TRACK), 0);
}
static void shape_cb(lv_event_t *e)
{
    s_make.shape = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    shape_show();
    make_changed();
}
static void make_save_cb(lv_event_t *e)
{
    (void)e;
    if (s_mine_n >= MINE_MAX) {   // full: the oldest goes
        memmove(&s_mine[0], &s_mine[1], (MINE_MAX - 1) * sizeof(hl_make_t));
        s_mine_n--;
    }
    s_mine[s_mine_n++] = hl_make_clamp(s_make);
    mine_save();
    hl_seq_t q;
    hl_make_build(&s_make, &q);
    char name[24];
    item_name(MINE_BASE + s_mine_n - 1, name, sizeof(name));
    log_it(name, &q, "saved");
    char msg[48];
    snprintf(msg, sizeof(msg), "Saved as %s", name);
    nav_toast(msg);
    show_dir(PG_LIB, -1);
}

static void build_make(lv_obj_t *pg)
{
    title(pg, "Make your own");
    s_make = hl_make_clamp(s_make);
    hl_seq_t q;
    hl_make_build(&s_make, &q);
    big_wave(pg, &q, 30, false);
    lv_obj_t *r = row(pg, 30);
    s_caption = text(r, &inter_regular_17, C_SUB, "");
    lv_obj_center(s_caption);
    s_tmp[0] = s_make.strength;
    s_tmp[1] = s_make.len;
    s_tmp[2] = s_make.gap;
    s_tmp[3] = s_make.repeats;
    slider(pg, "Strength", &s_tmp[0], 0, 100, "%", make_changed);
    slider(pg, "Length", &s_tmp[1], HL_LEN_MIN, HL_LEN_MAX, " ms", make_changed);
    slider(pg, "Gap", &s_tmp[2], HL_GAP_MIN, HL_GAP_MAX, " ms", make_changed);
    slider(pg, "Repeats", &s_tmp[3], 1, HL_REP_MAX, "", make_changed);
    s_tmp[4] = s_make.sharp;
    sharp_slider(pg, &s_tmp[4], make_changed);
    r = row(pg, 76);
    lv_obj_center(pill(r, 180, 56, C_PILL, "Feel it", make_feel_cb, NULL));
    toggle(pg, "Crisp stop", s_make.brake, make_brake_cb);
    r = row(pg, 30);
    lv_obj_t *sl = text(r, &inter_semibold_22, 0xF2F2F2, "Shape");
    lv_obj_align(sl, LV_ALIGN_LEFT_MID, 233 - SLIDER_W / 2 + 6, 0);
    r = row(pg, 64);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0);
    static const char *names[HL_SHAPE_N] = { "None", "Fade in", "Fade out" };
    for (int i = 0; i < HL_SHAPE_N; i++) s_shape_btn[i] = pill(r, 120, 48, C_TRACK, names[i], shape_cb, (void *)(intptr_t)i);
    shape_show();
    r = row(pg, 84);
    lv_obj_center(pill(r, 220, 60, C_YES, "Save as preset", make_save_cb, NULL));
    make_changed();
}

// ------------------------------------------------------------------ pages
// iOS-style page change (owner, 16 Dec 6:27 PM): back slides the page out to the right over the
// one it goes back to, which follows from -30 %; forward mirrors it. 250 ms, ease-out, and only
// while it moves: the leaving page floats over (or under) the new one, then is emptied and hidden.
#define SLIDE_MS   250
#define SLIDE_PEEK 140   // 30 % of 466
static lv_obj_t *s_leaving, *s_coming;
static int s_slide_dir;
static void slide_exec(void *o, int32_t v)
{
    (void)o;   // v: 0..466, how far the move has gone
    if (s_slide_dir < 0) {   // back: the old page goes right, the new one follows from -30 %
        lv_obj_set_style_translate_x(s_leaving, v, 0);
        lv_obj_set_style_translate_x(s_coming, -SLIDE_PEEK + v * SLIDE_PEEK / 466, 0);
    } else {                 // forward: the new page comes in from the right, the old one eases left
        lv_obj_set_style_translate_x(s_coming, 466 - v, 0);
        lv_obj_set_style_translate_x(s_leaving, -v * SLIDE_PEEK / 466, 0);
    }
}
static void slide_done(lv_anim_t *a)
{
    (void)a;
    if (!s_leaving) return;
    lv_obj_clean(s_leaving);
    lv_obj_add_flag(s_leaving, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_leaving, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_style_translate_x(s_leaving, 0, 0);
    lv_obj_set_style_translate_x(s_coming, 0, 0);
    s_leaving = s_coming = NULL;
}
static void slide_finish_now(void)
{
    if (!s_leaving) return;
    lv_anim_delete(s_scroll, slide_exec);
    slide_done(NULL);
}

static void show_now(int page, int dir);
static void show(int page) { show_now(page, 0); }
// A tap's own page is rebuilt after its event has finished, never inside it: rebuilding deletes the
// button whose callback is still running (a crash on 16 Dec 6:36 PM was heap corruption in the UI
// task). Taps in the app go through here; hlab_show / hlab_shown (no tap) stay direct.
static int s_pend_page = -1, s_pend_dir;
static void show_async(void *u)
{
    (void)u;
    int page = s_pend_page;
    s_pend_page = -1;
    if (page >= 0) show_now(page, s_pend_dir);
}
static void show_dir(int page, int dir)
{
    bool queued = s_pend_page >= 0;
    s_pend_page = page;
    s_pend_dir = dir;
    if (!queued) lv_async_call(show_async, NULL);
}
static void show_now(int page, int dir)
{
    slide_finish_now();
    int from = s_cur;
    lv_obj_t *old = s_page[from];
    bool slide = dir && from != page && !lv_obj_has_flag(old, LV_OBJ_FLAG_HIDDEN);
    lv_area_t was;
    lv_obj_get_coords(old, &was);   // where the old page is on screen now
    if (slide) {   // out of the column; put back on its spot once the new page is laid out
        lv_obj_add_flag(old, LV_OBJ_FLAG_FLOATING);
        lv_obj_set_pos(old, 0, 0);
    }
    s_cur = page;
    s_preview = s_caption = NULL;
    s_sl_n = 0;
    if (s_playing) { s_playing = NULL; lv_timer_pause(s_play_timer); }
    for (int k = 0; k < PG_N; k++) {
        if (slide && k == from) continue;
        lv_obj_clean(s_page[k]);
        if (k == page) lv_obj_remove_flag(s_page[k], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_page[k], LV_OBJ_FLAG_HIDDEN);
    }
    switch (page) {
    case PG_LIB: build_library(s_page[page]); break;
    case PG_FEEL: build_feel(s_page[page]); break;
    case PG_EDIT: if (is_mine(s_item)) { s_cur = PG_FEEL; build_feel(s_page[PG_FEEL]); } else build_edit(s_page[page]); break;
    case PG_MAKE: build_make(s_page[page]); break;
    default: break;
    }
    lv_obj_scroll_to_y(s_scroll, 0, LV_ANIM_OFF);
    if (!slide) return;
    lv_obj_update_layout(s_scroll);
    lv_area_t now;
    lv_obj_get_coords(old, &now);
    lv_obj_set_y(old, was.y1 - now.y1);
    if (s_cur == from) {   // a saved preset's Edit is its Feel page: nothing to slide
        lv_obj_remove_flag(old, LV_OBJ_FLAG_FLOATING);
        return;
    }
    s_leaving = old;
    s_coming = s_page[s_cur];
    s_slide_dir = dir;
    if (dir < 0) lv_obj_move_foreground(old);   // back: the old page goes out on top
    else lv_obj_move_background(old);           // forward: the new one comes in over it
    slide_exec(NULL, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_scroll);
    lv_anim_set_exec_cb(&a, slide_exec);
    lv_anim_set_values(&a, 0, 466);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, slide_done);
    lv_anim_start(&a);
}

void hlab_back(void)
{
    switch (s_cur) {
    case PG_FEEL: case PG_MAKE: show_dir(PG_LIB, -1); break;
    case PG_EDIT: show_dir(PG_FEEL, -1); break;
    default: nav_hlab_to_drawer(); break;
    }
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) hlab_back();   // a swipe right: back, like Settings
}

// The panel is a child of home, never a screen of its own: lv_screen_active() was always home, so this
// said "not showing", every row tap also queued a tap Click, and the Click cut the row's pattern short
// (owner, 16 Dec 9:56 PM: Music up / down no longer right). Shown = not hidden and on the glass.
bool hlab_showing(void) { return s_panel && lv_obj_is_visible(s_panel); }
void hlab_build(lv_obj_t *panel)
{
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    mine_load();
    s_scroll = lv_obj_create(panel);
    lv_obj_remove_style_all(s_scroll);
    lv_obj_set_size(s_scroll, 466, 392);   // the strip below is the swipe-up-to-close zone, as in Settings
    lv_obj_set_pos(s_scroll, 0, 0);
    lv_obj_set_flex_flow(s_scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_scroll, 40, 0);
    lv_obj_set_style_pad_bottom(s_scroll, 70, 0);
    lv_obj_add_flag(s_scroll, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    ui_scroll_rubber(s_scroll);   // the shared rubber band past the ends (owner, 16 Dec 9:08 PM)
    lv_obj_remove_flag(s_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(s_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_scroll, gesture_cb, LV_EVENT_GESTURE, NULL);
    for (int k = 0; k < PG_N; k++) {
        lv_obj_t *pg = plain(s_scroll);
        lv_obj_set_size(pg, 466, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(pg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_min_height(pg, 392 - 40 - 70, 0);
        lv_obj_set_style_bg_color(pg, lv_color_black(), 0);   // covers the page under it while they slide
        lv_obj_set_style_bg_opa(pg, LV_OPA_COVER, 0);
        lv_obj_add_flag(pg, LV_OBJ_FLAG_HIDDEN);
        s_page[k] = pg;
    }
    s_play_timer = lv_timer_create(play_timer_cb, 40, NULL);
    lv_timer_pause(s_play_timer);
}

void hlab_shown(void) { audio_click_warm(); show(PG_LIB); }

bool hlab_show(const char *what)
{
    if (!what || !*what) { show(PG_LIB); return true; }
    if (!strcmp(what, "make")) { show(PG_MAKE); return true; }
    int i;
    if (sscanf(what, "feel:%d", &i) == 1 && hl_preset(i)) { s_item = i; show(PG_FEEL); return true; }
    if (sscanf(what, "edit:%d", &i) == 1 && hl_preset(i)) { s_item = i; show(PG_EDIT); return true; }
    return false;
}
