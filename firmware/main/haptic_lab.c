// The Haptics lab (experimental app, the person 16 Dec, approved mockup of 4 screens):
//   Library      every preset as a card with its waveform; tap plays it, long-press opens it
//   Feel & rate  the waveform large, Feel it, thumbs down / up (logged), Edit (built-ins)
//   Edit         Strength, Tempo, Sharpness, Crisp stop; Update saves over the preset, Reset restores it
//   Make your own  Strength, Length, Gap, Repeats, Sharpness, Crisp stop, Shape; Save as preset
// The "<" chevron and title go back one level (Haptics' home goes back to Settings); a swipe
// right does too. A panel like Music: nav.c opens it, and the idle minute closes it like any app.
// The maths is haptic_lab_logic.c (host-tested); the buzzing is haptic.c.
#include "ui_gone.h"
#include "haptic_lab.h"
#include "ui_status.h"   // UI_CONTENT_TOP
#include "ui_drag.h"
#include "ui_meas.h"   // the tear meter's scroll line (27 Dec)
#include "drag_logic.h"
#include <stdio.h>
#include <stdlib.h>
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
#include "ui_micro.h"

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
#define SLIDER_W   300   // skinnier: room either side to drag the page (17 Dec; was 380)
#define SLIDER_H   50

// Home (17 Dec, mock-up v3): Strength and Click volume, then Advanced (PG_ADV: Experimental, Taps, Settings; 21 Dec)
enum { PG_HOME, PG_LIB, PG_FEEL, PG_EDIT, PG_MAKE, PG_SET, PG_EXP, PG_PAD, PG_XEDIT, PG_ADV, PG_N };   // Volume feel gone: its B is every slider now (17 Dec)
#define MINE_MAX 8
#define MINE_BASE 100          // item ids: presets 0.., saved ones MINE_BASE + k

static lv_obj_t *s_panel, *s_scroll, *s_page[PG_N];
static int s_cur = PG_HOME, s_item;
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
    if (!haptic_ensure()) { nav_toast("No haptic motor found"); return; }   // a second look first
    if (name && !strcmp(name, HL_CLICK)) {   // UI (every tap) is Selection now (17 Dec)
        audio_click_warm();   // keeps the speaker awake while in the app
        haptic_click(HL_CLICK, true);
        return;
    }
    haptic_play_seq(q, name);
}

// ------------------------------------------------------------------ the title: "< Name" goes back
static void back_cb(lv_event_t *e) { (void)e; hlab_back(); }
static void title(lv_obj_t *pg, const char *t)
{
    lv_obj_t *h = row(pg, 64);
    lv_obj_set_style_margin_top(h, 12, 0);   // clear of the status strip (17 Dec)
    ui_sheet_title(h);
    ui_back_button(h, &inter_bold_28, 0xF2F2F2, t, back_cb, NULL, NULL);   // chevron and title: one target (ui_press, shared)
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

// ---- Chip features (16 Dec): the DA7280's extras, switchable to compare by feel
static lv_obj_t *s_res_card;
static void res_sub(void)
{
    char t[80], v[16], o[16];
    haptic_info_t h;   // the chip's own readings: supply during the last buzz, motor impedance
    haptic_info(&h);
    if (h.vdd_mv > 0) snprintf(v, sizeof(v), "%d.%02d V", h.vdd_mv / 1000, h.vdd_mv % 1000 / 10);
    else snprintf(v, sizeof(v), "no V reading");
    if (h.imp_mohm > 0) snprintf(o, sizeof(o), "%d.%d ohms", h.imp_mohm / 1000, h.imp_mohm % 1000 / 100);
    else snprintf(o, sizeof(o), "no ohms reading");
    snprintf(t, sizeof(t), "%d Hz %s \xC2\xB7 %s \xC2\xB7 %s", haptic_resonance_hz(),
             haptic_resonance_measured() ? "measured" : "datasheet", v, o);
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
static lv_obj_t *nav_card(lv_obj_t *pg, const char *name, const char *sub, int page);
static void build_settings(lv_obj_t *pg)   // Settings (17 Dec): every chip switch and the motor readings
{
    title(pg, "Settings");
    lv_obj_t *r = row(pg, 36);
    lv_obj_set_style_margin_top(r, 8, 0);
    lv_obj_align(text(r, &inter_semibold_16, C_SUB, "CHIP"), LV_ALIGN_LEFT_MID, 233 - CARD_W / 2 + 22, 0);
    s_res_card = card(pg, "Resonance", "");
    ui_press_own_haptic(s_res_card);   // it buzzes to measure
    lv_obj_add_event_cb(s_res_card, res_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_res_card, res_gone, LV_EVENT_DELETE, NULL);
    res_sub();
    chip_card(pg, "Steady strength", "Amplitude PID; LRAs rarely need it", HAPTIC_CHIP_PID);
    chip_card(pg, "Play from chip memory", "Off: streamed step by step", HAPTIC_CHIP_MEMORY);
    chip_card(pg, "Frequency tracking", "Follows the motor; needed for crisp stop", HAPTIC_CHIP_TRACKING);
    chip_card(pg, "Kick start", "Overdrive at each pulse's start", HAPTIC_CHIP_KICK);
    chip_card(pg, "Smooth drive", "A sine wave; no tracking or crisp stop", HAPTIC_CHIP_SMOOTH);
    chip_card(pg, "Click sound", "A tiny tick with Click (not in Silent)", HAPTIC_CHIP_CLICK);
    card(pg, "Sharpness", "In Edit and Make your own");
}

static int s_grp_shown;
static void build_library(lv_obj_t *pg)
{
    s_grp_shown = -1;
    title(pg, "Taps");
    lv_obj_t *r = row(pg, 30);
    lv_obj_center(text(r, &inter_semibold_16, C_SUB, "TAP TO FEEL \xE2\x80\xA2 HOLD TO TUNE"));
    int n = hl_preset_count();
    int on = hl_preset_find("Purr on"), off = hl_preset_find("Purr off");
    for (int g = 0; g < HL_GRP_N; g++)   // the same cards as before, under the mock-up's group headers
    for (int i = 0; i < n + s_mine_n; i++) {
        int item = i < n ? i : MINE_BASE + i - n;
        // Purr off shows right below Purr on (16 Dec); it stays last in the table
        if (on >= 0 && off > on && i > on && i <= off) item = i == on + 1 ? off : i - 1;
        char name[24], sub[64];
        item_name(item, name, sizeof(name));
        if ((is_mine(item) ? HL_GRP_PURR : hl_group(name)) != g) continue;
        if (g != s_grp_shown) {
            s_grp_shown = g;
            lv_obj_t *h = row(pg, 36);
            lv_obj_set_style_margin_top(h, 8, 0);
            lv_obj_t *l = text(h, &inter_semibold_16, C_SUB, HL_GROUP_NAME[g]);
            lv_obj_align(l, LV_ALIGN_LEFT_MID, 233 - CARD_W / 2 + 22, 0);
        }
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
        ui_press_own_haptic(c);   // the row plays its own pattern, no tap buzz
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)item);
        lv_obj_add_event_cb(c, card_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)item);
    }
    lv_obj_t *c = card(pg, "Make your own", "Strength, length, gap, repeats");
    lv_obj_t *plus = text(c, &lv_font_montserrat_28, C_PURPLE, LV_SYMBOL_PLUS);
    lv_obj_align(plus, LV_ALIGN_RIGHT_MID, -26, 0);
    lv_obj_add_event_cb(c, make_open_cb, LV_EVENT_CLICKED, NULL);
}

