// home_mic.c: see home_mic.h.
//
// Both buttons are clear glass, the same look (ui_frost_clear, 27 Dec): the face behind them, blurred, showing
// through, a white mic and a white note. While Sonos plays the Sonos button is its gradient tile instead
// (home_tiles.c, made on the Mac, drawn 1:1). The glass is worked out again only on face frames whose area
// reaches it. Their state is looked at 10x a second and changed only when it moves.
#include "home_mic.h"
#include "home_mic_logic.h"
#include "home_tiles.h"
#include "ui_frost.h"
#include "vc_icons.h"
#include "app.h"
#include "camplay.h"
#include "gallery.h"
#include "avatar.h"
#include "nav.h"
#include "talk.h"
#include "voicechat.h"   // voicechat_bar_home
#include "watch.h"
#include "music.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"

static const char *TAG = "homemic";
static lv_obj_t *s_btn, *s_music, *s_music_on;   // the mic; Sonos as glass, and its tile while it plays
static hm_place_t s_shown;   // home (all of them), an open drawing (the mic), or nowhere
static bool s_playing;   // Sonos shows home_tile_sonos_on, not the glass (22 Dec)
static int64_t s_play_checked;
static void talk_pressed(void);
static int64_t s_talk_until;   // a talk press: the buttons stay away until the strip takes over (3:37 PM)

static bool s_press_drawing;   // this press began over an open drawing (it may be on its way back by the let-go)
static void tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_press_drawing ? gallery_dragged() : nav_last_was_drag()) return;   // a pull that started on it still pulls
    ESP_LOGI(TAG, "home mic tapped: a talk press");
    talk_pressed();                    // the music icon goes now, not when the mic opens (lock held here)
    app_post(EV_PTT_START, 3);         // exactly the talk button: Voice strip's record screen, or Classic's listening
}

static void music_cb(lv_event_t *e)
{
    (void)e;
    if (nav_last_was_drag()) return;
    if (!hm_music_tap_acts(voicechat_bar_home())) return;   // the bar is up (a press from before it): no Sonos mid-call
    ESP_LOGI(TAG, "home Sonos button tapped");
    nav_open_music_locked();           // the Sonos app, as its drawer tile opens it
}

// Sonos pressed (19 Dec: a light grey background shows the tap): white at
// ~33% over the button while the finger is down; a style state, no picture or buffer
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
    if (s_music_on) lv_obj_add_flag(s_music_on, LV_OBJ_FLAG_HIDDEN);
}
void home_mic_talk_pressed(void)   // the main task (the talk button)
{
    bsp_display_lock(-1);
    talk_pressed();
    bsp_display_unlock();
}

#define HM_TOUCH_PAD 6   // the circle and a small margin: 96 px to touch (was 12 round the 62 px buttons)
static void touchable(lv_obj_t *b, lv_event_cb_t cb)
{
    lv_obj_set_ext_click_area(b, HM_TOUCH_PAD);
    nav_home_drag_attach(b);   // before CLICKED: RELEASED marks a drag first
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
}

// the Sonos tile while it plays, its picture as made (home_tiles.c)
static lv_obj_t *tile_button(const lv_image_dsc_t *tile, int cx, int cy, lv_event_cb_t cb)
{
    _Static_assert(HOME_BTN_D == 84, "home_tiles.c is made at HOME_BTN_D: run tools/make_home_tiles.py");
    lv_obj_t *b = lv_image_create(lv_layer_top());
    lv_image_set_src(b, tile);
    lv_obj_set_pos(b, cx - HOME_BTN_D / 2, cy - HOME_BTN_D / 2);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    touchable(b, cb);
    pressed_look(b);
    return b;
}

// over an open drawing a finger that starts on the mic moves the drawing, as one beside it (a tap talks: tap_cb)
static void drawing_touch_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) s_press_drawing = gallery_drawing_up();
    if (s_press_drawing) gallery_view_touch(e);
}

static void build(void)
{
    s_btn = ui_frost_button(lv_layer_top(), HOME_BTN_D, HOME_MIC_CX, HOME_MIC_CY, &vc_icon_mic, &ui_frost_clear);
    for (int c = LV_EVENT_PRESSED; c <= LV_EVENT_PRESS_LOST; c++) lv_obj_add_event_cb(s_btn, drawing_touch_cb, (lv_event_code_t)c, NULL);
    lv_obj_add_event_cb(s_btn, drawing_touch_cb, LV_EVENT_RELEASED, NULL);
    touchable(s_btn, tap_cb);
    ui_frost_press_white(s_btn);
    s_music = ui_frost_button(lv_layer_top(), HOME_BTN_D, HOME_MUSIC_CX, HOME_MUSIC_CY, &vc_icon_note, &ui_frost_clear);
    touchable(s_music, music_cb);
    pressed_look(s_music);   // its pressed look as before: white at ~33%
    s_music_on = tile_button(&home_tile_sonos_on, HOME_MUSIC_CX, HOME_MUSIC_CY, music_cb);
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
    s_shown = HM_NONE;
    show(s_btn, false);
    show(s_music, false);
    show(s_music_on, false);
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
    // the talking bar from home counts as listening (27 Dec): a call's bar is up long after the press's 2.5 s, and the
    // top button's call never set them; back only once the bar has gone and the call is over
    bool home = nav_home_settled();
    unsigned drawing = !home && nav_over_drawing() ? gallery_rest_id() : 0;   // full screen and still, not on its way anywhere
    hm_place_t at = hm_place(home, drawing != 0, talk_listening() || pressed || voicechat_bar_home(), avatar_rest_stage(),
                             watch_active(), camplay_busy());
    bool on = at == HM_HOME;
    static unsigned glass_of;   // the drawing its glass was blurred from: once each, never a frame of a moving one (29 Dec)
    if (at != HM_DRAWING) drawing = 0;
    if (at != HM_NONE && drawing != glass_of) ui_frost_once(s_btn, (glass_of = drawing) != 0);
    int64_t ms = esp_timer_get_time() / 1000;
    if (on && (at != s_shown || ms - s_play_checked >= 500)) {   // Music's own home poll keeps this fresh: no new polls
        s_play_checked = ms;
        char t[4], r[4];
        bool playing = music_now_playing(t, sizeof(t), r, sizeof(r));
        if (playing != s_playing && s_music) {
            s_playing = playing;
            show(s_music, !playing);   // paused or unknown: the glass
            show(s_music_on, playing);
            ESP_LOGI(TAG, "Sonos button: %s", playing ? "playing (gradient)" : "glass");
        }
    }
    if (at == s_shown) return;
    s_shown = at;
    show(s_btn, at != HM_NONE);
    show(s_music, on && !s_playing);
    show(s_music_on, on && s_playing);
}
