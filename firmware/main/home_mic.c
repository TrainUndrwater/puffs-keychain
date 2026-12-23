// home_mic.c: see home_mic.h.
//
// Sonos is one picture made on the Mac (home_tiles.c: the Apps drawer's dark round tile with a white
// note, owner 19 Dec 1:11 PM), drawn 1:1 on lv_layer_top. The mic is frosted glass (ui_frost, 3:30 PM:
// "semi-transparent frosted ... I can see that puff behind it, but ever so slightly"): mostly the dark
// tile's colour, the pal a faint blur behind. Its blur runs only on pal frames whose area reaches it.
// Their state is looked at 10x a second and changed only when it moves.
#include "home_mic.h"
#include "home_mic_logic.h"
#include "home_tiles.h"
#include "ui_frost.h"
#include "vc_icons.h"
#include "app.h"
#include "camplay.h"
#include "avatar.h"
#include "nav.h"
#include "talk.h"
#include "watch.h"
#include "music.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"

static const char *TAG = "homemic";
static lv_obj_t *s_btn, *s_music;
static bool s_shown;
static bool s_playing;   // the Sonos tile shows home_tile_sonos_on (owner, 22 Dec 3:42 PM)
static int64_t s_play_checked;
static void talk_pressed(void);
static int64_t s_talk_until;   // a talk press: the buttons stay away until the strip takes over (3:37 PM)

static void tap_cb(lv_event_t *e)
{
    (void)e;
    if (nav_last_was_drag()) return;   // a pull that started on it still pulls
    ESP_LOGI(TAG, "home mic tapped: a talk press");
    talk_pressed();                    // the music icon goes now, not when the mic opens (lock held here)
    app_post(EV_PTT_START, 3);         // exactly the talk button: Voice strip's record screen, or Classic's listening
}

static void music_cb(lv_event_t *e)
{
    (void)e;
    if (nav_last_was_drag()) return;
    ESP_LOGI(TAG, "home Sonos button tapped");
    nav_open_music_locked();           // the Sonos app, as its drawer tile opens it
}

// Pressed (owner, 19 Dec 3:39 PM: "a light white-gray background to showcase that it was tapped"): white at
// ~33% over the dark button while the finger is down; a style state, no picture or buffer
#define HM_PRESS_OPA 84
static void pressed_look(lv_obj_t *b)
{
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, HM_PRESS_OPA, LV_STATE_PRESSED);
    lv_obj_set_style_image_recolor(b, lv_color_hex(0xFFFFFF), LV_STATE_PRESSED);   // the tile's own dark disc
    lv_obj_set_style_image_recolor_opa(b, HM_PRESS_OPA, LV_STATE_PRESSED);
}

static void talk_pressed(void)   // lock held
{
    s_talk_until = esp_timer_get_time() / 1000 + 2500;
    if (s_music) lv_obj_add_flag(s_music, LV_OBJ_FLAG_HIDDEN);   // this frame
}
void home_mic_talk_pressed(void)   // the main task (the talk button)
{
    bsp_display_lock(-1);
    talk_pressed();
    bsp_display_unlock();
}

// one round tile, its picture as made (home_tiles.c)
static lv_obj_t *tile_button(const lv_image_dsc_t *tile, int cx, int cy, lv_event_cb_t cb)
{
    _Static_assert(HOME_BTN_D == 62, "home_tiles.c is made at HOME_BTN_D: run tools/make_home_tiles.py");
    lv_obj_t *b = lv_image_create(lv_layer_top());
    lv_image_set_src(b, tile);
    lv_obj_set_pos(b, cx - HOME_BTN_D / 2, cy - HOME_BTN_D / 2);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_ext_click_area(b, 12);   // ~82 px to touch
    nav_home_drag_attach(b);   // before CLICKED: RELEASED marks a drag first
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    pressed_look(b);
    return b;
}

// HM_FROST 0: the same dark glass, flat (~70%), no blur
#define HM_FROST 1
static const ui_frost_look_t s_frost = {
    .tint = 0x232325, .tint_a = 180,   // the dark tile's grey, ~70%: the pal only faintly behind it
    .blur = HM_FROST ? 3 : 0, .rim_opa = 60,
};

static void build(void)
{
    s_btn = ui_frost_button(lv_layer_top(), HOME_BTN_D, HOME_MIC_CX, HOME_MIC_CY, &vc_icon_mic, &s_frost);
    lv_obj_set_ext_click_area(s_btn, 12);   // ~82 px to touch
    nav_home_drag_attach(s_btn);   // before CLICKED: RELEASED marks a drag first
    lv_obj_add_event_cb(s_btn, tap_cb, LV_EVENT_CLICKED, NULL);
    ui_frost_press_white(s_btn);
    s_music = tile_button(&home_tile_sonos, HOME_MUSIC_CX, HOME_MUSIC_CY, music_cb);
    ESP_LOGI(TAG, "home buttons built: mic at %d,%d, Sonos at %d,%d", HOME_MIC_CX, HOME_MIC_CY, HOME_MUSIC_CX, HOME_MUSIC_CY);
}

static void show(lv_obj_t *o, bool on)
{
    if (!o) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

void home_mic_hide_now(void)   // display lock held: an app or sheet is coming up, gone this frame (the tick brings them back)
{
    if (!s_shown) return;
    s_shown = false;
    show(s_btn, false);
    show(s_music, false);
}

void home_mic_tick(void)
{
    if (!s_btn) {
        static bool tried;
        if (tried) return;
        tried = true;
        build();
        if (!s_btn) return;
    }
    bool pressed = esp_timer_get_time() / 1000 < s_talk_until && !talk_listening();   // the press, till the mic opens
    // home itself, settled, only (owner, 22 Dec 10:24 AM: "should only exist on the home page"): never over an app,
    // a sheet, or a panel nav.c still shows (nav_home_settled)
    bool on = hm_shown(nav_home_settled(), talk_listening() || pressed, avatar_rest_stage(), watch_active() || camplay_busy());
    int64_t ms = esp_timer_get_time() / 1000;
    if (on && (on != s_shown || ms - s_play_checked >= 500)) {   // Music's own home poll keeps this fresh: no new polls
        s_play_checked = ms;
        char t[4], r[4];
        bool playing = music_now_playing(t, sizeof(t), r, sizeof(r));   // paused or unknown: the dark tile
        if (playing != s_playing && s_music) {
            s_playing = playing;
            lv_image_set_src(s_music, playing ? &home_tile_sonos_on : &home_tile_sonos);
            ESP_LOGI(TAG, "Sonos tile: %s", playing ? "playing" : "dark");
        }
    }
    if (on == s_shown) return;
    s_shown = on;
    show(s_btn, on);
    show(s_music, on);
}