// ------------------------------------------------------------------ sliders and toggles
typedef struct {
    lv_obj_t *track, *fill, *val[2];
    int min, max, *v;
    const char *unit;
    void (*changed)(void);
    int (*disp)(int);   // what the value reads as (Sharpness: its Hz), NULL: the value itself
    void (*done)(void); // when the finger lifts (Click volume: one click at the new level)
    int start;          // the value when the finger went down
    ui_detent_t det;    // its 1 % clicks (17 Dec)
    bool quiet;         // no 1 % clicks: the Experimental Intensity / Sharpness (owner's rule), whose
                        // done plays the event itself at the new values
    bool vol;           // a volume: moved by the finger, never to it; a tap or a pull from the top edge does nothing (29 Dec)
    bool dec;           // shows the value as 0.00-1.00 (it runs 0-100)
} slider_t;
#define SLIDERS 6
static slider_t *s_sl_active;   // the slider being dragged (Volume feel reads its start)
static slider_t s_sl[SLIDERS];
static int s_sl_n;
static int s_tmp[SLIDERS];   // the sliders work on ints; changed() copies them back

static void slider_show(slider_t *s)
{
    int w = (int)((long)SLIDER_W * (*s->v - s->min) / (s->max - s->min));
    lv_obj_set_width(s->fill, w < 0 ? 0 : w);
    int v = s->disp ? s->disp(*s->v) : *s->v;
    for (int k = 0; k < 2; k++) {
        if (s->dec) lv_label_set_text_fmt(s->val[k], "%d.%02d", v / 100, v % 100);
        else lv_label_set_text_fmt(s->val[k], "%d%s", v, s->unit);
    }
}
static void slider_cb(lv_event_t *e)
{
    slider_t *s = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    // Sideways drags move the slider, up-and-down ones scroll the page (17 Dec: hard to
    // scroll past all the sliders): the first 8 px decide; a tap still sets the value where it lands.
    static lv_point_t p0;
    static int mode;   // 0 undecided, 1 the slider's, 2 the page's
    static drag_val_t dv;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) { p0 = p; mode = s->vol && drag_from_top(p.y) ? 2 : 0; s->start = *s->v; if (!s->quiet) ui_detent_begin(&s->det, *s->v, s->min, s->max); return; }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        bool tap = code == LV_EVENT_RELEASED && mode == 0 && !s->vol;
        int was = mode;
        mode = 0;
        lv_obj_add_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);
        if (!tap && !s->quiet) ui_detent_end();   // the finger lifted: no more clicks
        if (!tap && was != 1) return;
        if (!tap) { if (s->done) s->done(); return; }
    } else {
        if (mode == 2) return;
        if (mode == 0) {
            int d = drag_slide_decide(p.x - p0.x, p.y - p0.y);   // ±35° of sideways (17 Dec)
            if (d == 0) return;
            mode = d > 0 ? 1 : 2;
            if (mode == 2) return;
            lv_obj_remove_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);   // the finger drives the slider now
            drag_val_begin(&dv, *s->v, s->min, s->max, SLIDER_W, p.x);
        }
    }
    lv_area_t a;
    lv_obj_get_coords(s->track, &a);
    int v = s->vol ? drag_val_move(&dv, p.x) : s->min + (int)((long)(p.x - a.x1) * (s->max - s->min) / SLIDER_W);
    v = v < s->min ? s->min : v > s->max ? s->max : v;
    if (v != *s->v) {
        *s->v = v;
        slider_show(s);
        s_sl_active = s;
        if (code != LV_EVENT_RELEASED && !s->quiet) ui_detent_move(&s->det, v, s->min, s->max);   // dragging, not a tap
        if (s->changed) s->changed();
    }
    if (code == LV_EVENT_RELEASED && s->done) s->done();   // a tap: set and done at once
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
    lv_obj_add_flag(s->track, UI_PRESS_OWN_HAPTIC);   // a slider never sets off the tap Click (17 Dec); its own callbacks decide
    lv_obj_remove_flag(s->track, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_SCROLLABLE);   // an up-down drag scrolls the page
    lv_obj_set_ext_click_area(s->track, 6);   // keeps the sides free for scrolling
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
    ui_press_own_haptic(b);   // Feel it plays the pattern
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

