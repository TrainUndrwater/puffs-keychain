// hw_volume.c: the buttons as volume in Messages, and its bar (hw_volume.h)
#include "hw_volume.h"
#include "app.h"
#include "audio.h"
#include "haptic.h"
#include "cam_alert.h"
#include "watch.h"
#include "voicechat.h"
#include "music.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"
#include "src/core/lv_obj_event_private.h"   // lv_hit_test_info_t: the bar never takes a touch

static const char *const TAG = "hwvol";

bool hw_volume_here(void)
{
    if (app_screen_dark() || cam_alert_showing() || watch_active()) return false;
    if (nav_music_on_top()) return true;   // Music: the speakers' volume (music_hw_volume), with or without Puffs' own speaker
#if CONFIG_PUFFS_SPEAKER
    // the screens that opt in: Messages, whose mic is how you talk there (Voice strip; Classic has none, so its
    // buttons stay as they were), and Settings > Sound & voice > Voice, where the samples play (owner, 21 Dec 7:01 PM)
    return (voicechat_on() && nav_chat_on_top()) || nav_voice_page_on_top();
#else
    return false;
#endif
}

// ---- the bar: a slim pill at the right edge inside the glass, on the top layer, made once (display lock held)
#define MV_SHOW_MS 1200
#define MV_BOX_W   28
#define MV_BOX_H   190
#define MV_BOX_CX  430   // its centre: 14 px of black between it and the glass at its corners
#define MV_TRACK_W 8
#define MV_TRACK_H 136
#define MV_PILL_RGB  0x1C1C1E   // the shared pill (GL_LOOK_PILL)
#define MV_TRACK_RGB 0x3A3A3C   // Settings' Volume track
#define MV_FILL_RGB  0xFEFEFE   // and its fill
EXT_RAM_BSS_ATTR static lv_obj_t *s_box, *s_track, *s_fill;
EXT_RAM_BSS_ATTR static lv_timer_t *s_hide;
EXT_RAM_BSS_ATTR static int s_before;   // the level when this press began (0: none), for the power hold's undo

static void no_hit_cb(lv_event_t *e)   // never in a finger's way: a pull down that starts over it still pulls
{
    lv_hit_test_info_t *h = lv_event_get_param(e);
    h->res = false;
}
static void hide_cb(lv_timer_t *t)
{
    lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(t);
}
static lv_obj_t *plain(lv_obj_t *parent, int w, int h, uint32_t rgb)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static void bar_build(lv_obj_t *layer)
{
    s_box = plain(layer, MV_BOX_W, MV_BOX_H, MV_PILL_RGB);
    lv_obj_set_pos(s_box, MV_BOX_CX - MV_BOX_W / 2, 233 - MV_BOX_H / 2);
    lv_obj_add_flag(s_box, LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_add_event_cb(s_box, no_hit_cb, LV_EVENT_HIT_TEST, NULL);
    s_track = plain(s_box, MV_TRACK_W, MV_TRACK_H, MV_TRACK_RGB);
    lv_obj_align(s_track, LV_ALIGN_TOP_MID, 0, (MV_BOX_W - MV_TRACK_W) / 2);
    s_fill = plain(s_track, MV_TRACK_W, MV_TRACK_W, MV_FILL_RGB);
    lv_obj_align(s_fill, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_t *icon = lv_label_create(s_box);   // a speaker under the bar: what the bar is
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(MV_FILL_RGB), 0);
    lv_label_set_text(icon, LV_SYMBOL_VOLUME_MAX);
    lv_obj_align(icon, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
    s_hide = lv_timer_create(hide_cb, MV_SHOW_MS, NULL);
    lv_timer_pause(s_hide);
}
// The fill for a level: the round end alone at the floor, the whole track at 100 %
static int fill_h(int pct)
{
    if (pct < HWVOL_MIN) pct = HWVOL_MIN;
    if (pct > HWVOL_MAX) pct = HWVOL_MAX;
    return MV_TRACK_W + (MV_TRACK_H - MV_TRACK_W) * (pct - HWVOL_MIN) / (HWVOL_MAX - HWVOL_MIN);
}
static void bar_show(int pct)   // display lock held; no allocation once it's made
{
    if (!s_box) bar_build(lv_layer_top());
    lv_obj_set_height(s_fill, fill_h(pct));
    lv_obj_move_foreground(s_box);
    lv_obj_remove_flag(s_box, LV_OBJ_FLAG_HIDDEN);
    lv_timer_reset(s_hide);
    lv_timer_resume(s_hide);
}

// The bar and Settings' row are redrawn on the LVGL task (lv_async_call), never on the main task: its 6144 B stack
// ran out at 5:15 PM on 21 Dec (93f4b0b, the first build that drew this bar from main)
EXT_RAM_BSS_ATTR static volatile int s_ui_pct, s_ui_hide;
static void ui_cb(void *arg)   // LVGL task, display lock held
{
    (void)arg;
    if (s_ui_pct >= 0) bar_show(s_ui_pct);
    else {
        nav_volume_changed();
        if (s_ui_hide && s_box) lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
    }
}
static void ui_post(int pct, bool hide)
{
    s_ui_pct = pct;
    s_ui_hide = hide;
    bsp_display_lock(-1);
    lv_async_call(ui_cb, NULL);
    bsp_display_unlock();
}

void hw_volume_event(int arg, bool woke_screen)
{
    // where this press's steps go, fixed at its first step: Music's speakers, or Puffs' own volume
    static int s_to;   // 0: no step yet, 1: Puffs' own, 2: Music
    if (arg == HWVOL_EV_DONE || arg == HWVOL_EV_UNDO) {
        int to = s_to;
        s_to = 0;
        if (to == 2) { music_hw_volume(arg); return; }
    } else if (!woke_screen) {
        if (!s_to) s_to = nav_music_on_top() ? 2 : 1;
        if (s_to == 2) { music_hw_volume(arg); return; }
    }
#if CONFIG_PUFFS_SPEAKER
    if (arg == HWVOL_EV_DONE || arg == HWVOL_EV_UNDO) {
        if (!s_before) return;
        if (arg == HWVOL_EV_UNDO) {   // the power chip's hold: back to where it was, not saved
            audio_set_volume(s_before, false);
            audio_volume_apply();
            ESP_LOGI(TAG, "top button held: power hold, volume back to %d%%", s_before);
        } else {
            audio_set_volume(audio_volume(), true);   // saved once, at the let-go (not every step)
        }
        s_before = 0;
        ui_post(-1, arg == HWVOL_EV_UNDO);
        return;
    }
    if (woke_screen) return;   // the press that woke the screen only wakes it
    int cur = audio_volume(), v = hwvol_next(cur, arg);
    if (!s_before) s_before = cur;
    if (v != cur) {
        audio_set_volume(v, false);
        audio_volume_apply();   // what's playing now follows: an answer, a live call
        // a light tick per step; never in quiet hours (9:30 PM-7 AM) or Silent
        if (!cam_quiet_now() && !audio_incognito()) haptic_click("detent", false);
    }
    ui_post(v, false);
#else
    (void)arg; (void)woke_screen;
#endif
}
