// ui_status.c: see ui_status.h. One strip, made once on the top layer, never per screen. Each setter
// compares with what is drawn and touches LVGL only on a change, so a redraw is just the strip's own
// small area. No timer of its own: the state comes from where it already changes (Silent's toggle,
// the Wi-Fi events, the main loop's power reading).
#include "ui_status.h"
#include "ui_status_logic.h"
#include "ui_glass_logic.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "others/snapshot/lv_snapshot.h"
#include <string.h>
#include <time.h>
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "bsp/esp-bsp.h"

LV_FONT_DECLARE(inter_semibold_16);
extern const lv_image_dsc_t icon_bell_slash_20;

#define STRIP_Y     14
#define STRIP_H     26
_Static_assert(STRIP_Y + STRIP_H == UI_STATUS_BOTTOM, "ui_status.h UI_STATUS_BOTTOM");

#define C_ORANGE    0xFF9F0A
#define C_WHITE     0xFFFFFF
#define C_GREY      0x636366
#define C_RED       0xFF453A
#define C_DRAW      0xAF52DE   // the drawing badge's purple (nav.c CAMCARD_C_DRAW)
#define C_MUSIC     0x30D158   // the music badge's green
#define BAT_W       28
#define BAT_H       14

static lv_obj_t *s_strip, *s_time, *s_silent, *s_wifi, *s_wifi_x, *s_bat, *s_bat_fill, *s_bat_nub, *s_bolt, *s_pct;
// wanted (set from any task) and drawn (LVGL side)
static volatile bool s_w_silent, s_w_wifi;
static volatile int s_w_pct = -1;
static volatile bool s_w_chg;
static volatile int s_w_hold;
static volatile bool s_w_notime;
static int s_d_notime = -1;
static bool s_d_silent, s_d_wifi;
static int s_d_hold = -1;
static ui_status_batt_t s_d_bat = { -1, false, false, false };
static bool s_drawn_once;
static volatile bool s_stale;
static int s_d_min = -2;   // the minute drawn (-1: clock not set)

// Voice strip's status pill (owner, 19 Dec 12:46-12:47 PM, option A, status-pill.png): on every screen
// while Voice strip is on, in place of the strip. One glass pill at the top centre, y 16, 30 px tall:
// the orange dot and "N alerts", a divider, then the battery (its fill only: no percent, no time, no
// Wi-Fi). No alerts: the battery alone. Display only, no tap (19 Dec 2:29 PM; the pull down on home opens Alerts). It is one picture, made again only when
// the count or the battery's state changes (rung 2); the frost is a tint baked into it (no blur).
#define PILL_Y      16
#define PILL_H      30
#define PILL_PADX   14
#define PILL_TINT_A 179   // ~70%: flat semi-transparent grey (owner, 19 Dec 1:11 PM: no bevel, no glass)
// On home it goes bare: the icons and text only, no grey (owner, 19 Dec 3:57 PM: "visual clutter"); every
// other screen keeps the grey. So the grey is its own rounded box under the picture (s_pill_bg), shown or not,
// and the picture is made once for both (no remake on a change of screen). One place on every screen (owner
// 20 Dec 1:49 PM: dragging the drawer up, home's pill sat higher than the app's and jumped; it was 5 px up on home)
_Static_assert(PILL_Y + PILL_H == UI_PILL_BOTTOM, "ui_status.h UI_PILL_BOTTOM");
static lv_obj_t *s_pill, *s_park, *s_pill_bg;
static volatile bool s_w_home;
static int s_d_home = -1, s_pill_w;
static lv_image_dsc_t s_pill_dsc;
static uint8_t *s_pill_buf;
static volatile bool s_w_pillmode;
static volatile int s_w_alerts;
static volatile bool s_w_drawing;   // a picture is being made: "Drawing" in place of the alerts (22 Dec 8:29 AM)
static volatile bool s_w_updating;  // an install coming in: "Updating" the same way (28 Dec; "Drawing" first)
static void (*volatile s_open_alerts)(void);
static int s_d_alerts = -1, s_d_pillmode = -1, s_d_drawing = -1;
// music's words (27 Dec): copied in under s_music_mux, any task; s_w_music_v counts the changes
#define MUSIC_TEXT_MAX 48
static portMUX_TYPE s_music_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_w_music[MUSIC_TEXT_MAX];
static volatile unsigned s_w_music_v;
static void (*volatile s_music_tap)(void);
static unsigned s_d_music_v;
static bool s_d_music_tap;
// "Drawing"'s three dots go round (22 Dec): three 4 px dots of their own over the baked pill, where it left them a gap;
// every DOTS_MS one more lights (one, two, three, again). Only their own 18 x 4 px redraws; the timer runs only then
#define DOTS_MS  400
#define DOT_DIM  70
static lv_obj_t *s_dots, *s_dot[3];
static lv_timer_t *s_dots_timer;
static int s_dots_x, s_dots_y, s_dots_n;   // where the gap is in the pill's picture; how many are lit
static ui_status_batt_t s_d_pbat = { -1, false, false, false };
static bool s_d_psilent;
// the time, h:mm (12-hour, local), as the drawer's row had it; -1 until the clock is set
static int now_min(void)
{
    time_t t = time(NULL);
    if (t < 1735689600) return -1;   // before 2026: not set yet
    struct tm tm;
    localtime_r(&t, &tm);
    return tm.tm_hour * 60 + tm.tm_min;
}   // a change found the display busy: the next battery reading draws it