// Sharpness (16 Dec): soft on the left, crisp on the right, read as the drive
// frequency; the middle is the motor's own resonance, where the chip tracks and brakes
static int sharp_hz(int v) { return hl_sharp_hz(v - HL_SHARP_MID, haptic_resonance_hz()); }
// Click volume (16 Dec): the clack's loudness, previewed with a Click as it changes
static int s_click_vol_ui;
static void click_vol_changed(void) { audio_set_click_volume(s_click_vol_ui); }
// one click where the finger lifts, at that level (16 Dec): the sound only, no buzz
// (17 Dec: no vibrate for a volume)
static void click_vol_done(void) { audio_click_at(false); }
static void click_vol_slider(lv_obj_t *pg)
{
    s_click_vol_ui = audio_click_volume();
    slider_t *s = slider(pg, "Click volume", &s_click_vol_ui, 0, 100, " %", click_vol_changed);
    s->done = click_vol_done;
    s->vol = true;
}
static void sharp_slider(lv_obj_t *pg, int *v, void (*changed)(void))
{
    slider(pg, "Sharpness", v, 0, 100, " Hz", changed)->disp = sharp_hz;
}

// ------------------------------------------------------------------ Home (17 Dec)
static void nav_card_cb(lv_event_t *e) { show_dir((int)(intptr_t)lv_event_get_user_data(e), 1); }
static lv_obj_t *nav_card(lv_obj_t *pg, const char *name, const char *sub, int page)
{
    lv_obj_t *c = card(pg, name, sub);
    lv_obj_t *ch = text(c, &lv_font_montserrat_22, 0x636366, LV_SYMBOL_RIGHT);
    lv_obj_align(ch, LV_ALIGN_RIGHT_MID, -22, 0);
    ui_card_set_trail(c, 22 + 22 + 10);
    lv_obj_add_event_cb(c, nav_card_cb, LV_EVENT_CLICKED, (void *)(intptr_t)page);
    return c;
}
static int s_strength_ui;
static void strength_done(void)   // saved when the finger lifts, then one Click at the new strength
{
    haptic_set_strength(s_strength_ui);
    click_vol_done();
}
static void build_home(lv_obj_t *pg)
{
    title(pg, "Haptics");
    s_strength_ui = haptic_strength();
    slider(pg, "Strength", &s_strength_ui, 0, 100, " %", NULL)->done = strength_done;
    click_vol_slider(pg);
    lv_obj_center(text(row(pg, 26), &inter_semibold_16, C_SUB, "0% = no click sound"));
    lv_obj_t *gap = row(pg, 10);
    (void)gap;
    // the rest behind one row (21 Dec): Strength and Click volume are what most want
    nav_card(pg, "Advanced", "Experimental, taps, chip settings", PG_ADV);
}
// Advanced: today's pages (20 Dec): Experimental first, then Taps, then Settings
static void build_adv(lv_obj_t *pg)
{
    title(pg, "Advanced");
    // Experimental (haptics phase 2, 17 Dec): orange outline and a PHASE 2 badge
    lv_obj_t *x = nav_card(pg, "Experimental", "Named haptics, like iOS", PG_EXP);
    lv_obj_set_style_border_color(x, lv_color_hex(C_ORANGE), 0);
    lv_obj_set_style_border_width(x, 2, 0);
    lv_obj_t *badge = box(x, 92, 26, 13, C_ORANGE);
    lv_obj_center(text(badge, &inter_semibold_16, 0x000000, "PHASE 2"));
    lv_obj_align(badge, LV_ALIGN_RIGHT_MID, -54, 0);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE);
    ui_card_set_trail(x, 22 + 22 + 10 + 100);
    char sub[48];
    snprintf(sub, sizeof(sub), "%d patterns%s", hl_preset_count() + s_mine_n, s_mine_n ? ", yours too" : "");
    nav_card(pg, "Taps", sub, PG_LIB);
    snprintf(sub, sizeof(sub), "Chip switches \xC2\xB7 %d Hz", haptic_resonance_hz());
    nav_card(pg, "Settings", sub, PG_SET);
}

// ------------------------------------------------------------------ Experimental (haptics phase 2)
// 17 Dec (mock-up approved): named haptics like iOS (haptic_event.h). A list in
// three sections (tap to feel, hold to edit), a Feel pad (up = intensity, right = sharpness) and an
// editor (a timeline of the haptic's events, Intensity and Sharpness for the selected one). The owner's
// rule: these two sliders and the pad never give the standard 1 % slider clicks; lifting the finger
// plays the event itself at its new values. Nothing outside this section changes.
#define C_EXP_AMBER 0xFFB340   // soft
#define C_EXP_BLUE  0xCFE3FF   // sharp
#define C_EXP_SAVE  0x0A84FF
#define XMINE_MAX 6
typedef struct { uint8_t i, s; } xmine_t;   // a Feel pad haptic: one transient
static xmine_t s_xmine[XMINE_MAX];
static int s_xmine_n = -1;
static int s_xitem;         // the editor's haptic: 0.. named, XMINE_BASE + k a saved pad one
#define XMINE_BASE 100
static int s_xsel;          // the selected event in the editor
static hx_event_t s_xev[HX_EV_MAX];
static int s_xev_n;
static int s_xi, s_xs;      // the editor's sliders, 0-100
static lv_obj_t *s_xbar[HX_EV_MAX];

