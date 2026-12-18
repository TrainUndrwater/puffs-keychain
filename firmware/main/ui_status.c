// ui_status.c: see ui_status.h. One strip, made once on the top layer, never per screen. Each setter
// compares with what is drawn and touches LVGL only on a change, so a redraw is just the strip's own
// small area. No timer of its own: the state comes from where it already changes (Silent's toggle,
// the Wi-Fi events, the main loop's power reading).
#include "ui_status.h"
#include "ui_status_logic.h"
#include <string.h>
#include <time.h>
#include "lvgl.h"
#include "bsp/esp-bsp.h"

LV_FONT_DECLARE(inter_semibold_16);
extern const lv_image_dsc_t icon_bell_slash_20;

#define STRIP_Y     14
#define STRIP_H     26
#define C_ORANGE    0xFF9F0A
#define C_WHITE     0xFFFFFF
#define C_GREY      0x636366
#define C_RED       0xFF453A
#define BAT_W       28
#define BAT_H       14

static lv_obj_t *s_strip, *s_time, *s_silent, *s_wifi, *s_wifi_x, *s_bat, *s_bat_fill, *s_bat_nub, *s_bolt, *s_pct;
// wanted (set from any task) and drawn (LVGL side)
static volatile bool s_w_silent, s_w_wifi;
static volatile int s_w_pct = -1;
static volatile bool s_w_chg;
static volatile int s_w_hold;
static bool s_d_silent, s_d_wifi;
static int s_d_hold = -1;
static ui_status_batt_t s_d_bat = { -1, false, false, false };
static bool s_drawn_once;
static volatile bool s_stale;
static int s_d_min = -2;   // the minute drawn (-1: clock not set)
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
    if (hold != s_d_hold) { show(s_strip, hold == 0); s_d_hold = hold; }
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
void ui_status_hold(int why, bool on)
{
    int h = on ? (s_w_hold | why) : (s_w_hold & ~why);
    if (h == s_w_hold) return;
    s_w_hold = h;
    kick();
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
    apply();
    bsp_display_unlock();
}