static lv_obj_t *bare(lv_obj_t *par)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static void show(lv_obj_t *o, bool on)
{
    if (on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *pill_box(lv_obj_t *par, int w, int h, uint32_t col, lv_opa_t opa, int r)
{
    lv_obj_t *o = bare(par);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_style_radius(o, r, 0);
    return o;
}

// The pill's picture: its row of contents laid out by LVGL off screen and pictured, over the glass
static bool pill_bake(int n, ui_status_batt_t b, bool sil, int drawing, const char *music)   // drawing: 1 Drawing, 2 Updating
{
    lv_obj_t *dots = NULL;
    lv_obj_t *row = bare(s_park);
    lv_obj_set_size(row, LV_SIZE_CONTENT, PILL_H);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 8, 0);
    if (drawing) {   // the purple pencil badge, "Drawing" and three dots: the one sign a drawing is on its way
        lv_obj_t *bd = pill_box(row, 20, 20, C_DRAW, LV_OPA_COVER, LV_RADIUS_CIRCLE);
        lv_obj_t *g = lv_label_create(bd);
        lv_obj_set_style_text_font(g, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(g, lv_color_hex(C_WHITE), 0);
        lv_label_set_text(g, drawing == 2 ? LV_SYMBOL_DOWNLOAD : LV_SYMBOL_EDIT);
        lv_obj_center(g);
        lv_obj_t *l = lv_label_create(row);
        lv_obj_set_style_text_font(l, &inter_semibold_16, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(C_WHITE), 0);
        lv_label_set_text(l, drawing == 2 ? "Updating" : "Drawing");
        dots = bare(row);   // a gap the dots' size: they're s_dot, over the picture, so they can move
        lv_obj_set_size(dots, 3 * 4 + 2 * 3, 4);
        lv_obj_set_style_margin_left(dots, -4, 0);
        lv_obj_t *dv = pill_box(row, 1, 16, C_WHITE, 64, 0);   // the divider, 25% white
        lv_obj_set_style_margin_hor(dv, 2, 0);
    } else if (*music) {   // the green note badge and music's words (27 Dec)
        lv_obj_t *bd = pill_box(row, 20, 20, C_MUSIC, LV_OPA_COVER, LV_RADIUS_CIRCLE);
        lv_obj_t *g = lv_label_create(bd);
        lv_obj_set_style_text_font(g, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(g, lv_color_hex(C_WHITE), 0);
        lv_label_set_text(g, LV_SYMBOL_AUDIO);
        lv_obj_center(g);
        lv_obj_t *l = lv_label_create(row);
        lv_obj_set_style_text_font(l, &inter_semibold_16, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(C_WHITE), 0);
        lv_label_set_text(l, music);
        lv_obj_t *dv = pill_box(row, 1, 16, C_WHITE, 64, 0);   // the divider, 25% white
        lv_obj_set_style_margin_hor(dv, 2, 0);
    } else if (n > 0) {
        pill_box(row, 10, 10, C_ORANGE, LV_OPA_COVER, LV_RADIUS_CIRCLE);
        lv_obj_t *l = lv_label_create(row);
        lv_obj_set_style_text_font(l, &inter_semibold_16, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(C_WHITE), 0);
        if (n == 1) lv_label_set_text(l, "1 alert");
        else lv_label_set_text_fmt(l, "%d alerts", n > 99 ? 99 : n);
        lv_obj_t *dv = pill_box(row, 1, 16, C_WHITE, 64, 0);   // the divider, 25% white
        lv_obj_set_style_margin_hor(dv, 2, 0);
    }
    if (sil) {   // Silent: the orange bell with a slash, only while on (as the strip had it)
        lv_obj_t *bell = lv_image_create(row);
        lv_image_set_src(bell, &icon_bell_slash_20);
        lv_obj_set_size(bell, 20, 20);
        lv_obj_set_style_image_recolor(bell, lv_color_hex(C_ORANGE), 0);
        lv_obj_set_style_image_recolor_opa(bell, LV_OPA_COVER, 0);
    }
    if (b.known) {
        uint32_t c = b.low ? C_RED : C_WHITE;
        lv_obj_t *bw = bare(row);
        lv_obj_set_size(bw, BAT_W + 3, BAT_H);
        lv_obj_t *bo = bare(bw);
        lv_obj_set_size(bo, BAT_W, BAT_H);
        lv_obj_set_style_border_width(bo, 2, 0);
        lv_obj_set_style_border_color(bo, lv_color_hex(c), 0);
        lv_obj_set_style_radius(bo, 4, 0);
        lv_obj_t *f = pill_box(bo, ui_status_fill_px(b, BAT_W - 6), BAT_H - 6, c, LV_OPA_COVER, 1);
        lv_obj_align(f, LV_ALIGN_LEFT_MID, 1, 0);
        lv_obj_t *nub = pill_box(bw, 2, 6, c, LV_OPA_COVER, 0);
        lv_obj_align(nub, LV_ALIGN_RIGHT_MID, 0, 0);
        if (b.charging) {
            lv_obj_t *bolt = lv_label_create(row);
            lv_obj_set_style_text_font(bolt, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_color(bolt, lv_color_hex(C_WHITE), 0);
            lv_label_set_text(bolt, LV_SYMBOL_CHARGE);
            lv_obj_set_style_margin_left(bolt, -4, 0);
        }
    }
    lv_obj_update_layout(row);
    int rw = lv_obj_get_width(row), dx = 0, dy = 0;
    if (dots) {   // the gap, in the row
        lv_area_t d, r;
        lv_obj_get_coords(dots, &d);
        lv_obj_get_coords(row, &r);
        dx = d.x1 - r.x1;
        dy = d.y1 - r.y1;
    }
    lv_draw_buf_t *snap = rw > 0 ? lv_snapshot_take(row, LV_COLOR_FORMAT_ARGB8888) : NULL;
    lv_obj_delete(row);
    if (!snap) return false;
    s_dots_x = GL_PAD + PILL_PADX + dx;
    s_dots_y = GL_PAD + (PILL_H - (int)snap->header.h) / 2 + dy;
    int w = rw + 2 * PILL_PADX, pw = w + 2 * GL_PAD, ph = PILL_H + 2 * GL_PAD;
    size_t np = (size_t)pw * ph;
    uint8_t *buf = heap_caps_malloc(np * 3, MALLOC_CAP_SPIRAM);
    if (!buf) { lv_draw_buf_destroy(snap); ESP_LOGW("status", "no PSRAM for the pill"); return false; }
    memset(buf, 0, np * 3);   // clear: the grey is s_pill_bg, under it on every screen but home
    gl_put_argb((uint16_t *)buf, buf + np * 2, pw, ph, snap->data, snap->header.stride, snap->header.w, snap->header.h,
                GL_PAD + PILL_PADX + (rw - (int)snap->header.w) / 2, GL_PAD + (PILL_H - (int)snap->header.h) / 2);
    lv_draw_buf_destroy(snap);
    lv_image_set_src(s_pill, NULL);
    if (s_pill_buf) { lv_image_cache_drop(&s_pill_dsc); heap_caps_free(s_pill_buf); }
    s_pill_buf = buf;
    s_pill_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = (uint32_t)pw, .h = (uint32_t)ph, .stride = (uint32_t)pw * 2 },
        .data_size = (uint32_t)(np * 3),
        .data = buf,
    };
    lv_image_set_src(s_pill, &s_pill_dsc);
    s_pill_w = w;
    s_d_home = -1;   // placed again (pill_apply)
    return true;
}

static void pill_apply(bool pm, ui_status_batt_t b, bool sil, int hold)
{
    if (!s_pill) return;
    int n = s_w_alerts;
    int dr = s_w_drawing ? 1 : s_w_updating ? 2 : 0;
    char mu[MUSIC_TEXT_MAX];
    portENTER_CRITICAL(&s_music_mux);
    unsigned mv = s_w_music_v;
    memcpy(mu, s_w_music, sizeof(mu));
    portEXIT_CRITICAL(&s_music_mux);
    // a picture that couldn't be made (no room) is tried again at the next change or battery reading
    if (pm && (n != s_d_alerts || !ui_status_batt_same(b, s_d_pbat) || sil != s_d_psilent || (int)pm != s_d_pillmode ||
               dr != s_d_drawing || mv != s_d_music_v)
        && pill_bake(n, b, sil, dr, mu)) {
        s_d_alerts = n;
        s_d_pbat = b;
        s_d_psilent = sil;
        s_d_drawing = dr;
        s_d_music_v = mv;
    }
    bool on = pm && hold == 0 && s_pill_buf && (n > 0 || b.known || sil || dr || *mu), home = s_w_home;
    s_d_music_tap = on && *mu && s_music_tap;   // a tap on it means something only now (music_touch)
    if (s_pill_buf && (int)home != s_d_home) {
        int pw = s_pill_w + 2 * GL_PAD, y = PILL_Y;   // the same on home and in every app: no jump as a sheet comes
        lv_obj_set_pos(s_pill, (466 - pw) / 2, y - GL_PAD);
        lv_obj_set_size(s_pill_bg, s_pill_w, PILL_H);
        lv_obj_set_pos(s_pill_bg, (466 - s_pill_w) / 2, y);
        lv_obj_set_pos(s_dots, (466 - pw) / 2 + s_dots_x, y - GL_PAD + s_dots_y);
        s_d_home = home;
    }
    show(s_pill, on);
    show(s_pill_bg, on && !home);
    bool dots = on && s_d_drawing > 0;
    show(s_dots, dots);
    if (dots) lv_timer_resume(s_dots_timer);
    else lv_timer_pause(s_dots_timer);
}

// display lock held
static void apply(void)
{
    if (!s_strip) return;
    bool sil = s_w_silent, wifi = s_w_wifi;
    ui_status_batt_t b = ui_status_batt(s_w_pct, s_w_chg);
    int hold = s_w_hold;
    if (!s_drawn_once || sil != s_d_silent) { show(s_silent, sil); s_d_silent = sil; }
    if (!s_drawn_once || wifi != s_d_wifi) {
        lv_obj_set_style_text_color(s_wifi, lv_color_hex(wifi ? C_WHITE : C_GREY), 0);
        show(s_wifi_x, !wifi);
        s_d_wifi = wifi;
    }
    if (!s_drawn_once || !ui_status_batt_same(b, s_d_bat)) {
        uint32_t c = b.low ? C_RED : C_WHITE;   // plugged in: the normal white battery and a bolt, no green (owner, 17 Dec 4:31 PM)
        show(s_bat, b.known);
        show(s_bat_nub, b.known);
        lv_obj_set_style_border_color(s_bat, lv_color_hex(c), 0);
        lv_obj_set_style_bg_color(s_bat_fill, lv_color_hex(c), 0);
        lv_obj_set_style_bg_color(s_bat_nub, lv_color_hex(c), 0);
        lv_obj_set_width(s_bat_fill, ui_status_fill_px(b, BAT_W - 6));
        show(s_bolt, b.known && b.charging);
        show(s_pct, b.known && b.low);
        if (b.low) lv_label_set_text_fmt(s_pct, "%d%%", s_w_pct);
        s_d_bat = b;
    } else if (b.low && s_w_pct >= 0) {   // low: the number itself is shown, keep it true
        char t[8];
        lv_snprintf(t, sizeof(t), "%d%%", s_w_pct);
        if (strcmp(lv_label_get_text(s_pct), t)) lv_label_set_text(s_pct, t);
    }
    int m = now_min();
    if (m != s_d_min) {   // once a minute: only the time's label is redrawn
        if (m < 0) lv_label_set_text(s_time, "--:--");
        else { int h = (m / 60) % 12; lv_label_set_text_fmt(s_time, "%d:%02d", h ? h : 12, m % 60); }
        s_d_min = m;
    }
    if ((int)s_w_notime != s_d_notime) { show(s_time, !s_w_notime); s_d_notime = s_w_notime; }
    bool pm = s_w_pillmode;
    if (hold != s_d_hold || (int)pm != s_d_pillmode) {
        show(s_strip, hold == 0 && !pm);
        s_d_hold = hold;
    }
    pill_apply(pm, b, sil, hold);
    s_d_pillmode = pm;
    s_drawn_once = true;
}
// from any task: draw now if the display is free soon, else the next change (or the next battery
// reading, every 2 s from the main loop) brings it up to date
static void kick(void)
{
    if (!s_strip) return;
    if (bsp_display_lock(200) != ESP_OK) { s_stale = true; return; }
    s_stale = false;
    apply();
    bsp_display_unlock();
}

void ui_status_silent(bool on) { s_w_silent = on; kick(); }
void ui_status_wifi(bool connected) { s_w_wifi = connected; kick(); }
void ui_status_battery(int pct, bool charging)
{
    ui_status_batt_t now = ui_status_batt(pct, charging), was = ui_status_batt(s_w_pct, s_w_chg);
    bool low_text = now.low && pct != s_w_pct;
    s_w_pct = pct;
    s_w_chg = charging;
    if (!ui_status_batt_same(now, was) || low_text || !s_drawn_once || s_stale || now_min() != s_d_min) kick();
}
void ui_status_time(bool shown)
{
    if (s_w_notime == !shown) return;
    s_w_notime = !shown;
    kick();
}
void ui_status_hold(int why, bool on)
{
    int h = on ? (s_w_hold | why) : (s_w_hold & ~why);
    if (h == s_w_hold) return;
    s_w_hold = h;
    kick();
}

void ui_status_home(bool on) { if (s_w_home != on) { s_w_home = on; if (s_w_pillmode) kick(); } }
void ui_status_pill(bool on) { if (s_w_pillmode != on) { s_w_pillmode = on; kick(); } }
void ui_status_alerts(int n, void (*open)(void))
{
    s_open_alerts = open;
    if (s_w_alerts != n) { s_w_alerts = n; if (s_w_pillmode) kick(); }   // Classic: nothing to redraw
}

static void dots_tick(lv_timer_t *t)   // LVGL's task: one more dot lit, round again after three
{
    (void)t;
    s_dots_n = s_dots_n % 3 + 1;
    for (int i = 0; i < 3; i++) lv_obj_set_style_bg_opa(s_dot[i], i < s_dots_n ? LV_OPA_COVER : DOT_DIM, 0);   // (each its own 4 px)
}
void ui_status_drawing(bool on) { if (s_w_drawing != on) { s_w_drawing = on; if (s_w_pillmode) kick(); } }
void ui_status_updating(bool on) { if (s_w_updating != on) { s_w_updating = on; if (s_w_pillmode) kick(); } }
void ui_status_music(const char *text, void (*tap)(void))
{
    char t[MUSIC_TEXT_MAX];
    strlcpy(t, text ? text : "", sizeof(t));
    bool same;
    portENTER_CRITICAL(&s_music_mux);
    same = !strcmp(t, s_w_music) && s_music_tap == tap;
    if (!same) { memcpy(s_w_music, t, sizeof(t)); s_music_tap = tap; s_w_music_v++; }
    portEXIT_CRITICAL(&s_music_mux);
    if (!same && s_w_pillmode) kick();
}
// A tap on music's pill (27 Dec). The pill itself still takes no touch (19 Dec 1:10 PM, critical): this only watches
// the finger, which goes on to the screen under it as always, so a pull down from the top works the same. A press
// that starts on the shown pill and lifts within MT_SLOP px and MT_MS is a tap. LVGL's task
#define MT_SLOP 12
#define MT_MS   600
static lv_point_t s_mt_at;
static uint32_t s_mt_t;
static bool s_mt_on;
static void music_touch(lv_event_t *e)
{
    lv_indev_t *in = (lv_indev_t *)lv_event_get_target(e);   // an indev's own event: the indev (its param is the object)
    lv_point_t p;
    if (!in) return;
    lv_indev_get_point(in, &p);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        int x0 = (466 - s_pill_w) / 2;
        s_mt_on = s_d_music_tap && p.x >= x0 - 8 && p.x <= x0 + s_pill_w + 8 && p.y >= PILL_Y - 8 && p.y <= PILL_Y + PILL_H + 8;
        s_mt_at = p;
        s_mt_t = lv_tick_get();
        return;
    }
    if (!s_mt_on) return;
    s_mt_on = false;
    void (*tap)(void) = s_music_tap;
    if (s_d_music_tap && tap && LV_ABS(p.x - s_mt_at.x) <= MT_SLOP && LV_ABS(p.y - s_mt_at.y) <= MT_SLOP && lv_tick_elaps(s_mt_t) <= MT_MS) tap();
}
void ui_status_init(void)
{
    if (s_strip) return;
    bsp_display_lock(-1);
    s_strip = bare(lv_layer_top());
    lv_obj_set_size(s_strip, LV_SIZE_CONTENT, STRIP_H);
    lv_obj_set_style_max_width(s_strip, 240, 0);
    lv_obj_align(s_strip, LV_ALIGN_TOP_MID, 0, STRIP_Y);
    // a black backing, so text scrolling under it never runs into the icons
    lv_obj_set_style_bg_color(s_strip, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_strip, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_strip, STRIP_H / 2, 0);
    lv_obj_set_style_pad_hor(s_strip, 12, 0);
    lv_obj_set_style_pad_column(s_strip, 10, 0);
    lv_obj_set_flex_flow(s_strip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_strip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    s_time = lv_label_create(s_strip);   // the time (17 Dec 2:23 PM: the drawer's own row is gone)
    lv_obj_set_style_text_font(s_time, &inter_semibold_16, 0);
    lv_obj_set_style_text_color(s_time, lv_color_hex(C_WHITE), 0);
    lv_label_set_text(s_time, "--:--");
    s_silent = lv_image_create(s_strip);   // Silent: the orange bell with a slash, only while on
    lv_image_set_src(s_silent, &icon_bell_slash_20);
    lv_obj_set_size(s_silent, 20, 20);
    lv_obj_set_style_image_recolor(s_silent, lv_color_hex(C_ORANGE), 0);
    lv_obj_set_style_image_recolor_opa(s_silent, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_silent, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *w = bare(s_strip);   // Wi-Fi: white arcs; grey with a red slash when off
    lv_obj_set_size(w, 22, 18);
    s_wifi = lv_label_create(w);
    lv_obj_set_style_text_font(s_wifi, &lv_font_montserrat_16, 0);
    lv_label_set_text(s_wifi, LV_SYMBOL_WIFI);
    lv_obj_center(s_wifi);
    s_wifi_x = bare(w);
    lv_obj_set_size(s_wifi_x, 26, 2);
    lv_obj_set_style_bg_color(s_wifi_x, lv_color_hex(C_RED), 0);
    lv_obj_set_style_bg_opa(s_wifi_x, LV_OPA_COVER, 0);
    lv_obj_set_style_transform_rotation(s_wifi_x, -450, 0);   // a 45 degree slash
    lv_obj_set_style_transform_pivot_x(s_wifi_x, 13, 0);
    lv_obj_set_style_transform_pivot_y(s_wifi_x, 1, 0);
    lv_obj_center(s_wifi_x);

    lv_obj_t *bw = bare(s_strip);   // battery: an outline, a fill as full as the battery, the nub
    lv_obj_set_size(bw, BAT_W + 3, BAT_H);
    s_bat = bare(bw);
    lv_obj_set_size(s_bat, BAT_W, BAT_H);
    lv_obj_set_style_border_width(s_bat, 2, 0);
    lv_obj_set_style_radius(s_bat, 4, 0);
    s_bat_fill = bare(s_bat);
    lv_obj_set_size(s_bat_fill, 0, BAT_H - 6);
    lv_obj_set_style_bg_opa(s_bat_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_bat_fill, 1, 0);
    lv_obj_align(s_bat_fill, LV_ALIGN_LEFT_MID, 1, 0);
    s_bat_nub = bare(bw);
    lv_obj_set_size(s_bat_nub, 2, 6);
    lv_obj_set_style_bg_opa(s_bat_nub, LV_OPA_COVER, 0);
    lv_obj_align(s_bat_nub, LV_ALIGN_RIGHT_MID, 0, 0);
    s_bolt = lv_label_create(s_strip);   // charging: a white bolt beside it
    lv_obj_set_style_text_font(s_bolt, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_bolt, lv_color_hex(C_WHITE), 0);
    lv_label_set_text(s_bolt, LV_SYMBOL_CHARGE);
    lv_obj_set_style_pad_left(s_bolt, -6, 0);
    s_pct = lv_label_create(s_strip);    // low: the percent in red
    lv_obj_set_style_text_font(s_pct, &inter_semibold_16, 0);
    lv_obj_set_style_text_color(s_pct, lv_color_hex(C_RED), 0);
    lv_label_set_text(s_pct, "");
    lv_obj_set_style_pad_left(s_pct, -4, 0);

    s_park = bare(lv_layer_top());   // hidden: the pill's contents are laid out here to be pictured
    lv_obj_set_size(s_park, 1, 1);
    lv_obj_add_flag(s_park, LV_OBJ_FLAG_HIDDEN);
    s_pill_bg = bare(lv_layer_top());   // the grey (PILL_TINT_A of #3A3A3C, flat), under the picture
    lv_obj_set_style_bg_color(s_pill_bg, lv_color_hex(0x3A3A3C), 0);
    lv_obj_set_style_bg_opa(s_pill_bg, PILL_TINT_A, 0);
    lv_obj_set_style_radius(s_pill_bg, LV_RADIUS_CIRCLE, 0);
    lv_obj_remove_flag(s_pill_bg, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_pill_bg, LV_OBJ_FLAG_HIDDEN);
    s_pill = lv_image_create(lv_layer_top());
    lv_obj_add_flag(s_pill, LV_OBJ_FLAG_HIDDEN);
    // never pressable (owner, 19 Dec 1:10 PM, critical: a swipe down from the top landed on the pill
    // and opened Alerts, so Settings couldn't be closed): every touch goes to the screen under it
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE | LV_OBJ_FLAG_SCROLLABLE);
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))   // music's tap: watched, never taken
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) {
            lv_indev_add_event_cb(in, music_touch, LV_EVENT_PRESSED, NULL);
            lv_indev_add_event_cb(in, music_touch, LV_EVENT_RELEASED, NULL);
        }
    s_dots = bare(lv_layer_top());   // "Drawing"'s dots, over the pill's picture
    lv_obj_set_size(s_dots, 3 * 4 + 2 * 3, 4);
    for (int i = 0; i < 3; i++) {
        s_dot[i] = pill_box(s_dots, 4, 4, C_WHITE, DOT_DIM, LV_RADIUS_CIRCLE);
        lv_obj_set_pos(s_dot[i], i * 7, 0);
    }
    lv_obj_add_flag(s_dots, LV_OBJ_FLAG_HIDDEN);
    s_dots_timer = lv_timer_create(dots_tick, DOTS_MS, NULL);
    lv_timer_pause(s_dots_timer);
    apply();
    bsp_display_unlock();
}