static void xmine_load(void)
{
    if (s_xmine_n >= 0) return;
    s_xmine_n = 0;
    nvs_handle_t h;
    size_t sz = sizeof(s_xmine);
    if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, "hx_mine1", s_xmine, &sz) == ESP_OK) s_xmine_n = (int)(sz / sizeof(xmine_t));
        nvs_close(h);
    }
}
static void xmine_save(void)
{
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "hx_mine1", s_xmine, s_xmine_n * sizeof(xmine_t));
    nvs_commit(h);
    nvs_close(h);
}
static uint32_t x_mix(int s)   // amber (soft) -> white-blue (sharp)
{
    lv_color_t c = lv_color_mix(lv_color_hex(C_EXP_BLUE), lv_color_hex(C_EXP_AMBER), (uint8_t)(s * 255 / 100));
    return lv_color_to_u32(c) & 0xFFFFFF;
}
static void x_tap(int i, int s, const char *name)   // one transient at these values
{
    hx_event_t e = { HX_TRANSIENT, (uint8_t)i, (uint8_t)s, 0, 0, 0, 0, NULL, 0, NULL, 0 };
    hx_pattern_t p = { name, HX_SOUND_NONE, 1, &e };
    if (haptic_ensure()) haptic_play_events(&p);
}
// the item's events as they play now (named: with its saved edits)
static int x_events(int item, hx_event_t *ev, const char **name, uint8_t *sound)
{
    if (item >= XMINE_BASE) {
        xmine_t m = s_xmine[item - XMINE_BASE];
        ev[0] = (hx_event_t){ HX_TRANSIENT, m.i, m.s, 0, 0, 0, 0, NULL, 0, NULL, 0 };
        static char nm[16];
        snprintf(nm, sizeof(nm), "Mine %d", item - XMINE_BASE + 1);
        *name = nm;
        *sound = HX_SOUND_NONE;
        return 1;
    }
    const hx_pattern_t *d = hx_named(item);
    hx_edit_t ed[HX_EV_MAX];
    haptic_hx_edits(item, ed);
    *name = d->name;
    *sound = d->sound;
    return hx_apply(d, ed, ev);
}
static void x_play_item(int item)
{
    hx_event_t ev[HX_EV_MAX];
    const char *name;
    uint8_t snd;
    int n = x_events(item, ev, &name, &snd);
    hx_pattern_t p = { name, snd, (uint8_t)n, ev };
    if (haptic_ensure()) haptic_play_events(&p);
}
static void x_row_cb(lv_event_t *e)
{
    int item = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) { s_xitem = item; s_xsel = 0; show_dir(PG_XEDIT, 1); return; }
    x_play_item(item);   // on touch-down: real time (17 Dec); a hold then opens the editor
}
// a dot per event: size = intensity, colour amber -> white-blue with sharpness; a buzz is a pill
static void x_glyph(lv_obj_t *c, const hx_event_t *ev, int n)
{
    lv_obj_t *g = plain(c);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE);
    int x = 0;   // placed here, the box as wide as they are: a content-sized flex came out one dot wide and cut the rest (29 Dec)
    for (int k = 0; k < n && k < 6; k++) {
        int d = 6 + ev[k].i * 12 / 100;
        int w = ev[k].kind == HX_CONTINUOUS ? d + (ev[k].dur_ms > 300 ? 40 : ev[k].dur_ms / 8) : d;
        lv_obj_align(box(g, w, d, LV_RADIUS_CIRCLE, x_mix(ev[k].s)), LV_ALIGN_LEFT_MID, x, 0);
        x += w + 5;
    }
    lv_obj_set_size(g, x > 5 ? x - 5 : 1, 30);
    lv_obj_align(g, LV_ALIGN_RIGHT_MID, -22, 0);
}
static const char *x_use(const char *name)
{
    static const char *const U[][2] = {
        { "selection", "Dials, pickers, steps" }, { "light", "A small tap" }, { "medium", "A button press" },
        { "heavy", "A big press, a drop" }, { "soft", "A soft landing, rings a little" }, { "rigid", "A hard, short knock" },
        { "success", "It worked" }, { "warning", "Careful" }, { "error", "It didn't work" },
        { "silent.on", "The ring switch, to Silent" }, { "silent.off", "Back to sound" }, { "purr", "Faint, full, faint" },
        { "music.up", "Volume up" }, { "music.down", "Volume down" },
        { "thinking", "While Puffs thinks" }, { "text", "Each block of text" } };
    for (size_t k = 0; k < sizeof(U) / sizeof(U[0]); k++) if (!strcmp(U[k][0], name)) return U[k][1];
    return "";
}
static const char *x_title(const char *name)   // "silent.on" -> "Silent on"
{
    static char t[24];
    snprintf(t, sizeof(t), "%s", name);
    for (char *c = t; *c; c++) if (*c == '.') *c = ' ';
    if (t[0] >= 'a' && t[0] <= 'z') t[0] -= 32;
    return t;
}
static void x_section(lv_obj_t *pg, const char *t)
{
    lv_obj_t *r = row(pg, 36);
    lv_obj_align(text(r, &inter_semibold_16, C_SUB, t), LV_ALIGN_LEFT_MID, 233 - CARD_W / 2 + 22, 6);
}
static void x_row(lv_obj_t *pg, int item)
{
    hx_event_t ev[HX_EV_MAX];
    const char *name;
    uint8_t snd;
    int n = x_events(item, ev, &name, &snd);
    lv_obj_t *c = card(pg, item >= XMINE_BASE ? name : x_title(name), item >= XMINE_BASE ? "From the Feel pad" : x_use(name));
    lv_obj_add_flag(c, UI_PRESS_OWN_HAPTIC);   // the row plays its own haptic, never the tap Click
    ui_card_set_trail(c, 22 + 90);
    x_glyph(c, ev, n);
    lv_obj_add_event_cb(c, x_row_cb, LV_EVENT_PRESSED, (void *)(intptr_t)item);
    lv_obj_add_event_cb(c, x_row_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)item);
}
static void build_exp(lv_obj_t *pg)
{
    xmine_load();
    title(pg, "Experimental");
    lv_obj_t *r = row(pg, 30);
    lv_obj_center(text(r, &inter_semibold_16, C_ORANGE, "TAP TO FEEL \xC2\xB7 HOLD TO EDIT"));
    nav_card(pg, "Feel pad", "Drag to feel intensity and sharpness", PG_PAD);
    static const char *const SEC[] = { "IMPACTS", "NOTIFICATIONS", "PUFFS" };
    static const char *const FIRST[] = { "selection", "success", "silent.on" };
    for (int i = 0, sec = 0; i < hx_named_count(); i++) {
        if (sec < 3 && !strcmp(hx_named(i)->name, FIRST[sec])) x_section(pg, SEC[sec++]);
        x_row(pg, i);
    }
    if (s_xmine_n > 0) {
        x_section(pg, "YOURS");
        for (int k = 0; k < s_xmine_n; k++) x_row(pg, XMINE_BASE + k);
    }
}

// ---- the Feel pad: up = intensity, right = sharpness; a tap every HX_PAD_STEP_PX, at most every HX_PAD_GAP_MS
#define PAD_W 300
#define PAD_H 220
#define KNOB  30
static lv_obj_t *s_pad, *s_knob, *s_pad_read;
static int s_pad_i = 72, s_pad_s = 68;
static lv_point_t s_pad_last;
static int64_t s_pad_at;
static void pad_show(void)
{
    lv_obj_set_pos(s_knob, s_pad_s * (PAD_W - KNOB) / 100, (100 - s_pad_i) * (PAD_H - KNOB) / 100);
    lv_label_set_text_fmt(s_pad_read, "Intensity %d.%02d   Sharpness %d.%02d", s_pad_i / 100, s_pad_i % 100, s_pad_s / 100, s_pad_s % 100);
}
static void pad_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) { lv_obj_add_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE); return; }
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_area_t a;
    lv_obj_get_coords(s_pad, &a);
    int x = p.x - a.x1 - KNOB / 2, y = p.y - a.y1 - KNOB / 2;
    x = x < 0 ? 0 : x > PAD_W - KNOB ? PAD_W - KNOB : x;
    y = y < 0 ? 0 : y > PAD_H - KNOB ? PAD_H - KNOB : y;
    s_pad_s = x * 100 / (PAD_W - KNOB);
    s_pad_i = 100 - y * 100 / (PAD_H - KNOB);
    if (s_pad_i < 1) s_pad_i = 1;
    pad_show();
    int64_t now = esp_timer_get_time();
    if (code == LV_EVENT_PRESSED) {
        lv_obj_remove_flag(s_scroll, LV_OBJ_FLAG_SCROLLABLE);   // the finger drives the pad, not the page
        s_pad_last = p;
        s_pad_at = now;
        x_tap(s_pad_i, s_pad_s, "pad");
        return;
    }
    int travel = abs(p.x - s_pad_last.x) + abs(p.y - s_pad_last.y);
    if (hx_pad_should_play(travel, (int)((now - s_pad_at) / 1000))) {
        s_pad_last = p;
        s_pad_at = now;
        x_tap(s_pad_i, s_pad_s, "pad");
    }
}
static void pad_save_cb(lv_event_t *e)
{
    (void)e;
    xmine_load();
    if (s_xmine_n >= XMINE_MAX) { memmove(&s_xmine[0], &s_xmine[1], (XMINE_MAX - 1) * sizeof(xmine_t)); s_xmine_n--; }
    s_xmine[s_xmine_n++] = (xmine_t){ (uint8_t)s_pad_i, (uint8_t)s_pad_s };
    xmine_save();
    char msg[40];
    snprintf(msg, sizeof(msg), "Saved as Mine %d", s_xmine_n);
    nav_toast(msg);
    show_dir(PG_EXP, -1);
}
static void build_pad(lv_obj_t *pg)
{
    title(pg, "Feel pad");
    lv_obj_t *r = row(pg, PAD_H + 16);
    s_pad = box(r, PAD_W, PAD_H, 24, C_EXP_AMBER);
    lv_obj_center(s_pad);
    lv_obj_set_style_bg_grad_color(s_pad, lv_color_hex(0x5AA0FF), 0);
    lv_obj_set_style_bg_grad_dir(s_pad, LV_GRAD_DIR_HOR, 0);
    for (int k = 1; k < 4; k++) {   // a faint grid
        lv_obj_t *v = box(s_pad, 1, PAD_H, 0, 0xFFFFFF);
        lv_obj_set_pos(v, k * PAD_W / 4, 0);
        lv_obj_set_style_bg_opa(v, LV_OPA_20, 0);
        if (k < 3) {
            lv_obj_t *h = box(s_pad, PAD_W, 1, 0, 0xFFFFFF);
            lv_obj_set_pos(h, 0, k * PAD_H / 3);
            lv_obj_set_style_bg_opa(h, LV_OPA_20, 0);
        }
    }
    lv_obj_align(text(s_pad, &inter_semibold_16, 0x000000, "Strong"), LV_ALIGN_TOP_LEFT, 14, 10);
    lv_obj_align(text(s_pad, &inter_semibold_16, 0x000000, "Faint"), LV_ALIGN_BOTTOM_LEFT, 14, -10);
    lv_obj_align(text(s_pad, &inter_semibold_16, 0x000000, "Sharp"), LV_ALIGN_BOTTOM_RIGHT, -14, -10);
    s_knob = box(s_pad, KNOB, KNOB, LV_RADIUS_CIRCLE, 0xFFFFFF);
    lv_obj_set_style_border_color(s_knob, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(s_knob, 3, 0);
    lv_obj_add_flag(s_pad, LV_OBJ_FLAG_CLICKABLE | UI_PRESS_OWN_HAPTIC | UI_DRAG_OWN_VERTICAL);   // a pull on it never closes Haptics   // its taps are its own: never the tap Click or slider clicks
    lv_obj_remove_flag(s_pad, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_pad, pad_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_pad, pad_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_pad, pad_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_pad, pad_cb, LV_EVENT_PRESS_LOST, NULL);
    r = row(pg, 36);
    s_pad_read = text(r, &inter_regular_17, C_SUB, "");
    lv_obj_center(s_pad_read);
    pad_show();
    r = row(pg, 76);
    lv_obj_center(pill(r, 260, 56, C_EXP_SAVE, "Save as new haptic", pad_save_cb, NULL));
}

// ---- the editor: the haptic's events on a timeline; Intensity and Sharpness for the selected one
#define TL_W 360
#define TL_H 70
static int x_total_ms(void)
{
    int t = 0;
    for (int k = 0; k < s_xev_n; k++) {
        int end = s_xev[k].at_ms + (s_xev[k].kind == HX_CONTINUOUS ? s_xev[k].dur_ms : 10);
        if (end > t) t = end;
    }
    return t < 10 ? 10 : t;
}
static void x_bars_show(void)
{
    int total = x_total_ms();
    for (int k = 0; k < s_xev_n; k++) {
        lv_obj_t *b = s_xbar[k];
        if (!b) continue;
        int h = 14 + s_xev[k].i * (TL_H - 20) / 100;
        int w = s_xev[k].kind == HX_CONTINUOUS ? 10 + s_xev[k].dur_ms * (TL_W - 20) / total : 10;
        lv_obj_set_size(b, w, h);
        lv_obj_set_pos(b, s_xev[k].at_ms * (TL_W - 20) / total, TL_H - h);
        lv_obj_set_style_bg_color(b, lv_color_hex(x_mix(s_xev[k].s)), 0);
        lv_obj_set_style_border_width(b, k == s_xsel ? 3 : 0, 0);
    }
}
static void x_bar_cb(lv_event_t *e)
{
    s_xsel = (int)(intptr_t)lv_event_get_user_data(e);
    s_xi = s_xev[s_xsel].i;
    s_xs = s_xev[s_xsel].s;
    for (int k = 0; k < s_sl_n; k++) slider_show(&s_sl[k]);
    x_bars_show();
    x_tap(s_xi < 1 ? 1 : s_xi, s_xs, "edit");   // the event, felt as the finger lands on it
}
static void x_play_edit(void)
{
    const char *name;
    uint8_t snd;
    hx_event_t tmp[HX_EV_MAX];
    x_events(s_xitem, tmp, &name, &snd);
    hx_pattern_t p = { name, snd, (uint8_t)s_xev_n, s_xev };
    if (haptic_ensure()) haptic_play_events(&p);
}
// Live while dragging (17 Dec: it played only after the finger lifted): every value
// change plays the event at its new values, at most every HX_PAD_GAP_MS. Still no 1 % detents.
static int64_t s_x_at;
static void x_changed(void)
{
    s_xev[s_xsel].i = (uint8_t)(s_xi < 1 ? 1 : s_xi);
    s_xev[s_xsel].s = (uint8_t)s_xs;
    x_bars_show();
    int64_t now = esp_timer_get_time();
    if (hx_pad_should_play(HX_PAD_STEP_PX, (int)((now - s_x_at) / 1000))) {
        s_x_at = now;
        x_tap(s_xev[s_xsel].i, s_xev[s_xsel].s, "edit");
    }
}
static void x_done(void) { s_xev[s_xsel].i = (uint8_t)(s_xi < 1 ? 1 : s_xi); s_xev[s_xsel].s = (uint8_t)s_xs; x_bars_show(); }
static void x_play_cb(lv_event_t *e) { (void)e; x_play_edit(); }
static void x_save_cb(lv_event_t *e)
{
    (void)e;
    if (s_xitem >= XMINE_BASE) {
        s_xmine[s_xitem - XMINE_BASE] = (xmine_t){ s_xev[0].i, s_xev[0].s };
        xmine_save();
    } else {
        hx_edit_t ed[HX_EV_MAX];
        memset(ed, 0xFF, sizeof(ed));
        for (int k = 0; k < s_xev_n; k++) ed[k] = (hx_edit_t){ s_xev[k].i, s_xev[k].s };
        haptic_hx_save(s_xitem, ed);
    }
    nav_toast("Saved");
}
static void x_reset_cb(lv_event_t *e)
{
    (void)e;
    if (s_xitem >= XMINE_BASE) return;
    haptic_hx_save(s_xitem, NULL);
    nav_toast("Back to the default");
    show(PG_XEDIT);
}
static void build_xedit(lv_obj_t *pg)
{
    xmine_load();
    const char *name;
    uint8_t snd;
    s_xev_n = x_events(s_xitem, s_xev, &name, &snd);
    if (s_xsel >= s_xev_n) s_xsel = 0;
    title(pg, s_xitem >= XMINE_BASE ? name : x_title(name));
    lv_obj_t *r = row(pg, TL_H + 56);
    lv_obj_t *tl = box(r, CARD_W, TL_H + 44, 22, C_CARD);
    lv_obj_center(tl);
    lv_obj_t *lane = plain(tl);
    lv_obj_set_size(lane, TL_W, TL_H);
    lv_obj_align(lane, LV_ALIGN_TOP_MID, 0, 8);
    memset(s_xbar, 0, sizeof(s_xbar));
    for (int k = 0; k < s_xev_n; k++) {
        lv_obj_t *b = box(lane, 10, 10, s_xev[k].kind == HX_CONTINUOUS ? 8 : 3, C_EXP_AMBER);
        lv_obj_set_style_border_color(b, lv_color_hex(C_PURPLE), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | UI_PRESS_OWN_HAPTIC);
        lv_obj_set_ext_click_area(b, 10);
        lv_obj_add_event_cb(b, x_bar_cb, LV_EVENT_PRESSED, (void *)(intptr_t)k);
        s_xbar[k] = b;
    }
    lv_obj_align(text(tl, &inter_regular_17, C_SUB, "0 ms"), LV_ALIGN_BOTTOM_LEFT, 30, -8);
    char t[16];
    snprintf(t, sizeof(t), "%d ms", x_total_ms());
    lv_obj_align(text(tl, &inter_regular_17, C_SUB, t), LV_ALIGN_BOTTOM_RIGHT, -30, -8);
    x_bars_show();
    s_xi = s_xev[s_xsel].i;
    s_xs = s_xev[s_xsel].s;
    slider_t *si = slider(pg, "Intensity", &s_xi, 0, 100, "", x_changed);
    slider_t *ss = slider(pg, "Sharpness", &s_xs, 0, 100, "", x_changed);
    si->quiet = ss->quiet = true;   // the owner's rule: no standard 1 % clicks here...
    si->dec = ss->dec = true;
    si->done = ss->done = x_done;   // ...the event itself plays live as they move (x_changed, every 60 ms at most)
    slider_show(si);
    slider_show(ss);
    r = row(pg, 76);
    lv_obj_t *pl = pill(r, 120, 56, C_PILL, "Play", x_play_cb, NULL);
    lv_obj_align(pl, LV_ALIGN_CENTER, -70, 0);
    lv_obj_add_flag(pl, UI_PRESS_OWN_HAPTIC);   // it plays the haptic, no tap Click in front
    lv_obj_t *sv = pill(r, 120, 56, C_EXP_SAVE, "Save", x_save_cb, NULL);
    lv_obj_align(sv, LV_ALIGN_CENTER, 70, 0);
    if (s_xitem < XMINE_BASE) {
        r = row(pg, 60);
        lv_obj_center(pill(r, 140, 44, C_TRACK, "Reset", x_reset_cb, NULL));
    }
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
    lv_obj_t *fb = pill(r, 180, 56, C_PILL, "Feel it", edit_feel_cb, NULL);
    ui_press_own_haptic(fb);   // Feel it plays the pattern
    lv_obj_center(fb);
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
    lv_obj_t *fb = pill(r, 180, 56, C_PILL, "Feel it", make_feel_cb, NULL);
    ui_press_own_haptic(fb);   // Feel it plays the pattern
    lv_obj_center(fb);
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
// iOS-style page change (16 Dec): back slides the page out to the right over the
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
// The page a page goes back to (-1: Settings). Pages on the way back stay built while their
// sub-page is open (hidden, not deleted), so a swipe back can show them underneath (17 Dec);
// they're rebuilt when gone back to, so their sliders and state are fresh.
static int parent_of(int pg)
{
    switch (pg) {
    case PG_LIB: case PG_SET: case PG_EXP: return PG_ADV;
    case PG_ADV: return PG_HOME;
    case PG_PAD: case PG_XEDIT: return PG_EXP;
    case PG_FEEL: case PG_MAKE: return PG_LIB;
    case PG_EDIT: return PG_FEEL;
    default: return -1;
    }
}
static bool on_way_back(int k, int pg)
{
    for (int p = parent_of(pg); p >= 0; p = parent_of(p)) if (p == k) return true;
    return false;
}
static void slide_done(lv_anim_t *a)
{
    (void)a;
    if (!s_leaving) return;
    int lk = -1;
    for (int k = 0; k < PG_N; k++) if (s_page[k] == s_leaving) lk = k;
    if (lk < 0 || !on_way_back(lk, s_cur)) lv_obj_clean(s_leaving);   // a page on the way back stays built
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
// button whose callback is still running (a crash on 16 Dec was heap corruption in the UI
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
    int eff = page == PG_EDIT && is_mine(s_item) ? PG_FEEL : page;   // a saved preset's Edit is its Feel page
    s_preview = s_caption = NULL;
    s_sl_n = 0;
    s_sl_active = NULL;
    ui_detent_end();   // clicks left over from a slider stop with the page
    if (s_playing) { s_playing = NULL; lv_timer_pause(s_play_timer); }
    for (int k = 0; k < PG_N; k++) {
        if (slide && k == from) continue;
        if (k != eff && on_way_back(k, eff) && lv_obj_get_child_count(s_page[k])) {   // kept for a swipe back
            lv_obj_add_flag(s_page[k], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clean(s_page[k]);
        if (k == page) lv_obj_remove_flag(s_page[k], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_page[k], LV_OBJ_FLAG_HIDDEN);
    }
    switch (page) {
    case PG_HOME: build_home(s_page[page]); break;
    case PG_LIB: build_library(s_page[page]); break;
    case PG_SET: build_settings(s_page[page]); break;
    case PG_FEEL: build_feel(s_page[page]); break;
    case PG_EDIT: if (is_mine(s_item)) { s_cur = PG_FEEL; build_feel(s_page[PG_FEEL]); } else build_edit(s_page[page]); break;
    case PG_MAKE: build_make(s_page[page]); break;
    case PG_EXP: build_exp(s_page[page]); break;
    case PG_PAD: build_pad(s_page[page]); break;
    case PG_XEDIT: build_xedit(s_page[page]); break;
    case PG_ADV: build_adv(s_page[page]); break;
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
    int p = parent_of(s_cur);
    if (p < 0) nav_hlab_to_settings();
    else show_dir(p, -1);
}

// Swipe back follows the finger (ui_page_follow_back, shared): the kept page it goes back to is
// lifted out of the column, behind it, while the finger moves the page.
static lv_obj_t *s_hb_pg;
static int s_hb_to = -1;
static bool hb_can(void)
{
    int p = parent_of(s_cur);
    return p >= 0 && !s_leaving && s_pend_page < 0 && lv_obj_get_child_count(s_page[p]);
}
static lv_obj_t *hb_under(void)
{
    s_hb_to = parent_of(s_cur);
    lv_obj_t *pg = s_hb_pg = s_page[s_hb_to];
    lv_obj_set_parent(pg, s_panel);
    lv_obj_move_to_index(pg, 0);   // behind the column
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_pos(pg, 0, 40);     // where it sits at the top of the column
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_HIDDEN);
    return pg;
}
static void hb_put_back(void)
{
    lv_obj_t *pg = s_hb_pg;
    s_hb_pg = NULL;
    if (!pg) return;
    lv_obj_add_flag(pg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_parent(pg, s_scroll);
    lv_obj_set_pos(pg, 0, 0);
}
static void hb_done(void) { int p = s_hb_to; hb_put_back(); if (p >= 0) show_now(p, 0); }
static void hb_cancel(void) { hb_put_back(); }
static const ui_back_t s_hb = { hb_can, hb_under, hb_done, hb_cancel };

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) hlab_back();   // a swipe right: back, like Settings
}

// The panel is a child of home, never a screen of its own: lv_screen_active() was always home, so this
// said "not showing", every row tap also queued a tap Click, and the Click cut the row's pattern short
// (16 Dec: Music up / down no longer right). Shown = not hidden and on the glass.
bool hlab_showing(void) { return s_panel && lv_obj_is_visible(s_panel); }
void hlab_build(lv_obj_t *panel)
{
    s_panel = panel;
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    mine_load();
    s_scroll = lv_obj_create(panel);
    lv_obj_remove_style_all(s_scroll);
    // full height (17 Dec: the bottom tenth was black); the swipe-up-to-close strip is a
    // see-through layer on top that hands its touches to the panel, as the bare strip did
    lv_obj_set_size(s_scroll, 466, 466);
    lv_obj_set_pos(s_scroll, 0, 0);
    lv_obj_set_flex_flow(s_scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_scroll, UI_SHEET_TOP, 0);   // below the grab bar
    lv_obj_set_style_pad_bottom(s_scroll, 70, 0);
    lv_obj_add_flag(s_scroll, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    ui_meas_scroll(s_scroll, "haptics scroll");   // tear meter (27 Dec)
    ui_page_follow_back(s_scroll, &s_hb);   // follows the finger: rubber band, a short page stretches, swipe back (ui_drag, shared)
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
    // no close strip at the bottom edge: a pull down closes every app (nav.c pull_down_tick, 20 Dec)
    s_play_timer = lv_timer_create(play_timer_cb, 40, NULL);
    lv_timer_pause(s_play_timer);
}

void hlab_shown(void) { audio_click_warm(); show(PG_HOME); }
void hlab_freed(void)   // (every open starts at its first page: nothing to remember)
{
    lv_async_call_cancel(show_async, NULL);
    s_pend_page = -1;
    if (s_play_timer) lv_timer_delete(s_play_timer);
    GONE(s_play_timer); GONE(s_panel); GONE(s_scroll); GONE(s_page); GONE(s_preview); GONE(s_caption); GONE(s_playing);
    GONE(s_res_card); GONE(s_sl_active); GONE(s_sl); GONE(s_xbar); GONE(s_pad); GONE(s_knob); GONE(s_pad_read);
    GONE(s_shape_btn); GONE(s_leaving); GONE(s_coming); GONE(s_hb_pg);
    s_sl_n = 0;
    s_cur = PG_HOME;
}

bool hlab_show(const char *what)
{
    if (!what || !*what) { show(PG_HOME); return true; }
    if (!strcmp(what, "advanced")) { show(PG_ADV); return true; }
    if (!strcmp(what, "taps")) { show(PG_LIB); return true; }
    if (!strcmp(what, "settings")) { show(PG_SET); return true; }
    if (!strcmp(what, "make")) { show(PG_MAKE); return true; }
    int i;
    if (sscanf(what, "feel:%d", &i) == 1 && hl_preset(i)) { s_item = i; show(PG_FEEL); return true; }
    if (sscanf(what, "edit:%d", &i) == 1 && hl_preset(i)) { s_item = i; show(PG_EDIT); return true; }
    return false;
}
