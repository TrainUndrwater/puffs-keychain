// nav.c: Screens beyond the home critter, and swipe gestures between them.
// (the header, nav.h, describes how it is used)
#include "nav.h"
#include "take_queue.h"
#include "ui_status.h"
#include "ui_press.h"
#include "ui_drag.h"
#include "ui_pager.h"
#include "drag_logic.h"
#include "pals_logic.h"
#include "fbtrace.h"
#include "ui_fps.h"
#include "ui_meas.h"
#include "perf.h"
#include "ui_backdrop.h"
#include "ui_cache.h"
void mem_mark(const char *what);   // main.c: PSRAM audit line
#include "cJSON.h"
#include "wake.h"
#include "voices.h"
#include "watch.h"
#include "music.h"
#include "cam_alert.h"   // cam_alert_showing: the player over an app has its own swipes
#include "music_logic.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "avatar.h"
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include "bsp/esp-bsp.h"
#include "app.h"
#include "audio.h"
#include "haptic.h"
#include "haptic_lab.h"
#include "ui_motion.h"
#include "cameras_app.h"
#include "live_app.h"
#include "bell_anim.h"
#include "ui_micro.h"
#include "sprites.h"
#include "gesture_physics.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <ctype.h>
#include <dirent.h>
#include "power.h"
#include "storage.h"
#include "sync.h"
#include "mac_status.h"
#include "live.h"
#include "talk.h"
#include "weather_card.h"
#include "home_watch.h"
#include "voicechat.h"
#include "use_log.h"
#include "camplay.h"
#include "cam_alert_logic.h"
#include "nvs.h"
#include "board.h"
#include "esp_wifi.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "src/core/lv_obj_private.h"
#include "src/core/lv_obj_event_private.h"   // lv_cover_check_info_t: an opaque box says COVER over the base class
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "test.h"

// Inter (rsms/inter v4.1, SIL OFL): iOS-like bold titles and semibold labels
LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_regular_26);
LV_FONT_DECLARE(inter_regular_28);
LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_26);   // big, readable chat text

// palette from the avatar mocks (avatar/nav/)
#define COL_PANEL    0x1C1A18
#define COL_CHIP     0x3A3632
#define COL_TEXT     0xF3EDE4
#define COL_MUTED    0xBDB3A6
#define COL_GREEN    0x2FA764
#define COL_RED      0xFF5A4E
#define COL_GRABBER  0x4A4540
#define COL_CLAUDE   0x1F3D2E
#define COL_TILE     0x34312E
#define COL_TILE_SEL 0x5C5650
#define COL_SEP      0x2A2724
// tray: light grey inset card
#define T_CARD       0xD6D2CD
#define T_GRAB       0xA7A29C
#define T_TILE       0x86817B
#define T_TILE_SEL   0x4E4945
#define T_INK        0x2A2724
#define T_SOON       0x6E6963
#define CHAT_MAX     CONFIG_PUFFS_CHAT_MAX
#define CHAT_LIST_H  466      // the chat runs to the very bottom edge (owner, 10 Dec): content scrolls under the round glass
#define CHAT_GRAB_Y  400      // the grabber's swipe zone floats over the bottom of it

static lv_obj_t *s_home, *s_apps, *s_pals, *s_notes, *s_chat_list, *s_settings;

#define CHAT_PAD_TOP_MIN 66
#define CHAT_PAD_BOTTOM_MIN (12 + CHAT_LIST_H - CHAT_GRAB_Y)   // the newest bubble rests above the grabber
// Voice chat (beta): higher, over its mic and small pal (voicechat.h); Classic keeps the line above
// In a live call the waveform's pill stays up and Messages ends just above it, as far as two bubbles are apart: nothing
// is ever behind it (owner, 21 Dec 11:59 AM). Your words wait a little lower while you speak: once you pause they
// float up by that much, on the shared curve (ui_motion.c)
#define LIVE_LIST_H (VC_CAP_TOP - CHAT_GAP_GROUP)
#define LIVE_FLOAT_PX 18
static bool s_live_call;
static lv_obj_t *s_faint;               // the label of your words while you speak them
static inline int chat_pad_bottom_min(void)
{
    if (s_live_call) return s_faint ? 0 : LIVE_FLOAT_PX;
    return voicechat_on() ? VC_CHAT_PAD_BOTTOM : CHAT_PAD_BOTTOM_MIN;
}
#undef CHAT_PAD_BOTTOM_MIN
#define CHAT_PAD_BOTTOM_MIN chat_pad_bottom_min()
static int kind_of(lv_obj_t *o);
// Anchored at the bottom, like iOS Messages (owner, 19 Dec 8:33 AM, mockup chat-bottom.png, "All of
// Messages"; replaces the 10 Dec top-aligned chat and the 17 Dec newest-at-the-middle opening): the
// newest row rests just above the grabber and older ones stack upward, a scroll away. A chat
// shorter than the screen sits low too (the room goes above it). Only a newest row taller than the
// screen (a long weather card) shows its top first, the rest a scroll away.
static int chat_span(void)   // first row's top to the last row's bottom, px (layout up to date)
{
    uint32_t nc = lv_obj_get_child_count(s_chat_list);
    if (!nc) return 0;
    lv_area_t a, z;
    lv_obj_get_coords(lv_obj_get_child(s_chat_list, 0), &a);
    lv_obj_get_coords(lv_obj_get_child(s_chat_list, nc - 1), &z);
    return z.y2 - a.y1;
}
// the pads that put the end of the chat above the grabber, a short chat at the bottom too
// Only what changed (real use, 19 Dec: Messages on the Pals home 21-39 fps): the span doesn't
// depend on the pads, so they are worked out from the rows as laid out and set only when they
// differ. Every open used to set both pads and lay out every row once or twice, in the first frame.
static void chat_pads_bottom(void)
{
    lv_obj_update_layout(s_chat_list);   // nothing to do unless rows changed
    int H = lv_obj_get_height(s_chat_list);
    int room = H - CHAT_PAD_BOTTOM_MIN - chat_span();
    int top = room > CHAT_PAD_TOP_MIN ? room : CHAT_PAD_TOP_MIN;   // short: the room goes above it (and it still follows the finger and bounces)
    bool moved = false;
    if (lv_obj_get_style_pad_top(s_chat_list, 0) != top) { lv_obj_set_style_pad_top(s_chat_list, top, 0); moved = true; }
    if (lv_obj_get_style_pad_bottom(s_chat_list, 0) != CHAT_PAD_BOTTOM_MIN) { lv_obj_set_style_pad_bottom(s_chat_list, CHAT_PAD_BOTTOM_MIN, 0); moved = true; }
    if (moved) lv_obj_update_layout(s_chat_list);
}
// a row in view: its bottom just above the grabber, or its top at the top if it can't fit
static void glide_rest(void);
static void chat_show_row(lv_obj_t *row)
{
    ui_glide_lift(s_chat_list);
    int H = lv_obj_get_height(s_chat_list);
    lv_area_t a, L;
    lv_obj_get_coords(row, &a);
    lv_obj_get_coords(s_chat_list, &L);
    int dy = !s_live_call && (a.y2 - a.y1) > H - CHAT_PAD_TOP_MIN - CHAT_PAD_BOTTOM_MIN   // (a call follows the words being said)
           ? (a.y1 - L.y1) - CHAT_PAD_TOP_MIN               // too tall: from its top
           : (a.y2 - L.y1) - (H - CHAT_PAD_BOTTOM_MIN);     // its bottom above the grabber
    int below = lv_obj_get_scroll_bottom(s_chat_list);
    if (dy > below) dy = below;   // never past the end of the chat
    int above = lv_obj_get_scroll_top(s_chat_list);
    if (dy < -above) dy = -above;   // nor above its start (an older card near the top)
    lv_obj_scroll_by(s_chat_list, 0, -dy, LV_ANIM_OFF);
}
// Whatever was there slides up to make room, on the voice message's curve (owner, 20 Dec 7:17 PM); only with
// Messages fully out: on its way in it's already moving
static bool chat_fully_out(void);
static void scroll_newest_ms(int ms)
{
    ui_glide_lift(s_chat_list);
    chat_pads_bottom();
    uint32_t nc = lv_obj_get_child_count(s_chat_list);
    if (nc) chat_show_row(lv_obj_get_child(s_chat_list, nc - 1));
    if (!ms || !chat_fully_out() || (voicechat_moving() && !live_busy())) return;
    if (s_live_call) ui_glide_go_newest(s_chat_list, ms, LIVE_FLOAT_PX);   // the older ones are there at once
    else ui_glide_go(s_chat_list, ms);
}
static void scroll_newest(void) { scroll_newest_ms(UI_MOTION_GLIDE_MS); }
int nav_chat_glide_off(void) { return ui_glide_off(s_chat_list); }
// Opening Messages: the same, the newest above the grabber (owner, 19 Dec: all of Messages)
static void scroll_open_mid(void) { scroll_newest(); }
static lv_obj_t *s_n_status_label, *s_n_timer, *s_n_btn, *s_n_btn_label;
static int s_chat_count;

static bool s_light;                    // light theme on (saved in NVS)
static void pal_live_stop(void);
static void pal_live_arm(void);
static bool s_pals_up;   // the switcher is fully open (its pal may play)
static void theme_apply(lv_obj_t *root);
static uint32_t theme_text(uint32_t dark_rgb);
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *box(lv_obj_t *parent, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

// place by centre point, as the mocks give them
static void at(lv_obj_t *o, int cx, int cy)
{
    lv_obj_align(o, LV_ALIGN_CENTER, cx - 233, cy - 233);
}

// Profile slides: animation steps and wall time per slide (the log shows ms/step).
static int64_t s_anim_t0;
static int s_anim_steps;
static void anim_clock_start(void) { s_anim_t0 = esp_timer_get_time(); s_anim_steps = 0; }
static void anim_clock_log(const char *what)
{
    int ms = (int)((esp_timer_get_time() - s_anim_t0) / 1000);
    if (s_anim_steps) ESP_LOGI("nav", "%s: %d steps in %d ms (%d ms/step)", what, s_anim_steps, ms, ms / s_anim_steps);
}
enum { HOLD_SHEET = 1, HOLD_DRAG = 2, HOLD_PANEL = 4, HOLD_CHAT = 16 };

// Notetaker and Settings are full-screen panels on the home screen that
// slide in and out (like the chat sheet), not separate LVGL screens: a screen
// swap redraws everything at once and stutters. While a panel covers home,
// the fox underneath is hidden so its frames don't cost redraws.
static lv_obj_t *s_panel;   // the open panel, or NULL on home

static lv_obj_t *new_screen(void)
{
    lv_obj_t *s = box(s_home, 466, 466, 0, 0x000000);
    lv_obj_center(s);
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);   // touches stop here, not on home
    lv_obj_remove_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s, LV_OBJ_FLAG_HIDDEN);
    return s;
}

static void panel_exec(void *o, int32_t v) { s_anim_steps++; lv_obj_set_style_translate_y(o, v, 0); }
static float s_release_v;   // px/ms of the finger that let a panel go (0 for taps)
enum { HOLD_COVER = 8 };      // a full-screen app is over the pal: no decoding at all
static lv_obj_t *s_prev_panel;  // stays up under a panel sliding over it, then hides
static lv_obj_t *s_cams;        // the Cameras app's panel (cameras_app.c), made on first open
static lv_obj_t *s_livep;       // the Live app's (live_app.c)
static lv_obj_t *s_music;   // (tentative: set further down)
// Real-use fps of a panel sliding open (19 Dec: "the first tap on Settings janks, the second is
// smooth"): frames from the tap to the settle, the slowest frame and the first one, and which open
// of that panel since boot it was. One line to battery.log (use_log), no serial.
static int64_t s_pm_t0, s_pm_r0;
static int s_pm_frames, s_pm_max, s_pm_first = -1;
static lv_obj_t *s_pm_obj;
static void panel_meas_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_pm_r0 = now; return; }
    if (!s_pm_r0 || !s_pm_obj) return;
    int ms = (int)((now - s_pm_r0) / 1000);
    s_pm_r0 = 0;
    if (s_pm_first < 0) s_pm_first = ms;
    s_pm_frames++;
    if (ms > s_pm_max) s_pm_max = ms;
}
static void panel_meas_begin(lv_obj_t *o)
{
    static bool hooked;
    if (!hooked) {
        lv_display_add_event_cb(lv_display_get_default(), panel_meas_cb, LV_EVENT_RENDER_START, NULL);
        lv_display_add_event_cb(lv_display_get_default(), panel_meas_cb, LV_EVENT_RENDER_READY, NULL);
        hooked = true;
    }
    s_pm_obj = o;
    s_pm_t0 = esp_timer_get_time();
    s_pm_frames = s_pm_max = 0;
    s_pm_first = -1;
}
#define SETTINGS_WARM_MS 30000   // after boot, once the pal and the pictures have settled
static int s_settings_opens;
static bool s_settings_warm;
static void panel_meas_end(lv_obj_t *o)
{
    if (o != s_pm_obj) return;
    s_pm_obj = NULL;
    int ms = (int)((esp_timer_get_time() - s_pm_t0) / 1000);
    if (ms < 60 || o != s_settings) return;   // Settings for now (the reported one)
    use_log("panel settings: %.1f fps (%d frames in %d ms, max %d ms, first %d ms; open %d since boot, warm %d)",
            s_pm_frames * 1000.0f / ms, s_pm_frames, ms, s_pm_max, s_pm_first, ++s_settings_opens, s_settings_warm);
}
static void panel_opened(lv_anim_t *a)
{
    panel_meas_end(a->var);
    avatar_cover(true);
    sprites_hold(HOLD_PANEL, false);
    // opaque apps hide the pal completely; the Notetaker disc still animates it
    sprites_hold(HOLD_COVER, s_panel != s_notes);
    if (s_prev_panel && s_prev_panel != s_panel) {
        if (s_cams && s_prev_panel == s_cams) camapp_hidden();
        if (s_livep && s_prev_panel == s_livep) liveapp_hidden();
        lv_obj_add_flag(s_prev_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_translate_y(s_prev_panel, 0, 0);
    }
    s_prev_panel = NULL;
    if (s_panel == s_pals) { s_pals_up = true; pal_live_arm(); }   // home is covered now
    anim_clock_log("panel slide");
    mem_mark(s_panel == s_pals ? "Pals open" : (s_music && s_panel == s_music) ? "Music open" : "panel open");
}
static void pals_closed(void);
static lv_obj_t *s_music;   // the Music app's panel (music.c fills it), made on first open
static void panel_closed(lv_anim_t *a)
{
    if (s_cams && a->var == s_cams) camapp_hidden();   // its pictures go back to PSRAM
    if (s_livep && a->var == s_livep) liveapp_hidden();   // hangs up
    if (a->var == s_pals) pals_closed();   // a panel, not a screen: no SCREEN_UNLOADED ever came
    if (s_music && a->var == s_music) music_hidden();   // its pictures go back to PSRAM
    lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_translate_y(a->var, 0, 0);
    sprites_hold(HOLD_PANEL, false);
    if (a->exec_cb) anim_clock_log("panel slide");
    mem_mark(a->var == s_pals ? "Pals closed" : (s_music && a->var == s_music) ? "Music closed" : "panel closed");
}
static void panel_opened_cb(void *o) { panel_opened(&(lv_anim_t){ .var = o, .exec_cb = (lv_anim_exec_xcb_t)panel_exec }); }
static void panel_closed_cb(void *o) { panel_closed(&(lv_anim_t){ .var = o, .exec_cb = (lv_anim_exec_xcb_t)panel_exec }); }
static void panel_slide(lv_obj_t *o, int32_t to, bool closing)
{
    if (closing && o == s_pals) pal_live_stop();   // home's own frame first, then it shows
    sprites_hold(HOLD_PANEL, true);
    anim_clock_start();
    gp_spring(o, panel_exec, closing ? panel_closed_cb : panel_opened_cb,
              lv_obj_get_style_translate_y(o, 0), to, s_release_v, 0.40f, 0.92f);
    s_release_v = 0;
}

static void log_ram(const char *what)
{
    ESP_LOGI("nav", "%s: internal RAM free %u KB (largest %u KB)", what,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}

// the open panel slides away to `to` (466 down, -466 up) on the panel spring, and the pal shows
static void panel_leave(int32_t to)
{
    lv_obj_t *p = s_panel;
    s_panel = NULL;
    avatar_cover(false);
    sprites_hold(HOLD_COVER, false);
    panel_slide(p, to, true);
    log_ram("panel closing");
}

#define sheet_grabber(o) ui_sheet_grabber((o), UI_SHEET_GRAB_Y)   // the grab bar (ui_drag.c): every bottom sheet

// slide a panel in from the bottom, or (target = home) slide the open one away:
// both leave upward, like closing an app on a phone
static void go(lv_obj_t *target, lv_screen_load_anim_t anim)
{
    (void)anim;
    if (target == s_home) {
        if (!s_panel) return;
        panel_leave(466);   // every app drops down and away, as a pull down takes it (owner 20 Dec 12:29 PM)
        return;
    }
    if (s_panel == target) return;
    watch_backdrop_lift();   // an app slides in on the screen: Alerts' gradient never over it
    if (target != s_music) music_drop_pictures();   // Pals and the rest need Music's kept art's room
    s_prev_panel = s_panel;   // hidden once the new one has slid over it
    s_panel = target;
    lv_obj_move_foreground(target);
    ui_sheet_grabber(target, target == s_music ? UI_SHEET_GRAB_Y_TOP : UI_SHEET_GRAB_Y);   // the grab bar, made once (every app pulls down home)
    lv_obj_set_style_translate_y(target, 466, 0);
    lv_obj_remove_flag(target, LV_OBJ_FLAG_HIDDEN);
    panel_meas_begin(target);
    panel_slide(target, 0, false);
    log_ram("panel opening");
}

// close at once (doze, wake): no animation
static void panel_close_now(void)
{
    if (!s_panel) return;
    gp_spring_stop(s_panel);
    panel_closed(&(lv_anim_t){ .var = s_panel });
    if (s_prev_panel) panel_closed(&(lv_anim_t){ .var = s_prev_panel });
    s_prev_panel = NULL;
    s_panel = NULL;
    avatar_cover(false);
    sprites_hold(HOLD_COVER, false);
}

// ------------------------------------------------------------------- tray

// ----------------------------------------------------------------- sheets
//
// The tray and the chat are sheets on the home screen that follow the finger.
// Each has a progress v: 0 closed, 1 open. On release they spring to 0 or 1.

enum { SHEET_TRAY = 0, SHEET_CHAT = 1 };
static float s_v[2];                    // progress of each sheet
static lv_obj_t *s_chat_sheet;
static lv_obj_t *s_apps_grid;            // the drawer's page (build_apps)

static void chat_restore_once(void);
static void chat_backdrop(bool opening);
static void camcards_prefetch(void);
static void camcards_release(void);
static int64_t s_sm_prep_us;   // (sheet_meas_begin, below)
// Messages comes up as one picture of itself, made just before its first step (20 Dec: opening drew its live rows at
// 31-36 ms a frame, 23 fps, where closing took 8-12). Home above it isn't drawn again. The real sheet waits below the
// screen and takes over as it lands, or the moment anything stops the move. No room for the picture: live, as before.
static lv_obj_t *s_open_back;
static lv_draw_buf_t *s_open_shot;
static bool chat_fully_out(void) { return s_v[SHEET_CHAT] >= 1.0f && !s_open_shot; }
static void open_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    const lv_area_t *o = &s_open_back->coords;
    if (!s_open_shot || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    if (!lv_area_intersect(&c, &layer->_clip_area, o)) return;
    while (layer->draw_task_head) {   // what's under it, drawn first (as ui_backdrop.c)
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    int ext = ((int)s_open_shot->header.w - 466) / 2;   // what the sheet draws past its edges
    for (int y = c.y1; y <= c.y2; y++)
        memcpy(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride + (size_t)(c.x1 - layer->buf_area.x1) * 2,
               s_open_shot->data + (size_t)(y - o->y1 + ext) * s_open_shot->header.stride + (size_t)(c.x1 - o->x1 + ext) * 2,
               (size_t)(c.x2 - c.x1 + 1) * 2);
}
static void open_cover_cb(lv_event_t *e)   // opaque: nothing under it is drawn
{
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res != LV_COVER_RES_MASKED && s_open_shot && lv_area_is_in(lv_event_get_cover_area(e), &s_open_back->coords, 0))
        info->res = LV_COVER_RES_COVER;
}
static void open_shot_drop(void)     // display lock held; the real sheet goes where the picture is
{
    if (s_open_back) {
        lv_obj_delete(s_open_back);
        s_open_back = NULL;
        lv_obj_set_style_translate_y(s_chat_sheet, (int32_t)((1.0f - s_v[SHEET_CHAT]) * 466), 0);
    }
    if (!s_open_shot) return;
    lv_draw_buf_destroy(s_open_shot);
    s_open_shot = NULL;
}
#define OPEN_SHOT_KB 450   // RGB565 466x466 is 424 KB
static void open_shot_take(void);
static void apply_sheet(int which, float v)
{
    int64_t prep0 = esp_timer_get_time();
    if (which == SHEET_CHAT && v > 0) chat_restore_once();
    s_v[which] = v;
    float shown = v < 0 ? 0 : v;
    if (which == SHEET_TRAY) {
        // The Apps page rises from the bottom with the finger. It is opaque,
        // so the pal under it is held still (no frames to redraw).
        lv_obj_set_style_translate_y(s_apps, (int32_t)((1.0f - v) * 466), 0);
        if (shown > 0) {
            if (lv_obj_has_flag(s_apps, LV_OBJ_FLAG_HIDDEN)) {
                sheet_grabber(s_apps);   // the grab bar, made once
                if (s_apps_grid) lv_obj_scroll_to_y(s_apps_grid, 0, LV_ANIM_OFF);   // always from its top
            }
            lv_obj_remove_flag(s_apps, LV_OBJ_FLAG_HIDDEN);
            sprites_hold(HOLD_DRAG, true);
        } else if (s_panel != s_apps) {
            lv_obj_add_flag(s_apps, LV_OBJ_FLAG_HIDDEN);
            sprites_hold(HOLD_DRAG, false);
        }
    } else {
        // Messages rises from the bottom like every app and a pull down takes it home (owner 20 Dec 12:29 PM)
        if (shown <= 0) open_shot_drop();   // back down: nothing to show
        lv_obj_set_style_translate_y(s_open_back ? s_open_back : s_chat_sheet, (int32_t)((1.0f - v) * 466), 0);
        bool was_hidden = lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
        if (shown > 0 && was_hidden) {
            ui_glide_forget(s_chat_list);
            watch_backdrop_lift();   // Alerts' gradient (on the screen while it's open) never over Messages
            camcards_prefetch();   // the newest camera card's still, from the SD card (if the tile press didn't already)
            chat_backdrop(true);   // the pal as it is now, before the sheet covers it
            sheet_grabber(s_chat_sheet);   // the grab bar, made once
            s_sm_prep_us += esp_timer_get_time() - prep0;   // (with the history read at the first open after boot)
        }
        if (shown > 0) lv_obj_remove_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
        else if (!was_hidden) { lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN); chat_backdrop(false); camcards_release(); }
        // the pal holds still while the chat is out, and hides once it's covered
        sprites_hold(HOLD_CHAT, shown > 0);
        if (!s_panel) avatar_cover(shown >= 0.999f);
    }
}

// Sheets move in px (0 closed .. 466 open) on the shared spring, which starts
// with the finger's release velocity (gesture_physics.c).
#define SHEET_D 466.0f
static void sheet_apply(void *obj, int32_t px)
{
    s_anim_steps++;
    apply_sheet(obj == &s_v[SHEET_TRAY] ? SHEET_TRAY : SHEET_CHAT, px / SHEET_D);
}

// Real-use fps of the two home sheets (Messages pulled down, the drawer pushed up), from the finger's
// first move to the settle, tagged with the home face: Watch's full-screen backdrop vs the pal.
// One line per gesture to battery.log (use_log), as no serial can be read without a reset.
// The line also splits the gesture (19 Dec, real use 21-39 fps with the same frame times): the spring
// after the finger lifts ("settle": every frame moves, so a held finger can't pull it down), the
// time the first frame spent getting Messages ready ("first"), and how many rows it holds.
static int64_t s_sm_t0, s_sm_r0, s_sm_rel_t;
static int s_sm_frames, s_sm_max, s_sm_which = -1, s_sm_rel_f;
static void sheet_meas_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_sm_r0 = now; return; }
    if (!s_sm_r0) return;
    int ms = (int)((now - s_sm_r0) / 1000);
    s_sm_r0 = 0;
    if (s_sm_which < 0) return;
    s_sm_frames++;
    if (ms > s_sm_max) s_sm_max = ms;
}
static void sheet_meas_begin(int which)
{
    static bool hooked;
    if (!hooked) {
        lv_display_add_event_cb(lv_display_get_default(), sheet_meas_cb, LV_EVENT_RENDER_START, NULL);
        lv_display_add_event_cb(lv_display_get_default(), sheet_meas_cb, LV_EVENT_RENDER_READY, NULL);
        hooked = true;
    }
    s_sm_which = which;
    // Messages: the render split too, in real use (20 Dec: it opened at 18-27 fps and closed at 38-42; the open
    // and close lines side by side say whether the way up draws more, waits on the panel, or redraws more)
    if (which == SHEET_CHAT) ui_meas_begin("messages sheet");
    s_sm_t0 = esp_timer_get_time();
    s_sm_frames = s_sm_max = 0;
    s_sm_rel_t = 0;
    s_sm_prep_us = 0;
}
static void sheet_meas_release(int which)
{
    if (s_sm_which != which || s_sm_rel_t) return;
    s_sm_rel_t = esp_timer_get_time();
    s_sm_rel_f = s_sm_frames;
}
static void sheet_meas_end(int which)
{
    if (s_sm_which != which) return;
    s_sm_which = -1;
    bool shot = s_open_shot != NULL;
    if (which == SHEET_CHAT) ui_meas_end("messages sheet");   // logged just before its "sheet messages" line
    int ms = (int)((esp_timer_get_time() - s_sm_t0) / 1000);
    if (ms < 60) return;
    int64_t now = esp_timer_get_time();
    int sms = s_sm_rel_t ? (int)((now - s_sm_rel_t) / 1000) : 0;
    float sfps = sms > 0 ? (s_sm_frames - s_sm_rel_f) * 1000.0f / sms : 0;
    use_log("sheet %s on %s: %.1f fps (%d frames in %d ms, max %d ms; %s, settle %.1f fps, first %d ms, %d rows)",
            which == SHEET_CHAT ? "messages" : "drawer", voicechat_on() ? "v2" : home_watch_on() ? "watch" : "pals",
            s_sm_frames * 1000.0f / ms, s_sm_frames, ms, s_sm_max, s_v[which] >= 0.5f ? shot ? "open, one picture" : "open" : "close", sfps,
            (int)(s_sm_prep_us / 1000), which == SHEET_CHAT && s_chat_list ? (int)lv_obj_get_child_count(s_chat_list) : 0);
}

static void open_shot_take(void)     // from shut, before the first step (a tap's spring, or the finger's first move)
{
    if (s_v[SHEET_CHAT] > 0 || s_open_shot) return;
    // Alerts' picture made ahead goes first: it goes at the next tick anyway (off home), and with it held there was no
    // room for this one (20 Dec 9:52 PM: largest piece 576 KB without it, 280 with)
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < OPEN_SHOT_KB * 1024) watch_warm_free();
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < OPEN_SHOT_KB * 1024) return;
    apply_sheet(SHEET_CHAT, 0.002f);   // shown, still below the screen: its first-time work now, not mid-move
    int64_t t0 = esp_timer_get_time();
    lv_obj_update_layout(s_chat_sheet);
    s_open_shot = lv_snapshot_take(s_chat_sheet, LV_COLOR_FORMAT_RGB565);
    if (s_open_shot && (s_open_shot->header.w < 466 || s_open_shot->header.h < s_open_shot->header.w)) open_shot_drop();
    if (s_open_shot) {
        s_open_back = lv_obj_create(lv_obj_get_parent(s_chat_sheet));
        lv_obj_remove_style_all(s_open_back);
        lv_obj_set_size(s_open_back, 466, 466);
        lv_obj_remove_flag(s_open_back, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(s_open_back, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
        lv_obj_set_style_translate_y(s_open_back, 465, 0);
        lv_obj_add_event_cb(s_open_back, open_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
        lv_obj_add_event_cb(s_open_back, open_cover_cb, LV_EVENT_COVER_CHECK, NULL);
        lv_obj_update_layout(s_open_back);
    }
    s_sm_prep_us += esp_timer_get_time() - t0;
}

static void apps_became_panel(void);
static void settle_done(void *obj)
{
    sheet_meas_end(obj == &s_v[SHEET_TRAY] ? SHEET_TRAY : SHEET_CHAT);
    if (obj == &s_v[SHEET_CHAT]) open_shot_drop();   // the real sheet is where its picture was
    sprites_hold(HOLD_SHEET, false);
    anim_clock_log("sheet settle");
    // the chat settled (open or shut): one full redraw, so no stale strip of it
    // can stay behind at the bottom edge (owner, 10 Dec: blue from the weather
    // card under the home bar)
    if (obj == &s_v[SHEET_CHAT]) lv_obj_invalidate(lv_screen_active());
    if (obj == &s_v[SHEET_TRAY] && s_v[SHEET_TRAY] >= 1.0f) apps_became_panel();
    else if (obj == &s_v[SHEET_TRAY]) sprites_hold(HOLD_DRAG, false);
}

// spring from wherever the finger let go to fully open or closed;
// v_open: finger speed toward "open" in px/ms
static bool s_chat_swiped;   // the chat was just swiped away by hand (read once by main)
static void settle_v(int which, bool open, float v_open)
{
    // a tap (the Chat tile, the home bar) opens with no drag before it: measured from here (19 Dec: UI v2 homes
    // had no sheet lines in battery.log, so the data cache A/B had nothing to compare)
    if (s_sm_which != which) sheet_meas_begin(which);
    sheet_meas_release(which);
    if (which == SHEET_CHAT && open) open_shot_take();   // (only from shut)
    sprites_hold(HOLD_SHEET, true);
    anim_clock_start();
    // fast first, then slowing, no long glide (owner, 16 Dec 10:04 PM; drag_logic.h)
    if (v_open > DRAG_SHEET_VMAX) v_open = DRAG_SHEET_VMAX;
    if (v_open < -DRAG_SHEET_VMAX) v_open = -DRAG_SHEET_VMAX;
    gp_spring(&s_v[which], sheet_apply, settle_done, s_v[which] * SHEET_D, open ? SHEET_D : 0, v_open,
              DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);
}
static void settle(int which, bool open) { settle_v(which, open, 0); }
// Opening a closed sheet is easy (owner, 16 Dec 3:39 PM: "it takes a few times", "make it more
// sensitive"): 40 px toward open is enough unless the finger was heading back. A slow frame can
// leave the drag one or two samples, so its flick speed reads low and a quarter of the screen
// was rarely reached by a quick swipe from the edge.
#define SHEET_OPEN_PX 40
static bool sheet_opens(float pulled_px, float toward_open)
{
    return pulled_px >= SHEET_OPEN_PX && toward_open > -0.05f;
}

static void stop_settle(int which)
{
    gp_spring_stop(&s_v[which]);
    if (which == SHEET_CHAT) open_shot_drop();
}

static bool sheet_open(int which) { return s_v[which] > 0.5f; }


// ------------------------------------------------------------------ drag

enum { DRAG_NONE, DRAG_TRAY, DRAG_CHAT, DRAG_IGNORE, DRAG_ALERTS };
bool (*nav_talking_hook)(void);
static volatile bool s_swipe_hush;
bool nav_take_swipe_hush(void) { bool h = s_swipe_hush; s_swipe_hush = false; return h; }
static int s_drag = DRAG_NONE;
static bool s_last_was_drag;
static lv_point_t s_p0;
static float s_base;

static float rubber(float raw)
{
    if (raw > 1) return 1 + gp_rubber((raw - 1) * SHEET_D, SHEET_D) / SHEET_D;
    return raw < 0 ? 0 : raw;
}
static ui_drag_t s_g;   // the finger, vertical (ui_drag: shared with every screen)

static int64_t s_chat_touch_at;   // last touch, ask or typed word in the chat (ms)
static void chat_touched(void) { s_chat_touch_at = esp_timer_get_time() / 1000; }

static void drag_cb(lv_event_t *e)
{
    chat_touched();
    if (s_panel) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        s_drag = DRAG_NONE;
        s_last_was_drag = false;
        s_p0 = p;
        ui_drag_begin(&s_g, p.y);
        return;
    }
    int dx = p.x - s_p0.x, dy = p.y - s_p0.y;
    if (code == LV_EVENT_PRESSING) {
        ui_drag_move(&s_g, p.y);
        if (s_drag == DRAG_NONE) {
            if (LV_ABS(dx) < 8 && LV_ABS(dy) < 8) return;          // still a tap
            if (LV_ABS(dx) > LV_ABS(dy)) { s_drag = DRAG_IGNORE; return; }
            int64_t prep_t0, prep_us = 0;
            if (sheet_open(SHEET_CHAT))      { s_drag = DRAG_IGNORE; return; }   // Messages: the shared pull down (pull_down_tick)
            else if (sheet_open(SHEET_TRAY)) { s_drag = DRAG_TRAY; s_base = 1; }
            else if (dy > 0) {
                // a pull down on home opens Alerts, as on iPhone and Apple Watch (owner, 19 Dec 2:18 PM);
                // Messages is the Apps drawer's Chat tile. It follows the finger and opens on a let-go past SHEET_OPEN_PX.
                s_drag = DRAG_ALERTS;
                watch_pull_begin();   // the list comes down with the finger (owner, 19 Dec 2:32 PM)
                watch_pull_move(dy);
                return;
            }
            else if (nav_talking_hook && nav_talking_hook()) {   // the pal is speaking: the swipe stops it, no drawer (owner, 9 Dec)
                s_drag = DRAG_IGNORE;
                s_swipe_hush = true;
                return;
            }
            else                             { s_drag = DRAG_TRAY; s_base = 0; }
            stop_settle(s_drag == DRAG_CHAT ? SHEET_CHAT : SHEET_TRAY);
            sheet_meas_begin(s_drag == DRAG_CHAT ? SHEET_CHAT : SHEET_TRAY);
            s_sm_prep_us = prep_us;
            if (s_drag == DRAG_CHAT && !s_base) open_shot_take();
        }
        // from closed: 1:1 at first, then stickier (drag_sheet_follow); an open sheet tracks 1:1
        if (s_drag == DRAG_ALERTS) { watch_pull_move(dy); return; }
        if (s_drag == DRAG_CHAT) apply_sheet(SHEET_CHAT, rubber(s_base ? s_base - dy / SHEET_D : drag_sheet_follow(-dy, SHEET_D) / SHEET_D));   // from the bottom
        else if (s_drag == DRAG_TRAY) apply_sheet(SHEET_TRAY, rubber(s_base ? s_base - dy / SHEET_D : drag_sheet_follow(-dy, SHEET_D) / SHEET_D));
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_drag == DRAG_CHAT || s_drag == DRAG_TRAY) {
            int which = s_drag == DRAG_CHAT ? SHEET_CHAT : SHEET_TRAY;
            float v = ui_drag_velocity(&s_g);              // px/ms, + = finger down
            float toward_open = -v;   // both rise from the bottom (20 Dec)
            // project where the flick would come to rest; snap to the nearer end
            bool open = ui_drag_settle_open(s_base * SHEET_D, s_v[which] * SHEET_D, toward_open, SHEET_D);
            if (s_base == 0 && which == SHEET_CHAT && sheet_opens(-dy, toward_open)) open = true;   // the chat only
            if (which == SHEET_CHAT && !open && s_base == 1) s_chat_swiped = true;   // you closed it: it stays closed
            settle_v(which, open, toward_open);
            s_last_was_drag = true;
        } else if (s_drag == DRAG_ALERTS) {
            float v = ui_drag_velocity(&s_g);
            watch_pull_end(sheet_opens(dy, v), v);   // past the line, not flicked back up: springs open; else back up
            s_last_was_drag = true;
        } else if (s_drag == DRAG_NONE && dy >= SHEET_OPEN_PX && dy > LV_ABS(dx) &&
                   !sheet_open(SHEET_CHAT) && !sheet_open(SHEET_TRAY)) {
            // a swipe down so quick the touch only saw where it started and ended: Alerts too, sliding in
            watch_pull_begin();
            watch_pull_end(true, 1.0f);
            s_last_was_drag = true;
        } else if (s_drag == DRAG_NONE) {
            // a tap: outside the tray card closes the tray; on plain home it's EV_TOUCH
            if (!sheet_open(SHEET_CHAT)) {
                // arg 1: on the pal (the middle of the screen), 0: around it
                int ddx = p.x - 233, ddy = p.y - 245;
                // arg: bit 0 on the pal, then x and y (10 bits each)
                app_post(EV_TOUCH, (ddx * ddx + ddy * ddy < 150 * 150) | (int)p.x << 1 | (int)p.y << 11);
            }
        } else {
            s_last_was_drag = true;
        }
        s_drag = DRAG_NONE;
    }
}

// The alerts badge sits on the top layer, right where a pull down starts. A press there went to the
// badge alone, and with LVGL's press lock its CLICKED came on release wherever the finger went: the pull
// opened alerts instead of the chat (owner, 16 Dec 8:25 PM, "two or three tries"). The badge now feeds
// home's drag too, and only a press that stayed a tap opens alerts.
void nav_home_drag_attach(lv_obj_t *o)
{
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_PRESS_LOST, NULL);
}
bool nav_last_was_drag(void) { return s_last_was_drag; }

// ------------------------------------------------------------------- apps
//
// Swipe up on home: a full-screen, opaque Apps page with a 3-column grid of
// rounded tiles. It follows the finger in, then becomes a panel (swipe up on
// its home bar to close). Tiles open the chat, Pals and Settings.

#define A_BG      0x000000
#define A_CHAT    0xF2A33A
#define A_PALS    0x2A2724
#define A_SET     0x8E8A86
#define A_THEME   0x5E5CE6   // Light/Dark tile: indigo
#define A_REC_ON  0x34C759   // Recording tile while listening: iOS green
static lv_obj_t *s_rec_tile, *s_rec_dot;
static void rec_tile_refresh(void)
{
    if (!s_rec_tile) return;
    bool on = audio_ambient_enabled();
    lv_obj_set_style_bg_color(s_rec_tile, lv_color_hex(on ? A_REC_ON : A_SET), 0);
    if (on) lv_obj_remove_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
}
static lv_obj_t *s_theme_label, *s_theme_cut;
static void theme_toggle(void);
#define A_SOON    0x2E2C2A
#define A_INK     0xF3EDE4
#define A_MUTED   0x8A847C
#define A_GREEN   0x34D36B
enum { TILE_CHAT, TILE_PALS, TILE_SETTINGS, TILE_CAMERA, TILE_THEME, TILE_REC, TILE_WATCH, TILE_MUSIC, TILE_HAPTICS, TILE_CAMS, TILE_GUIDE, TILE_LIVE, TILES_N };

static lv_obj_t *s_pal_tile_img;
static lv_obj_t *s_pal_tile_face;
static uint8_t *s_tile_still;            // current pal's first idle frame, for the Pals tile
static lv_image_dsc_t s_tile_dsc;

static void open_pals(void);
static void m_show(int page);
static void m_show_sound(void);
static void m_show_voice(void);   // Settings > Sound & voice > Voice (MP_VOICE is declared further down)
static void apps_became_panel(void)
{
    stop_settle(SHEET_TRAY);
    s_v[SHEET_TRAY] = 0;   // the sheet is done; from here it is a panel
    lv_obj_set_style_translate_y(s_apps, 0, 0);
    sprites_hold(HOLD_DRAG, false);
    s_prev_panel = NULL;
    s_panel = s_apps;
    panel_opened(&(lv_anim_t){ .var = s_apps });
    log_ram("apps open");
}

// every button squishes when pressed and springs back with a little overshoot: ui_press.c

static void tile_open(int which);
static void music_open_panel(void);
static void hlab_open_panel(void);
static void cams_open_panel(void);
static void guide_open_panel(void);
static void live_open_panel(void);
#define TILE_TAP_GAP_US 350000   // a double tap on a tile opens its app once
static void tile_cb(lv_event_t *e)
{
    // the app slides in on the tap itself; the tile's pop-back plays under it (owner, 19 Dec 7:49 AM:
    // "still a lag between clicking settings and that screen dragging up": the 140 ms wait went)
    // one open per tap: a second tap while the app is still sliding in over the tiles is ignored
    static int64_t last_us;
    int64_t now = esp_timer_get_time();
    if (now - last_us < TILE_TAP_GAP_US) return;
    last_us = now;
    tile_open((int)(intptr_t)lv_event_get_user_data(e));
}
static void tile_open(int which)
{
    switch (which) {
    case TILE_CHAT:
        // chat is a sheet on home: close Apps under it, then pull the chat down
        panel_close_now();
        scroll_open_mid();
        settle(SHEET_CHAT, true);
        break;
    case TILE_PALS: open_pals(); break;
    case TILE_SETTINGS: m_show(0); go(s_settings, LV_SCR_LOAD_ANIM_NONE); break;   // always the top list
    case TILE_WATCH: go(s_home, LV_SCR_LOAD_ANIM_NONE); watch_open_list(); break;
    case TILE_MUSIC: music_open_panel(); break;
    case TILE_HAPTICS: hlab_open_panel(); break;
    case TILE_CAMS: cams_open_panel(); break;
    case TILE_GUIDE: guide_open_panel(); break;
    case TILE_LIVE: live_open_panel(); break;
    case TILE_THEME: theme_toggle(); break;
    case TILE_REC: audio_set_ambient_saved(!audio_ambient_enabled()); rec_tile_refresh(); break;
    default: break;
    }
}

extern const lv_image_dsc_t icon_chat, icon_pals, icon_settings, icon_music, icon_haptics, icon_cameras, icon_guide, icon_live;
#define APPS_CLIP 62   // the drawer's page starts here: 8 px under its grab bar (48..54)
#define APP_LABEL_FONT (&inter_regular_28)    // tile names: Regular 28, one size above the chat (owner, 11 Dec 8:00)
static void chat_tile_pressed_cb(lv_event_t *e) { (void)e; camcards_prefetch(); }
// The drawer's page: cx, cy is where the centre lands on the SCREEN with the page at its top. Measured from the page's
// top, not with at(): that counts from the middle of the page less its bottom padding, so everything sat 24 px higher
// than it said, the Silent pill behind the grab bar, and making the page shorter moved it all up again (owner photos,
// 20 Dec 7:07 and 7:15 PM: "Wrong direction. Everything needs to move down").
static void page_at(lv_obj_t *o, int cx, int cy)
{
    lv_obj_update_layout(o);
    lv_obj_align(o, LV_ALIGN_TOP_MID, cx - 233, cy - lv_obj_get_height(o) / 2 - APPS_CLIP);
}
static lv_obj_t *icon_tile(int i, int cx, int cy, const lv_image_dsc_t *img, const char *name)
{
    lv_obj_t *par = s_apps_grid ? s_apps_grid : s_apps;
    lv_obj_t *t = lv_image_create(par);
    lv_image_set_src(t, img);
    page_at(t, cx, cy);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(t, 10);
    lv_obj_add_event_cb(t, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    if (i == TILE_CHAT) lv_obj_add_event_cb(t, chat_tile_pressed_cb, LV_EVENT_PRESSED, NULL);   // a head start on its pictures
    ui_press_add(t);
    lv_obj_t *l = label(par, APP_LABEL_FONT, 0xF2F2F2, name);   // was SemiBold 16 (owner, 11 Dec 7:39: "still the old size")
    if (i == TILE_PALS) {   // "Characters" is longer than its 124 px column: a size down and 1 px tighter clears Haptics
        lv_obj_set_style_text_font(l, &inter_regular_26, 0);
        lv_obj_set_style_text_letter_space(l, -1, 0);
    }
    // the label's box starts right at the icon's bottom; Inter 28's letters sit 8 px
    // into it, so 8 px of black between icon and name, 28 px to the next row's icon
    // (owner, 11 Dec 6:29: less space above the name, more under it)
    page_at(l, cx, cy + 50 + 0 + 18);
    return t;
}

#define APP_TILE 116

// ------------------------------------------------- brightness (Apps drawer)
// Control Center style: a wide pill with a sun; drag anywhere on it and the
// fill follows the finger. 10-100 %, saved in NVS ("puffs"/"bright").
#define BRIGHT_W   200
#define BRIGHT_H   34
#define BRIGHT_MIN 10
// One Control Center pill; brightness and (with a speaker) volume use it.
typedef struct {
    lv_obj_t *track, *fill;
    int pct, min;
    void (*apply)(int pct, bool done);   // done: the finger lifted (save it)
    ui_detent_t det;   // a click per 1 % while dragged (owner, 17 Dec 1:04 PM)
} pill_t;
static pill_t s_bright_pill = { .pct = 100, .min = BRIGHT_MIN };
#define s_bright_pct s_bright_pill.pct

int nav_brightness(void) { return s_bright_pct; }

static void pill_show(pill_t *pl)
{
    if (pl->fill) lv_obj_set_width(pl->fill, BRIGHT_H + (BRIGHT_W - BRIGHT_H) * (pl->pct - pl->min) / (100 - pl->min));
}

static lv_obj_t *s_set_scroll;
static void set_scroll_cb(lv_event_t *e)   // timing: how smooth a Settings scroll is
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL_BEGIN) anim_clock_start();
    else if (code == LV_EVENT_SCROLL) s_anim_steps++;
    else if (code == LV_EVENT_SCROLL_END) anim_clock_log("settings scroll");
}
static void pill_cb(lv_event_t *e)
{
    pill_t *pl = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    // The first 10 px decide (owner, 17 Dec 4:09 PM): within ±35° of sideways the slider takes the
    // drag (the list stops scrolling) and keeps it till the finger lifts; steeper, it lets go and the
    // list scrolls. Nothing moves before that; a tap still sets it where it lands.
    static lv_point_t p0;
    static int mode;   // 0 undecided, 1 the slider's, -1 the list's
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) { p0 = p; mode = 0; ui_detent_begin(&pl->det, pl->pct, pl->min, 100); return; }
    if (code == LV_EVENT_PRESSING) {
        if (mode < 0) return;
        if (mode == 0) {
            mode = drag_slide_decide(p.x - p0.x, p.y - p0.y);
            if (mode <= 0) return;
            if (s_set_scroll) lv_obj_remove_flag(s_set_scroll, LV_OBJ_FLAG_SCROLLABLE);   // the finger drives the slider now
        }
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_set_scroll) lv_obj_add_flag(s_set_scroll, LV_OBJ_FLAG_SCROLLABLE);
        bool tap = code == LV_EVENT_RELEASED && mode == 0;
        int was = mode;
        mode = 0;
        if (tap) code = LV_EVENT_PRESSED;   // set where it landed, below, then saved
        else { ui_detent_end(); if (was > 0) pl->apply(pl->pct, true); return; }
    }
    {
        lv_area_t a;
        lv_obj_get_coords(pl->track, &a);
        int x = p.x - a.x1 - BRIGHT_H / 2;
        int pct = pl->min + x * (100 - pl->min) / (BRIGHT_W - BRIGHT_H);
        pct = pct < pl->min ? pl->min : pct > 100 ? 100 : pct;
        if (pct != pl->pct) {
            pl->pct = pct;
            pill_show(pl);
            pl->apply(pct, false);
        }
        if (code == LV_EVENT_PRESSED) { ui_detent_end(); pl->apply(pl->pct, true); }   // a tap sets it quietly
        else ui_detent_move(&pl->det, pct, pl->min, 100);
    }
}

static void pill_build(lv_obj_t *parent, pill_t *pl)
{
    pl->track = box(parent, BRIGHT_W, BRIGHT_H, LV_RADIUS_CIRCLE, 0x3A3A3C);
    lv_obj_center(pl->track);
    lv_obj_set_style_clip_corner(pl->track, true, 0);
    lv_obj_add_flag(pl->track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(pl->track, LV_OBJ_FLAG_GESTURE_BUBBLE);
    pl->fill = box(pl->track, BRIGHT_W, BRIGHT_H, LV_RADIUS_CIRCLE, 0xFEFEFE);   // white; blue in light mode
    lv_obj_align(pl->fill, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_remove_flag(pl->fill, LV_OBJ_FLAG_CLICKABLE);
    ui_press_own_haptic(pl->track);   // a volume or brightness drag never buzzes (owner, 17 Dec 11:38 AM)
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_PRESSED, pl);
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_PRESSING, pl);
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_RELEASED, pl);
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_PRESS_LOST, pl);
    pill_show(pl);
}

static lv_obj_t *s_bright_val;   // "60%" at the right of the Brightness row, like Volume (owner, 11 Dec 6:30)
// The panel's brightness is a command on the same bus as the frames: sent from the drag it waited
// for the frame going out, on every 1 % (owner, 17 Dec 4:09 PM: the drag lagged). Now the drag only
// notes the level; once per drawn frame, after it's out, the newest level is sent, if it changed.
static volatile int s_bright_want = -1, s_bright_sent = -1;
static void bright_frame_cb(lv_event_t *e)
{
    (void)e;
    int want = s_bright_want;
    if (want < 0 || want == s_bright_sent) return;
    s_bright_sent = want;
    bsp_display_brightness_set(want);
}
static void bright_apply(int pct, bool done)
{
    static bool hooked;
    if (!hooked) { hooked = true; lv_display_add_event_cb(lv_display_get_default(), bright_frame_cb, LV_EVENT_REFR_READY, NULL); }
    if (s_bright_val) lv_label_set_text_fmt(s_bright_val, "%d%%", pct);
    if (!done) { s_bright_want = pct; return; }
    s_bright_want = -1;
    s_bright_sent = -1;
    bsp_display_brightness_set(pct);   // the finger lifted: exactly where it ended
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_u8(n, "bright", (uint8_t)pct);
        nvs_commit(n);
        nvs_close(n);
    }
    ESP_LOGI("nav", "brightness %d%%", pct);
}


#if CONFIG_PUFFS_SPEAKER
// Speaker volume: same pill; a little chime on release so you hear the level.
static pill_t s_vol_pill = { .min = 10 };   // never silent: Incognito is the mute (owner, 10 Dec)
static lv_obj_t *s_vol_val;   // "45%" at the right of the Volume row, live (owner, 10 Dec)
static void vol_apply(int pct, bool done)
{
    audio_set_volume(pct, done);
    if (s_vol_val) lv_label_set_text_fmt(s_vol_val, "%d%%", audio_volume());
    if (done) audio_chime(true);
}
#endif

// Incognito (owner, 10 Dec, approved mockup): a pill at the top of the drawer.
// On: no chimes, no voice, replies as text only. Off: dark grey, grey text;
// on: white, black text.
// Its icon (16 Dec 6:17 PM): a bell, slashed while Silent is on, that rings once when tapped
// (bell_anim.h; frames pre-drawn by tools/make_bell_icon.py). Only the icon redraws, 40 ms a frame
// for under half a second; nothing runs at rest.
extern const lv_image_dsc_t icon_bell_40, icon_bell_slash_40;
extern const lv_image_dsc_t *const icon_bell_on[BELL_ON_FRAMES], *const icon_bell_off[BELL_OFF_FRAMES];
static lv_obj_t *s_incog_pill, *s_incog_icon, *s_incog_label;
static lv_timer_t *s_bell_timer;
static int s_bell_frame;
static bool s_bell_on;
static void bell_stop(void)
{
    if (s_bell_timer) { lv_timer_delete(s_bell_timer); s_bell_timer = NULL; }
}
static void bell_tick(lv_timer_t *t)
{
    (void)t;
    if (++s_bell_frame >= bell_frames(s_bell_on)) {   // the last frame was the resting icon
        bell_stop();
        return;
    }
    lv_image_set_src(s_incog_icon, (s_bell_on ? icon_bell_on : icon_bell_off)[s_bell_frame]);
}
static void bell_ring(bool on)
{
    bell_stop();
    s_bell_on = on;
    s_bell_frame = 0;
    lv_image_set_src(s_incog_icon, (on ? icon_bell_on : icon_bell_off)[0]);
    s_bell_timer = lv_timer_create(bell_tick, BELL_FRAME_MS, NULL);
}
static void incog_show(void)
{
    bool on = audio_incognito();
    bell_stop();   // a change from elsewhere (the Mac's quiet / loud) shows at once, no ring
    lv_image_set_src(s_incog_icon, on ? &icon_bell_slash_40 : &icon_bell_40);
    // on: the status strip's orange (owner, 19 Dec 7:42 AM: the white pill was easy to miss)
    lv_obj_set_style_bg_color(s_incog_pill, lv_color_hex(on ? 0xFF9F0A : 0x2C2C2E), 0);
    uint32_t ink = on ? 0xFFFFFD : 0x8E8E93;   // 0xFFFFFD: white on orange in light mode too (the theme swaps 0xFFFFFF)
    lv_obj_set_style_text_color(s_incog_label, lv_color_hex(ink), 0);
    lv_obj_set_style_image_recolor(s_incog_icon, lv_color_hex(ink), 0);
}
static void incog_cb(lv_event_t *e)
{
    (void)e;
    audio_set_incognito(!audio_incognito());
    incog_show();
    bell_ring(audio_incognito());   // a tap rings the bell once (the buzz below starts with it)
    avatar_set_incognito(audio_incognito());
    // the person, 16 Dec: Silent buzzes like a phone's silent switch (two taps on, one light tap off).
    // Only this tap: the Mac's overnight "quiet"/"loud" stays still.
    haptic_play(audio_incognito() ? HAPTIC_SILENT_ON : HAPTIC_SILENT_OFF);
}

// The drawer stopped scrolling: what LVGL last sent for the bottom rows goes to the log, then the
// whole drawer is redrawn once (owner photo, 13 Dec 2:22 PM: a pink piece of the Music icon from an
// earlier scroll stayed at rows ~428-440 under black; chat has done the same since 11 Dec)
static void apps_scroll_end_cb(lv_event_t *e)
{
    (void)e;
    fbtrace_rgb_log("drawer scroll end");
    lv_obj_invalidate(s_apps);
}

static void build_apps(void)
{
    s_apps = new_screen();   // opaque, full screen, hidden
    lv_obj_set_style_bg_color(s_apps, lv_color_hex(A_BG), 0);

    // Three across (owner, 10 Dec, mockup incognito-3across): iOS-style icons
    // pre-rendered on the Mac (tools/make_icons.py), drawn 1:1, 24 px apart.
    // The whole drawer is one page that scrolls together (owner, 10 Dec): the
    // status row, the Incognito pill and the icons; no part stays fixed. Lower
    // rows may clip at the round edge on purpose. Pulling down (with the page
    // at its top) still closes the drawer (notes_drag_cb).
    #define APPS_GRID_Y  186                 // just under the pill
    #define APPS_COL(c)  (233 + ((c) - 1) * 124)   // 100 px icons, 24 px gaps: 109, 233, 357
    // Grabber, Silent pill and icons stack under the status strip (ui_status.h), equal gaps apart
    // (owner, 19 Dec 7:48 AM: "make the distance equal"). They start below UI_STATUS_BOTTOM: at
    // y 27 the grabber and the pill's top sat under the strip (owner photo, 19 Dec 8:31 AM).
    #define APPS_GAP       18                                    // grabber -> pill -> icons
    #define APPS_GRAB_H    6
    #define APPS_PILL_H    56
    #define APPS_GRAB_TOP  (UI_STATUS_BOTTOM + 8)                // 48: 8 px under the strip
    // Nothing of the page shows above APPS_CLIP, 8 px under the bar: scrolled, the pill can't slide up behind it
    #define APPS_PILL_TOP  (APPS_GRAB_TOP + APPS_GRAB_H + APPS_GAP)   // 72
    #define APPS_ICON_TOP  (APPS_PILL_TOP + APPS_PILL_H + APPS_GAP)   // 146: first row's 100 px icons
    #define APPS_ROW(r)  (APPS_ICON_TOP + 50 - APPS_GRID_Y + (r) * 166)   // 166: the next row clears a name by 16 px (10:28)
    s_apps_grid = lv_obj_create(s_apps);
    lv_obj_remove_style_all(s_apps_grid);
    lv_obj_set_size(s_apps_grid, 466, 466 - APPS_CLIP);
    lv_obj_set_pos(s_apps_grid, 0, APPS_CLIP);
    lv_obj_set_style_pad_bottom(s_apps_grid, 48, 0);   // the last labels can come up clear of the bottom edge
    lv_obj_add_flag(s_apps_grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_remove_flag(s_apps_grid, LV_OBJ_FLAG_SCROLL_ELASTIC);   // at the top a pull down is the drawer's, not a rubber band
    lv_obj_set_scroll_dir(s_apps_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_apps_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_apps_grid, apps_scroll_end_cb, LV_EVENT_SCROLL_END, NULL);
    // Six apps, two full rows: the old order with Watching gone (owner, 18 Dec 8:14 PM), so each
    // tile after it moves up one slot (the switcher went back to this drawer, 18 Dec 8:25 PM)
    icon_tile(TILE_CHAT, APPS_COL(0), APPS_ROW(0) + APPS_GRID_Y, &icon_chat, "Chat");
    icon_tile(TILE_PALS, APPS_COL(1), APPS_ROW(0) + APPS_GRID_Y, &icon_pals, "Characters");   // renamed (owner, 20 Dec 5:13 PM); code names stay
    // Haptics (16 Dec 5:58 PM): top right; no LAB tag, it's no longer experimental (owner, 19 Dec 7:39 AM)
    icon_tile(TILE_MUSIC, APPS_COL(2), APPS_ROW(0) + APPS_GRID_Y, &icon_music, "Sonos");   // named Sonos, Sonos logo icon (owner, 19 Dec 11:42 AM)
    icon_tile(TILE_HAPTICS, APPS_COL(0), APPS_ROW(1) + APPS_GRID_Y, &icon_haptics, "Haptics");   // traded places with Sonos (owner, 20 Dec 7:35 PM)
    icon_tile(TILE_SETTINGS, APPS_COL(1), APPS_ROW(1) + APPS_GRID_Y, &icon_settings, "Settings");
    // Cameras (Google Home camera alerts, mockup cameras-app.png OK'd 17 Dec 10:58 PM)
    icon_tile(TILE_CAMS, APPS_COL(2), APPS_ROW(1) + APPS_GRID_Y, &icon_cameras, "Cameras");
    // Guide: a QR code for guide.html that people scan (owner, 19 Dec 1:19 PM; mockup guide-qr OK'd 1:52 PM).
    // Third row, bottom left: the drawer scrolls to it.
    icon_tile(TILE_GUIDE, APPS_COL(0), APPS_ROW(2) + APPS_GRID_Y, &icon_guide, "Guide");
#if CONFIG_PUFFS_LIVE_VOICE
    // Live voice (owner, 21 Dec 2026): opening it starts a call, leaving it hangs up
    icon_tile(TILE_LIVE, APPS_COL(1), APPS_ROW(2) + APPS_GRID_Y, &icon_live, "Live");
#endif
    // Incognito: a big pill, as tall as Watching's Change / Looks good buttons
    // (56 px), 40 px glyph, 26 px label; 30 px under the status row and 30 px
    // above the icons (owner, 10 Dec)
    s_incog_pill = box(s_apps_grid, 220, APPS_PILL_H, LV_RADIUS_CIRCLE, 0x2C2C2E);
    page_at(s_incog_pill, 233, APPS_PILL_TOP + APPS_PILL_H / 2);   // centre 100 (owner, 19 Dec 7:47 AM: "no reason this needs 30% of the screen")
    lv_obj_set_flex_flow(s_incog_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_incog_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_incog_pill, 8, 0);
    lv_obj_add_flag(s_incog_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_incog_pill, 8);
    lv_obj_add_event_cb(s_incog_pill, incog_cb, LV_EVENT_CLICKED, NULL);
    s_incog_icon = lv_image_create(s_incog_pill);
    lv_image_set_src(s_incog_icon, &icon_bell_40);
    lv_obj_add_flag(s_incog_icon, LV_OBJ_FLAG_FLOATING);   // out of the row: at the far left (owner, 16 Dec 8:28 PM)
    lv_obj_align(s_incog_icon, LV_ALIGN_LEFT_MID, 18, 0);
    lv_obj_set_style_image_recolor_opa(s_incog_icon, LV_OPA_COVER, 0);
    s_incog_label = label(s_incog_pill, &inter_regular_28, 0x8E8E93, "Silent");
    lv_obj_add_flag(s_incog_label, LV_OBJ_FLAG_FLOATING);   // bell on one side, Silent on the other (owner, 16 Dec 10:06 PM)
    lv_obj_align(s_incog_label, LV_ALIGN_RIGHT_MID, -22, 0);
    ui_press_add(s_incog_pill);
    ui_press_own_haptic(s_incog_pill);   // it plays Silent on/off itself
    incog_show();
    // no Watching icon any more (owner, 18 Dec 8:14 PM): the unread count is the home badge's alone
    // Dark mode, Recording and Brightness live in Settings (owner, layout A)
    // its grab bar is the shared one (apply_sheet, ui_sheet_grabber), in the room kept by APPS_GRAB_TOP
}

// the Pals tile shows the current pal's face (its first idle frame, zoomed in)
static void apps_tile_refresh(void)
{
    if (!s_pal_tile_img) return;   // the Pals icon is a fixed picture now
    if (s_pal_tile_face) lv_obj_add_flag(s_pal_tile_face, LV_OBJ_FLAG_HIDDEN);
    if (!sprites_active() && s_pal_tile_face) lv_obj_remove_flag(s_pal_tile_face, LV_OBJ_FLAG_HIDDEN);
    if (!sprites_active()) return;
    int w, h;
    uint8_t *still = sprites_load_still(sprites_pal(), &w, &h);
    if (!still) {
        ESP_LOGW("nav", "Pals tile: no picture for %s", sprites_pal());
        if (s_pal_tile_face) lv_obj_remove_flag(s_pal_tile_face, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    // Bake the tile picture once: the head region, scaled down to the tile
    // (2x2 box filter) with the rounded corners already black. Drawn as a
    // plain 1:1 image, it costs nothing extra when the Apps page slides; a
    // stretched 466 px image in a corner-clipped tile was re-sampled and
    // masked on every frame of every slide.
    const int T = APP_TILE, R = 18;
    uint16_t *px = heap_caps_malloc(T * T * 2, MALLOC_CAP_SPIRAM);
    if (!px) { heap_caps_free(still); return; }
    const uint16_t *src = (const uint16_t *)still;
    // tile window in source pixels: the picture zoomed to 200 px with the
    // head (upper quarter) in the middle, as before
    float k = (float)w / 200.0f;
    float x0 = (100 - T / 2) * k, y0 = (100 - 200 * 110 / 466 - T / 2) * k;
    for (int y = 0; y < T; y++) {
        for (int x = 0; x < T; x++) {
            int sx = (int)(x0 + x * k), sy = (int)(y0 + y * k);
            if (sx < 0) sx = 0;
            if (sy < 0) sy = 0;
            if (sx > w - 2) sx = w - 2;
            if (sy > h - 2) sy = h - 2;
            uint32_t r = 0, g = 0, b = 0;
            for (int dy = 0; dy < 2; dy++)
                for (int dx = 0; dx < 2; dx++) {
                    uint16_t c = src[(sy + dy) * w + sx + dx];
                    r += c >> 11; g += (c >> 5) & 63; b += c & 31;
                }
            uint16_t c = (uint16_t)(((r / 4) << 11) | ((g / 4) << 5) | (b / 4));
            // rounded corners: black outside the corner circles
            int cx = x < R ? R - x : x >= T - R ? x - (T - R - 1) : 0;
            int cy = y < R ? R - y : y >= T - R ? y - (T - R - 1) : 0;
            if (cx && cy && cx * cx + cy * cy > R * R) c = s_light ? 0xFFFF : 0;
            px[y * T + x] = c;
        }
    }
    heap_caps_free(still);
    lv_image_set_src(s_pal_tile_img, NULL);
    heap_caps_free(s_tile_still);
    s_tile_still = (uint8_t *)px;
    s_tile_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = T, .h = T, .stride = T * 2 },
        .data_size = (uint32_t)T * T * 2, .data = s_tile_still,
    };
    lv_image_set_src(s_pal_tile_img, &s_tile_dsc);
    lv_obj_set_size(s_pal_tile_img, T, T);
    lv_obj_center(s_pal_tile_img);
}

// ------------------------------------------------------------------- pals
//
// Pick which pal lives on the keychain. Swipe left and right; Choose saves it.

// The list comes from the card: every folder under /sdcard/puffs/sprites with
// an idle row. The pals that ship come first, in this order, with their names;
// any other folder (your own pals) follows, named after its folder. Nothing
// private is ever written into the code.
#define PALS_MAX 16
static const char *const KNOWN_DIR[] = { "tansy", "moss", "pip", "fox", "flurry", "juniper", "zip", "tansy-hifi" };
static const char *const KNOWN_NAME[] = { "Tansy", "Moss", "Pip", "Fox", "Flurry", "Juniper", "Zip", "Tansy HD" };   // HD: the Blender idle test
// retired pals stay on the card but out of the picker (13 Dec: active pals only)
static const char *const RETIRED_DIR[] = { "tansy", "tansy-hifi", "pip", "flurry", "juniper" };
static bool pal_retired(const char *d)
{
    for (int k = 0; k < (int)(sizeof(RETIRED_DIR) / sizeof(RETIRED_DIR[0])); k++)
        if (!strcmp(d, RETIRED_DIR[k]) || (!strncmp(d, "tansy", 5))) return true;
    return false;
}
static char PAL_DIR[PALS_MAX][24], PAL_NAME[PALS_MAX][24];
static int PALS_N;
static void pals_scan(void)
{
    int n = 0;
    for (int k = 0; k < (int)(sizeof(KNOWN_DIR) / sizeof(KNOWN_DIR[0])) && n < PALS_MAX; k++)
        if (!pal_retired(KNOWN_DIR[k]) && sprites_pal_present(KNOWN_DIR[k])) {
            strlcpy(PAL_DIR[n], KNOWN_DIR[k], sizeof(PAL_DIR[n]));
            strlcpy(PAL_NAME[n], KNOWN_NAME[k], sizeof(PAL_NAME[n]));
            n++;
        }
    DIR *d = opendir("/sdcard/puffs/sprites");
    struct dirent *e;
    while (d && (e = readdir(d)) && n < PALS_MAX) {
        // skip hidden folders and the uploader's "x.new" / "x.old-1": a half-copied
        // set showed up and froze when picked (Santa, 9 Dec)
        if (e->d_name[0] == '.' || strchr(e->d_name, '.') || strlen(e->d_name) >= sizeof(PAL_DIR[0])) continue;
        bool known = false;
        for (int k = 0; k < (int)(sizeof(KNOWN_DIR) / sizeof(KNOWN_DIR[0])); k++) known |= !strcmp(e->d_name, KNOWN_DIR[k]);
        if (known || pal_retired(e->d_name) || !sprites_pal_present(e->d_name)) continue;
        strlcpy(PAL_DIR[n], e->d_name, sizeof(PAL_DIR[n]));
        strlcpy(PAL_NAME[n], e->d_name, sizeof(PAL_NAME[n]));
        PAL_NAME[n][0] = (char)toupper((unsigned char)PAL_NAME[n][0]);
        n++;
    }
    if (d) closedir(d);
    if (n == 0) {   // no card: still show the first pal, as "not on the card"
        strlcpy(PAL_DIR[0], KNOWN_DIR[0], sizeof(PAL_DIR[0]));
        strlcpy(PAL_NAME[0], KNOWN_NAME[0], sizeof(PAL_NAME[0]));
        n = 1;
    }
    PALS_N = n;
    ESP_LOGI("nav", "pals: %d on the card", n);
}
static int s_pal_i;
// Pal pictures, pre-scaled once into PSRAM at the exact sizes they're shown
// (big in the middle, small and dimmed at the sides): sliding them is then a
// plain copy per frame, no live resampling or recolouring.
// Tap-to-pick (owner, 13 Dec 10:18 PM: the kids press the pal, not Choose): the middle pal is the
// button, 300 px; neighbours peek in from the edges, dimmed to ~45%
#define PAL_SMALL 150
#define PAL_PAGE  230   // drag distance for one page turn (Cover Flow)
#define PAL_SIDE  235   // a neighbour's centre, px from the middle: half of it past the glass
#define PAL_DOTS_Y 408
#define PAL_HINT_Y 430
#define PAL_PICK_MS 520 // the bounce and tick are seen, then home
// Cover Flow: each pal pre-made at PAL_STEPS sizes, small and dim (0) to
// full size (PAL_STEPS - 1); a drag picks the nearest size each frame, so the
// incoming pal grows with no live resizing (~0.5 MB of PSRAM per pal)
#define PAL_STEPS 4   // 150, 190, 230, 270 px (PAL_BIG 270 since 19 Dec): ~430 KB per pal, three pals kept (the question buffer is no longer held, 13 Dec)
static uint16_t *s_pal_px[PALS_MAX][PAL_STEPS];
static lv_image_dsc_t s_pal_dsc[PALS_MAX][PAL_STEPS];
static int s_slot_step[3] = { -1, -1, -1 };   // size step shown in each slot
static bool s_pal_tried[PALS_MAX];
// Every pal's small picture, made once in the background after boot and kept (owner, 13 Dec: the
// pal itself always, never a grey circle with its name): until a slot's real size is ready it
// shows this one scaled up. PAL_THUMB^2 * 2 bytes each: 12.5 KB, ~100 KB for 8 pals.
#define PAL_THUMB 80
static uint16_t *s_thumb[PALS_MAX];
static lv_image_dsc_t s_thumb_dsc[PALS_MAX];
static char s_thumb_dir[PALS_MAX][24];
static bool s_thumb_queued[PALS_MAX];
static bool s_slot_real[3];        // the slot shows its pal's own picture at the size asked
static int s_slot_scale[3] = { 256, 256, 256 };   // the slot image's resting scale (a stand-in is scaled up)
static lv_obj_t *s_pal_none_name[3];
static lv_obj_t *s_pal_title, *s_pal_img[3], *s_pal_none[3], *s_pal_dot[PALS_MAX], *s_pal_hint, *s_pal_check, *s_pal_row;
static bool s_pal_picking;   // the pick's bounce is playing: touches wait
static lv_obj_t *s_pal_live, *s_pal_live_img;
static lv_timer_t *s_pal_live_timer;
static bool s_pal_live_on;

// The square of the source picture to show: the pal's own body (its non-black
// pixels), centred, with a little room, so every pal fills the preview the same
// whatever padding its frames have (the busts looked too big, 9 Dec).
static void still_crop(const uint16_t *src, int w, int h, int *cx0, int *cy0, int *side)
{
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2) {
            uint16_t c = src[y * w + x];
            if ((c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
        }
    if (x1 < 0) { *cx0 = 0; *cy0 = 0; *side = w; return; }
    int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    int sd = (bw > bh ? bw : bh) * 108 / 100;
    *side = sd;
    *cx0 = (x0 + x1) / 2 - sd / 2;
    *cy0 = (y0 + y1) / 2 - sd / 2;
}
static uint16_t *scale_still_ex(const uint16_t *src, int w, int h, int n, int dim256, bool crop, bool light)
{
    uint16_t *dst = heap_caps_malloc((size_t)n * n * 2, MALLOC_CAP_SPIRAM);
    if (!dst) {
        ESP_LOGW("nav", "pals: no room for a %d px preview (PSRAM largest block %u KB)", n,
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return NULL;
    }
    int ox = 0, oy = 0, side = w;
    if (crop) still_crop(src, w, h, &ox, &oy, &side);
    float k = (float)side / n;
    int box = (int)k < 1 ? 1 : (int)k;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int sx = ox + (int)(x * k), sy = oy + (int)(y * k);
            uint32_t r = 0, g = 0, b = 0, cnt = 0;
            for (int dy = 0; dy < box; dy += box > 2 ? box / 2 : 1)
                for (int dx = 0; dx < box; dx += box > 2 ? box / 2 : 1) {
                    int px = sx + dx, py = sy + dy;
                    uint16_t c = (px >= 0 && py >= 0 && px < w && py < h) ? src[py * w + px] : 0;   // outside the frame: black
                    r += c >> 11; g += (c >> 5) & 63; b += c & 31; cnt++;
                }
            r = r * dim256 / cnt / 256; g = g * dim256 / cnt / 256; b = b * dim256 / cnt / 256;
            if (light && r < 3 && g < 6 && b < 3) { r = 31; g = 63; b = 31; }   // black backdrop -> white page
            dst[y * n + x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    return dst;
}

// The pal's ready-cropped PAL_BIG square: preview.bin on the card, or made
// once from the first idle frame and saved there for next time. An older,
// bigger preview.bin is shrunk to PAL_BIG and saved again (a smaller read).
static uint16_t *pal_preview(const char *dir, int *side)
{
    int64_t t0 = esp_timer_get_time();
    uint16_t *pv = sprites_load_preview(dir, side);
    if (pv && *side < PAL_BIG) {   // an older, smaller one (240): made again from the pal's frames, not blown up
        heap_caps_free(pv);
        pv = NULL;
    }
    if (pv && *side != PAL_BIG) {
        uint16_t *small = scale_still_ex(pv, *side, *side, PAL_BIG, 256, false, false);
        heap_caps_free(pv);
        pv = small;
        if (pv) {
            *side = PAL_BIG;
            ESP_LOGI("nav", "pals: %s/preview.bin made %d px (%s)", dir, PAL_BIG,
                     sprites_save_preview(dir, pv, PAL_BIG) ? "saved" : "couldn't save");
        }
    }
    if (pv) {
        ESP_LOGI("nav", "pals: %s preview read in %d ms", dir, (int)((esp_timer_get_time() - t0) / 1000));
        return pv;
    }
    int w, h;
    uint8_t *full = sprites_load_still(dir, &w, &h);
    if (!full) return NULL;
    pv = scale_still_ex((const uint16_t *)full, w, h, PAL_BIG, 256, true, false);
    heap_caps_free(full);
    if (!pv) return NULL;
    *side = PAL_BIG;
    bool saved = sprites_save_preview(dir, pv, PAL_BIG);
    ESP_LOGI("nav", "pals: made %s/preview.bin in %d ms (%s)", dir, (int)((esp_timer_get_time() - t0) / 1000),
             saved ? "saved" : "couldn't save");
    return pv;
}

// Pictures are made off the screen's thread (owner, 10 Dec: the switcher
// was janky): a small task reads the card and makes the sizes, then hands
// them over. A swipe never waits on the card; a pal not ready yet shows its
// name in a soft circle. Kept: the pal in the middle and its neighbours, and
// the next ones out when PSRAM allows.
typedef struct { int i; bool thumb; char dir[24]; } pal_job_t;
static QueueHandle_t s_pal_q;
static bool s_pal_queued[PALS_MAX];
static void pal_slots_refresh(void);
static void pal_free(int i)
{
    s_pal_tried[i] = false;
    for (int k = 0; k < PAL_STEPS; k++)
        if (s_pal_px[i][k]) { lv_image_cache_drop(s_pal_px[i][k]); heap_caps_free(s_pal_px[i][k]); s_pal_px[i][k] = NULL; }
}
static bool s_pals_open;   // the picker is on screen: its pictures are wanted
static int pal_dist(int i)
{
    int d = (i - s_pal_i + PALS_N) % PALS_N;
    return d <= PALS_N / 2 ? d : PALS_N - d;
}
static bool pal_wanted(int i)
{
    int d = pal_dist(i);
    // the middle one and its neighbours only, and only while the picker is open: two
    // more (~550 KB) plus everything kept after leaving ran PSRAM out, and LVGL halts
    // on a failed allocation, holding the screen (the 6:27 and 6:37 freezes, 11 Dec)
    return s_pals_open && d <= 1;
}
static void pal_prep_task(void *arg)
{
    pal_job_t job;
    for (;;) {
        if (xQueueReceive(s_pal_q, &job, portMAX_DELAY) != pdTRUE) continue;
        int64_t t0 = esp_timer_get_time();
        int side = 0;
        if (job.thumb) {
            uint16_t *pv = pal_preview(job.dir, &side);
            bool light = s_light;
            uint16_t *t = pv ? scale_still_ex(pv, side, side, PAL_THUMB, 256, false, light) : NULL;
            heap_caps_free(pv);
            bsp_display_lock(-1);
            s_thumb_queued[job.i] = false;
            bool keep = t && job.i < PALS_N && !strcmp(PAL_DIR[job.i], job.dir);
            if (keep) {
                if (s_thumb[job.i]) { lv_image_cache_drop(&s_thumb_dsc[job.i]); heap_caps_free(s_thumb[job.i]); }
                s_thumb[job.i] = t;
                strlcpy(s_thumb_dir[job.i], job.dir, sizeof(s_thumb_dir[0]));
                s_thumb_dsc[job.i] = (lv_image_dsc_t){
                    .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = PAL_THUMB, .h = PAL_THUMB, .stride = PAL_THUMB * 2 },
                    .data_size = PAL_THUMB * PAL_THUMB * 2, .data = (const uint8_t *)t,
                };
                if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();
            } else heap_caps_free(t);
            bsp_display_unlock();
            ESP_LOGI("nav", "pals: %s small picture %s in %d ms (PSRAM free %u KB)", job.dir, keep ? "ready" : "failed",
                     (int)((esp_timer_get_time() - t0) / 1000), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            continue;
        }
        uint16_t *full = pal_preview(job.dir, &side);
        uint16_t *px[PAL_STEPS] = { 0 };
        bool light = s_light;
        // The biggest size first, shown at once (owner, 16 Dec 10:06 PM: pals "very pixelated" when the
        // picker opens, then sharp): until a pal's set was made, every slot showed its 80 px small
        // picture scaled up to 300. The 300 px one, scaled down, is sharp in every slot meanwhile.
        if (full) px[PAL_STEPS - 1] = scale_still_ex(full, side, side, PAL_BIG, 256, false, light);
        bsp_display_lock(-1);
        bool early = px[PAL_STEPS - 1] && job.i < PALS_N && !strcmp(PAL_DIR[job.i], job.dir) && light == s_light && pal_wanted(job.i);
        if (early) {
            pal_free(job.i);
            s_pal_px[job.i][PAL_STEPS - 1] = px[PAL_STEPS - 1];
            s_pal_dsc[job.i][PAL_STEPS - 1] = (lv_image_dsc_t){
                .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = PAL_BIG, .h = PAL_BIG, .stride = PAL_BIG * 2 },
                .data_size = (uint32_t)PAL_BIG * PAL_BIG * 2, .data = (const uint8_t *)px[PAL_STEPS - 1],
            };
            s_pal_tried[job.i] = s_pal_px[job.i][PAL_STEPS - 1] != NULL;   // a picture came of it
            px[PAL_STEPS - 1] = NULL;   // the slot owns it now (pal_free gives it back)
            if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();
        }
        bsp_display_unlock();
        for (int k = 0; full && k < PAL_STEPS - 1; k++) {
            int n = PAL_SMALL + (PAL_BIG - PAL_SMALL) * k / (PAL_STEPS - 1);
            px[k] = scale_still_ex(full, side, side, n, 115 + 141 * k / (PAL_STEPS - 1), false, light);   // sides at ~45%
        }
        if (full) heap_caps_free(full);
        bsp_display_lock(-1);
        bool keep = job.i < PALS_N && !strcmp(PAL_DIR[job.i], job.dir) && light == s_light && pal_wanted(job.i);
        s_pal_queued[job.i] = false;
        if (keep) {
            if (!early) pal_free(job.i);
            for (int k = 0; k < PAL_STEPS; k++) {
                if (early && k == PAL_STEPS - 1) continue;   // already in (or freed meanwhile with the rest)
                int n = PAL_SMALL + (PAL_BIG - PAL_SMALL) * k / (PAL_STEPS - 1);
                s_pal_px[job.i][k] = px[k];
                if (px[k])
                    s_pal_dsc[job.i][k] = (lv_image_dsc_t){
                        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = n, .h = n, .stride = n * 2 },
                        .data_size = (uint32_t)n * n * 2, .data = (const uint8_t *)px[k],
                    };
            }
            // tried only when a picture came of it: a failed one (PSRAM short) is asked for again the
            // next time the picker moves, instead of a name in a circle for good (sheet #35, 12 Dec)
            bool any = false;
            for (int k = 0; k < PAL_STEPS; k++) any |= s_pal_px[job.i][k] != NULL;
            s_pal_tried[job.i] = any;
            if (!full || !s_pal_px[job.i][PAL_STEPS - 1])
                ESP_LOGW("nav", "pals: no picture for %s (PSRAM free %u KB, largest %u KB)", job.dir,
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                         (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();
        } else {
            for (int k = 0; k < PAL_STEPS; k++) if (px[k]) heap_caps_free(px[k]);
        }
        bsp_display_unlock();
        ESP_LOGI("nav", "pals: %s ready in %d ms%s", job.dir, (int)((esp_timer_get_time() - t0) / 1000), keep ? "" : " (not needed now)");
    }
}
static void pal_q_make(void)
{
    if (s_pal_q) return;
    s_pal_q = xQueueCreate(2 * PALS_MAX, sizeof(pal_job_t));   // room for every small picture and the big ones
    // its stack in PSRAM: internal RAM is tight; it only touches the card and PSRAM
    xTaskCreatePinnedToCoreWithCaps(pal_prep_task, "palprep", 6144, NULL, 2, NULL, 1, MALLOC_CAP_SPIRAM);
}
static bool thumb_ok(int i) { return i >= 0 && i < PALS_N && s_thumb[i] && !strcmp(s_thumb_dir[i], PAL_DIR[i]); }
// every pal's small picture, those still missing (after boot, and on each open: a new pal on the card)
static void pal_thumbs_request(void)
{
    pal_q_make();
    for (int i = 0; i < PALS_N; i++) {
        if (thumb_ok(i) || s_thumb_queued[i]) continue;
        pal_job_t job = { .i = i, .thumb = true };
        strlcpy(job.dir, PAL_DIR[i], sizeof(job.dir));
        if (xQueueSend(s_pal_q, &job, 0) == pdTRUE) s_thumb_queued[i] = true;
    }
}
static void pal_thumbs_boot(lv_timer_t *t)
{
    (void)t;
    pals_scan();
    pal_thumbs_request();
}
static void pal_request(int i)
{
    if (i < 0 || i >= PALS_N || s_pal_tried[i] || s_pal_queued[i]) return;
    pal_q_make();
    pal_job_t job = { .i = i };
    strlcpy(job.dir, PAL_DIR[i], sizeof(job.dir));
    if (xQueueSend(s_pal_q, &job, 0) == pdTRUE) s_pal_queued[i] = true;
}
// keep what's near the middle, ask for what's missing (nearest first)
static void pal_window(void)
{
    for (int i = 0; i < PALS_N; i++) if (!pal_wanted(i) && s_pal_px[i][0]) pal_free(i);
    for (int d = 0; d <= 2; d++)
        for (int sgn = 1; sgn >= -1; sgn -= 2) {
            int i = (s_pal_i + sgn * d + PALS_N) % PALS_N;
            if (pal_wanted(i)) pal_request(i);
            if (d == 0) break;
        }
}

// big = 1: the middle picture; 0: a dimmed neighbour. NULL until the
// background task has made it (asked for here).
static const lv_image_dsc_t *pal_still_sized(int i, int big)
{
    if (!s_pal_tried[i]) {
        pal_request(i);
        return NULL;
    }
    if (big && !s_pal_px[i][big])   // the biggest didn't fit: the largest one that did
        for (int k = PAL_STEPS - 2; k >= 0; k--)
            if (s_pal_px[i][k]) return &s_pal_dsc[i][k];
    return s_pal_px[i][big] ? &s_pal_dsc[i][big] : NULL;
}
static const lv_image_dsc_t *pal_step_dsc(int i, int step)
{
    if (!s_pal_tried[i]) { pal_request(i); return NULL; }
    return s_pal_px[i][step] ? &s_pal_dsc[i][step] : NULL;
}
static const lv_image_dsc_t *pal_still(int i) { return pal_still_sized(i, PAL_STEPS - 1); }

// page dots: the current one a long pill, centred for any count
#define PAL_DOT 9
#define PAL_DOT_LONG 24
#define PAL_DOT_GAP 7
#define PAL_TICK_GREY 0x636366
#define PAL_HINT_GREY 0x8E8E93
#define PAL_PICK_GREEN 0x30D158
static void pal_dots(void)
{
    int total = (PALS_N - 1) * (PAL_DOT + PAL_DOT_GAP) + PAL_DOT_LONG, x = 233 - total / 2;
    for (int i = 0; i < PALS_MAX; i++) {
        if (i >= PALS_N) { lv_obj_add_flag(s_pal_dot[i], LV_OBJ_FLAG_HIDDEN); continue; }
        int w = i == s_pal_i ? PAL_DOT_LONG : PAL_DOT;
        lv_obj_set_size(s_pal_dot[i], w, PAL_DOT);
        lv_obj_set_pos(s_pal_dot[i], x, PAL_DOTS_Y - PAL_DOT / 2);
        lv_obj_set_style_bg_color(s_pal_dot[i], lv_color_hex(i == s_pal_i ? theme_text(A_INK) : (s_light ? 0xC7C7CC : 0x4A4642)), 0);
        lv_obj_remove_flag(s_pal_dot[i], LV_OBJ_FLAG_HIDDEN);
        x += w + PAL_DOT_GAP;
    }
}
// Put pal i in slot k at size step: its own picture at that size; else another of its sizes or its
// small picture, scaled to the size (a moment, until the right one is made); the name in a circle
// only if the card has no picture of it at all.
static void slot_set(int k, int i, int step)
{
    int n = PAL_SMALL + (PAL_BIG - PAL_SMALL) * step / (PAL_STEPS - 1);
    const lv_image_dsc_t *d = s_pal_px[i][step] ? &s_pal_dsc[i][step] : NULL;
    s_slot_real[k] = d != NULL;
    if (!d)
        for (int j = PAL_STEPS - 1; j >= 0 && !d; j--) if (s_pal_px[i][j]) d = &s_pal_dsc[i][j];
    if (!d && thumb_ok(i)) d = &s_thumb_dsc[i];
    s_slot_step[k] = step;
    if (!d) {
        lv_obj_add_flag(s_pal_img[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_pal_none[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(s_pal_none[k], n * 8 / 10, n * 8 / 10);
        lv_label_set_text(s_pal_none_name[k], PAL_NAME[i]);
        at(s_pal_none[k], 233, PAL_Y);
        return;
    }
    s_slot_scale[k] = (int)(n * 256 / (int)d->header.w);
    lv_image_set_src(s_pal_img[k], d);   // its own size: drawn 1:1; a stand-in scaled
    lv_obj_set_size(s_pal_img[k], d->header.w, d->header.h);
    lv_image_set_scale(s_pal_img[k], (uint32_t)s_slot_scale[k]);
    at(s_pal_img[k], 233, PAL_Y);
    lv_obj_set_style_translate_x(s_pal_img[k], lv_obj_get_style_translate_x(s_pal_none[k], 0), 0);
    lv_obj_remove_flag(s_pal_img[k], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_pal_none[k], LV_OBJ_FLAG_HIDDEN);
}
static void pal_layout(int32_t dx);
static void pals_show(void)
{
    // slot 0: left neighbour, 1: centre, 2: right neighbour; pal_layout() spreads them out
    pal_live_stop();
    pal_still_sized(s_pal_i, 0);   // the middle pal's pictures are made first (16 Dec 10:06 PM)
    for (int k = 0; k < 3; k++) {
        int i = (s_pal_i + k - 1 + PALS_N) % PALS_N;
        pal_still_sized(i, 0);   // asks for the real sizes if they aren't made yet
        slot_set(k, i, k == 1 ? PAL_STEPS - 1 : 0);
    }
    lv_label_set_text(s_pal_title, PAL_NAME[s_pal_i]);
    pal_dots();
    bool here = sprites_pal_present(PAL_DIR[s_pal_i]);   // not the picture: it may still be on its way
    bool current = strcmp(sprites_pal(), PAL_DIR[s_pal_i]) == 0;
    ESP_LOGI("nav", "pals: %s here %d (still %d, on card %d), current %d", PAL_DIR[s_pal_i], here, pal_still(s_pal_i) != 0,
             sprites_pal_present(PAL_DIR[s_pal_i]), current);
    // the current pal: a grey tick and "Current pal"; another: "Tap to pick"
    lv_obj_set_style_bg_color(s_pal_check, lv_color_hex(PAL_TICK_GREY), 0);
    if (current) lv_obj_remove_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_transform_scale(s_pal_check, 256, 0);
    lv_label_set_text(s_pal_hint, current ? "Current character" : here ? "Tap to pick" : "Not on card");
    lv_obj_set_style_text_color(s_pal_hint, lv_color_hex(PAL_HINT_GREY), 0);
    pal_layout(0);
    pal_window();
    pal_live_arm();   // the middle pal moves a moment later
}

// ---- the middle pal moves (owner, 17 Dec 9:57 AM: "Animate the middle pal"). The sharp still shows
// first; PAL_LIVE_MS later the sprite player plays this pal's idle row into s_pal_live with home's own
// two frame buffers (home is covered: no new PSRAM). A touch, a pick or closing puts the still back.
#define PAL_LIVE_MS 150
static void pal_live_first(const lv_image_dsc_t *d)   // the display lock is held (sprite task)
{
    int ox, oy, side;
    still_crop((const uint16_t *)d->data, d->header.w, d->header.h, &ox, &oy, &side);
    if (side < 1) side = d->header.w;
    int k = PAL_BIG * 256 / side;
    lv_obj_set_size(s_pal_live_img, d->header.w, d->header.h);
    lv_image_set_pivot(s_pal_live_img, 0, 0);
    lv_image_set_scale(s_pal_live_img, (uint32_t)k);
    lv_obj_set_pos(s_pal_live_img, -ox * k / 256, -oy * k / 256);
    lv_obj_remove_flag(s_pal_live, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_pal_img[1], LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_pal_check);
}
static void pal_live_stop(void)
{
    if (s_pal_live_timer) { lv_timer_delete(s_pal_live_timer); s_pal_live_timer = NULL; }
    if (!s_pal_live_on) return;
    s_pal_live_on = false;
    sprites_guest(NULL, NULL, NULL);   // under the display lock: no frame lands after this
    lv_obj_add_flag(s_pal_live, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(s_pal_live_img, NULL);
    if (s_slot_real[1]) lv_obj_remove_flag(s_pal_img[1], LV_OBJ_FLAG_HIDDEN);
}
static void pal_live_go(lv_timer_t *t)
{
    (void)t;
    s_pal_live_timer = NULL;
    if (!s_pals_open || !s_pals_up || s_pal_picking || s_light || !s_slot_real[1] ||
        !sprites_pal_present(PAL_DIR[s_pal_i]))
        return;
    lv_obj_set_style_translate_x(s_pal_live, lv_obj_get_style_translate_x(s_pal_img[1], 0), 0);
    s_pal_live_on = true;
    sprites_guest(PAL_DIR[s_pal_i], s_pal_live_img, pal_live_first);
}
static void pal_live_arm(void)
{
    pal_live_stop();
    if (!s_pals_open || !s_pals_up) return;
    s_pal_live_timer = lv_timer_create(pal_live_go, PAL_LIVE_MS, NULL);
    lv_timer_set_repeat_count(s_pal_live_timer, 1);
    lv_timer_set_auto_delete(s_pal_live_timer, true);
}

// a picture arrived from the background task: show it where its pal is
static void pal_slots_refresh(void)
{
    for (int k = 0; k < 3; k++)   // a slot still on a stand-in (or the circle) takes the better picture now
        if (!s_slot_real[k]) slot_set(k, (s_pal_i + k - 1 + PALS_N) % PALS_N, s_slot_step[k] < 0 ? 0 : s_slot_step[k]);
}

// Cover Flow: the middle pal full size; neighbours smaller, dimmer and to
// the side. dx is the drag (or glide) in px: one PAL_PAGE moves everything
// along by one place, growing the next pal as it reaches the middle.
static void pal_layout(int32_t dx)
{
    // No live scaling or fading (three scaled pictures a frame made the
    // swipe choppy): each slot shows the pre-made size step nearest to how
    // close it is to the middle, so the incoming pal grows as you drag.
    for (int k = 0; k < 3; k++) {
        float pos = (k - 1) + (float)dx / PAL_PAGE;     // 0 = middle
        float t = fabsf(pos);
        float off = t <= 1 ? t * PAL_SIDE : PAL_SIDE + (t - 1) * 140;
        int x = (int)(pos < 0 ? -off : off);
        lv_obj_set_style_translate_x(s_pal_img[k], x, 0);
        lv_obj_set_style_translate_x(s_pal_none[k], x, 0);
        int step = (int)((1.0f - (t < 1 ? t : 1)) * (PAL_STEPS - 1) + 0.5f);
        if (step != s_slot_step[k]) {
            int i = (s_pal_i + k - 1 + PALS_N) % PALS_N;
            pal_step_dsc(i, step);   // asks for the real sizes if they aren't made yet
            slot_set(k, i, step);    // pre-made at this size (drawn 1:1), or a stand-in until it is
        }
        if (k == 1) {
            lv_obj_set_style_translate_x(s_pal_check, x, 0);
            if (t > 0.3f) lv_obj_add_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
        }
    }
    // the picture nearest the middle (the biggest) over the others
    int front = 1, best = -1;
    for (int k = 0; k < 3; k++) if (s_slot_step[k] > best) { best = s_slot_step[k]; front = k; }
    // only when the order changes: every reorder invalidates the whole row (466 x 466), and
    // doing it each frame (the check went last, so the picture always "moved") redrew the
    // full screen on every frame of a swipe (owner, 16 Dec: improve the switcher's fps)
    int ci = lv_obj_get_index(s_pal_check);
    if (lv_obj_get_index(s_pal_img[front]) != ci - 1 || lv_obj_get_index(s_pal_none[front]) != ci - 2) {
        lv_obj_move_foreground(s_pal_none[front]);
        lv_obj_move_foreground(s_pal_img[front]);
        lv_obj_move_foreground(s_pal_check);
    }
}

static void pal_slide_exec(void *o, int32_t v) { (void)o; s_anim_steps++; pal_layout(v); }

// The row follows the finger 1:1; on release the flick is projected
// (like the sheets) and the row glides on to the next pal or springs back.
static int s_pal_go;   // -1/0/+1: where the glide is heading
static void pal_glide_done(lv_anim_t *a)
{
    (void)a;
    anim_clock_log("pals glide");   // frames per glide (owner, 16 Dec: the switcher's fps)
    if (s_pal_go) {
        s_pal_i = (s_pal_i + s_pal_go + PALS_N) % PALS_N;
        ESP_LOGI("nav", "pals: now %s", PAL_NAME[s_pal_i]);
        if (!ui_micro_tap_quiet()) ui_micro_ticks(1);   // one Click as the new pal lands in the middle (owner, 16 Dec 8:28 PM, back 9:05 PM)
    }
    s_pal_go = 0;
    pals_show();   // also lays the three out again, brings back the check and keeps only the pictures near the middle
}
static void pals_choose_cb(lv_event_t *e);
static void pal_squeeze(bool in);
static void pal_glide(int32_t from)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_pal_row);
    lv_anim_set_exec_cb(&a, pal_slide_exec);
    lv_anim_set_values(&a, from, -s_pal_go * PAL_PAGE);
    lv_anim_set_duration(&a, s_pal_go ? 200 : 260);
    lv_anim_set_path_cb(&a, s_pal_go ? lv_anim_path_ease_out : lv_anim_path_overshoot);
    lv_anim_set_completed_cb(&a, pal_glide_done);
    anim_clock_start();
    lv_anim_start(&a);
}
static void pals_swipe_cb(lv_event_t *e)
{
    static bool active, squeezed;
    static lv_point_t p0;
    static ui_drag_t g;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        active = !s_pal_picking && p.y < 440;   // not the home bar at the bottom
        squeezed = false;
        if (active) {
            pal_live_stop();   // the still back before anything moves
            lv_anim_delete(s_pal_row, pal_slide_exec);
            if (s_pal_go) pal_glide_done(NULL);   // a glide still running: land it now
            ui_drag_begin(&g, p.x);
            audio_click_warm();   // the ticks after a swipe play at once (8:04 PM)
            p0 = p;
            if (pals_tap_action(0, p.x, p.y) == 0) { pal_squeeze(true); squeezed = true; }   // the middle pal: squish
        }
        break;
    case LV_EVENT_PRESSING:
        if (active) {
            int dx = ui_drag_move(&g, p.x);
            if (squeezed && (dx >= PAL_TAP || dx <= -PAL_TAP)) { pal_squeeze(false); squeezed = false; }   // a swipe now
            pal_layout(dx);
            // the name follows whichever page is mostly in view
            int near = dx < -PAL_PAGE / 2 ? 1 : dx > PAL_PAGE / 2 ? -1 : 0;
            const char *nm = PAL_NAME[(s_pal_i + near + PALS_N) % PALS_N];
            if (strcmp(lv_label_get_text(s_pal_title), nm)) lv_label_set_text(s_pal_title, nm);
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST: {
        if (!active) break;
        active = false;
        // a leftward flick or drag past half a page brings the next pal (ui_drag, as every screen);
        // under PAL_TAP px it's a tap: the middle pal picks, a neighbour comes to the middle first
        s_pal_go = -ui_drag_release(&g, p.x, PAL_PAGE, PAL_TAP);
        int dx = g.d;
        int tap = lv_event_get_code(e) == LV_EVENT_RELEASED ? pals_tap_action(dx, p0.x, p0.y) : 2;
        ESP_LOGI("nav", "pals swipe: dx %d, projected %d, go %d, tap %d", dx, (int)ui_drag_rest(&g), s_pal_go, tap);
        if (tap == 0) {   // the middle pal: picked (it stays squished until the bounce)
            pal_layout(0);
            ui_micro_tap();   // a whole-screen panel: the tap hook skips it (20 Dec 7:01 PM)
            pals_choose_cb(NULL);
            break;
        }
        if (squeezed) pal_squeeze(false);
        if (tap == 1 || tap == -1) { s_pal_go = tap; ui_micro_tap(); }   // a side pal slides to the middle; never picks
        pal_glide(dx);
        break;
    }
    default:
        break;
    }
}

// The pick: the middle pal bounces to ~106%, a green tick pops in at its top right, the hint
// says "Picked" in green, then home with the new pal (PAL_PICK_MS). The current pal just goes home.
static void pal_scale_exec(void *o, int32_t v) { lv_image_set_scale(o, (uint32_t)v); }
static void pal_tick_exec(void *o, int32_t v) { lv_obj_set_style_transform_scale(o, v, 0); }
static void pal_anim(void *o, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, int ms, lv_anim_path_cb_t path)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}
// finger down on the middle pal: squished to ~93% and a little dimmer; cheap, it's one image
// drawn scaled for a moment, not a layer
static void pal_squeeze(bool in)
{
    lv_obj_t *im = s_pal_img[1];
    lv_anim_delete(im, pal_scale_exec);
    pal_anim(im, pal_scale_exec, lv_image_get_scale(im), in ? s_slot_scale[1] * 238 / 256 : s_slot_scale[1], in ? 90 : 160, lv_anim_path_ease_out);
    lv_obj_set_style_image_opa(im, in ? 215 : LV_OPA_COVER, 0);
}
static void pal_pick_home(lv_timer_t *t)
{
    lv_timer_delete(t);
    int i = (int)(intptr_t)lv_timer_get_user_data(t);
    s_pal_picking = false;
    lv_image_set_scale(s_pal_img[1], (uint32_t)s_slot_scale[1]);
    if (i < PALS_N && !sprites_pal_fits(PAL_DIR[i])) {   // short of room for its frames: what can be rebuilt goes first
        music_drop_pictures();   // Music's kept art (loaded again when Music opens)
        ESP_LOGI("nav", "pal %s: made room (Music's pictures), fits now: %s", PAL_DIR[i], sprites_pal_fits(PAL_DIR[i]) ? "yes" : "no");
    }
    if (i < PALS_N && sprites_set_pal(PAL_DIR[i])) {   // a pal of another size re-sizes the player: no restart (#35)
        apps_tile_refresh();
        pals_show();
        go(s_home, LV_SCR_LOAD_ANIM_NONE);   // straight home to meet the new pal (owner, 9 Dec)
    } else {
        pals_show();   // it vanished from the card ("Not on card"), or no room to switch: the current pal stays, ticked
    }
}
static void pals_choose_cb(lv_event_t *e)
{
    (void)e;
    if (s_pal_picking) return;
    pal_live_stop();   // the pick's bounce scales the still
    if (strcmp(sprites_pal(), PAL_DIR[s_pal_i]) == 0) {   // the current pal: just home
        lv_image_set_scale(s_pal_img[1], (uint32_t)s_slot_scale[1]);
        lv_obj_set_style_image_opa(s_pal_img[1], LV_OPA_COVER, 0);
        go(s_home, LV_SCR_LOAD_ANIM_NONE);
        return;
    }
    if (!sprites_pal_present(PAL_DIR[s_pal_i])) { pal_squeeze(false); pals_show(); return; }
    s_pal_picking = true;
    lv_obj_set_style_image_opa(s_pal_img[1], LV_OPA_COVER, 0);
    lv_anim_delete(s_pal_img[1], pal_scale_exec);
    pal_anim(s_pal_img[1], pal_scale_exec, lv_image_get_scale(s_pal_img[1]), s_slot_scale[1] * 271 / 256, 260, lv_anim_path_overshoot);
    lv_obj_set_style_bg_color(s_pal_check, lv_color_hex(PAL_PICK_GREEN), 0);
    lv_obj_set_style_translate_x(s_pal_check, 0, 0);
    lv_obj_remove_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_pal_check);
    pal_anim(s_pal_check, pal_tick_exec, 0, 256, 240, lv_anim_path_overshoot);
    lv_label_set_text(s_pal_hint, "Picked");
    lv_obj_set_style_text_color(s_pal_hint, lv_color_hex(PAL_PICK_GREEN), 0);
    ESP_LOGI("nav", "pals: picked %s", PAL_DIR[s_pal_i]);
    lv_timer_create(pal_pick_home, PAL_PICK_MS, (void *)(intptr_t)s_pal_i);
}


static void build_pals(void)
{
    s_pals = new_screen();
    s_pal_title = label(s_pals, &inter_bold_28, A_INK, "");
    at(s_pal_title, 233, PAL_TITLE_Y);
    // the three pictures sit in a full-width row that slides on a swipe
    // full screen tall, so at() positions inside it are screen positions
    // (at 400 px tall every picture sat 33 px higher than asked, over the name)
    s_pal_row = box(s_pals, 466, 466, 0, 0);
    lv_obj_set_style_bg_opa(s_pal_row, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(s_pal_row, 0, 0);
    lv_obj_remove_flag(s_pal_row, LV_OBJ_FLAG_CLICKABLE);
    for (int k = 0; k < 3; k++) {
        s_pal_none[k] = box(s_pal_row, 100, 100, LV_RADIUS_CIRCLE, 0x2A2724);
        s_pal_none_name[k] = label(s_pal_none[k], &inter_regular_26, A_MUTED, "");
        lv_obj_center(s_pal_none_name[k]);
        s_pal_img[k] = lv_image_create(s_pal_row);
        lv_obj_remove_flag(s_pal_img[k], LV_OBJ_FLAG_CLICKABLE);
    }
    // the middle pal moving (17 Dec): a PAL_BIG square over the still, the frame inside it cropped like the still
    s_pal_live = lv_obj_create(s_pal_row);
    lv_obj_remove_style_all(s_pal_live);
    lv_obj_set_size(s_pal_live, PAL_BIG, PAL_BIG);
    lv_obj_remove_flag(s_pal_live, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    at(s_pal_live, 233, PAL_Y);
    s_pal_live_img = lv_image_create(s_pal_live);
    lv_obj_remove_flag(s_pal_live_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_pal_live, LV_OBJ_FLAG_HIDDEN);
    // the tick at the middle pal's top right: grey on the current pal, green when picked
    s_pal_check = box(s_pal_row, 64, 64, LV_RADIUS_CIRCLE, PAL_TICK_GREY);
    lv_obj_t *ok = label(s_pal_check, &lv_font_montserrat_28, 0xFFFFFF, LV_SYMBOL_OK);
    lv_obj_center(ok);
    lv_obj_set_style_transform_pivot_x(s_pal_check, 32, 0);
    lv_obj_set_style_transform_pivot_y(s_pal_check, 32, 0);
    at(s_pal_check, 233 + PAL_BIG / 2 - 40, PAL_Y - PAL_BIG / 2 + 40);
    for (int i = 0; i < PALS_MAX; i++) {
        s_pal_dot[i] = box(s_pals, 9, 9, LV_RADIUS_CIRCLE, 0x4A4642);
        lv_obj_add_flag(s_pal_dot[i], LV_OBJ_FLAG_HIDDEN);   // placed by open_pals for the card's count
    }
    // no Choose button: the middle pal is the button; the hint says so
    s_pal_hint = label(s_pals, &inter_semibold_20, A_MUTED, "Tap to pick");
    at(s_pal_hint, 233, PAL_HINT_Y);
    lv_obj_move_foreground(s_pal_title);   // the name always draws above the pictures
    // no bar at the bottom: a pull down closes it, and the pal took its room (owner 20 Dec 4:26 PM)
    lv_obj_add_event_cb(s_pals, pals_swipe_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_pals, pals_swipe_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_pals, pals_swipe_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_pals, pals_swipe_cb, LV_EVENT_PRESS_LOST, NULL);
}

static void open_pals(void)
{
    // read the card again; if the list changed, the old pictures belong to other pals
    static char before[PALS_MAX][24];
    int n_before = PALS_N;
    memcpy(before, PAL_DIR, sizeof(before));
    pals_scan();
    if (n_before != PALS_N || memcmp(before, PAL_DIR, sizeof(before)))
        for (int i = 0; i < PALS_MAX; i++) pal_free(i);
    s_pal_i = 0;
    for (int i = 0; i < PALS_N; i++)
        if (strcmp(sprites_pal(), PAL_DIR[i]) == 0) s_pal_i = i;
    s_pals_open = true;
    sprites_lend_stills(true);
    pals_show();
    pal_thumbs_request();   // after the big ones: a pal new on the card gets its small picture too
    go(s_pals, LV_SCR_LOAD_ANIM_NONE);
}

// leaving the picker gives all its pictures back (~825 KB of PSRAM): they were kept
// for good before, and the next big allocation (a backdrop, a screenshot, LVGL's
// own) could then fail
static void pals_closed(void)
{
    pal_live_stop();
    s_pals_up = false;
    if (!s_pals_open) return;
    s_pals_open = false;
    for (int k = 0; k < 3; k++) lv_image_set_src(s_pal_img[k], NULL);
    for (int i = 0; i < PALS_MAX; i++) pal_free(i);
    sprites_lend_stills(false);   // after the pictures are back
    ESP_LOGI("nav", "pals: closed, pictures freed (PSRAM free %u KB, largest %u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

// -------------------------------------------------------------- notetaker




// warm amber card look (avatar/nav/2-notetaker-amber-*.png)
#define N_BG     0xF4BE4A
#define N_INK    0x5B3A10
#define N_DISC   0xF29A2E
#define N_START  0x2FA84F   // green; Stop stays red
#define N_STOP   0xC8361F

static lv_obj_t *s_n_bar[5], *s_n_sec;


static void notes_tick(bool rec)
{
    uint32_t s = rec ? audio_session_ms() / 1000 : 0;
    lv_label_set_text_fmt(s_n_timer, "%02lu", (unsigned long)(s / 60));
    lv_label_set_text_fmt(s_n_sec, "%02lu", (unsigned long)(s % 60));
    lv_label_set_text(s_n_status_label, rec ? LV_SYMBOL_BULLET " REC" : "READY");
    lv_obj_set_style_text_font(s_n_status_label, rec ? &inter_bold_28 : &inter_semibold_22, 0);   // dot and REC bigger, heavier
    lv_obj_align(s_n_status_label, LV_ALIGN_TOP_LEFT, rec ? 96 : 104, rec ? 268 : 274);
    lv_obj_set_style_text_color(s_n_status_label, lv_color_hex(rec ? N_STOP : N_INK), 0);
    lv_obj_set_style_bg_color(s_n_btn, lv_color_hex(rec ? N_STOP : N_START), 0);
    lv_label_set_text(s_n_btn_label, rec ? "Stop" : "Start");
    // voice bars: 10 px dots when ready; up to ~110 px with the voice while
    // recording. Heights ease toward the target: quick rise, slow fall.
    static const uint8_t shape[5] = { 45, 80, 100, 70, 55 };
    static uint8_t wobble;
    static float cur[5];
    float db = rec ? audio_level_dbfs() : -90.0f;
    float level = (db + 60.0f) * 100.0f / 30.0f;   // speech here is about -45..-30 dBFS
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    wobble++;
    for (int i = 0; i < 5; i++) {
        float target = level * shape[(i + wobble / 3) % 5] / 100.0f;
        cur[i] += (target - cur[i]) * (target > cur[i] ? 0.6f : 0.18f);
        lv_obj_set_height(s_n_bar[i], 10 + (int32_t)cur[i]);
        at(s_n_bar[i], 124 + 18 * i, 178);
    }
    static int n;
    if (rec && ++n % 10 == 0)   // once a second while recording: is the voice reaching the bars?
        ESP_LOGI("nav", "bars: mic %d dBFS, middle bar %d px, shown %d",
                 (int)db, (int)lv_obj_get_height(s_n_bar[2]), (int)lv_obj_is_visible(s_n_bar[2]));
}

// ------------------------------------------------------------------- chat
//
// Looks like iMessage: black, no header, messages use the full height. Your
// bubbles sit on the right in blue, the pal's on the left in dark grey. Bubbles
// from one sender stack close together; the last of a run gets Apple's curved
// tail. One small grey timestamp opens each conversation. While the pal thinks,
// a grey bubble with three bouncing dots.
//
// One palette and one set of fonts for the whole chat, so a light theme and
// Inter can drop in later.
#define CHAT_C_BG       0x000000
#define CHAT_C_YOU      0x0A84FF   // iMessage blue (Puffs orange: 0xFF8A1F)
#define CHAT_C_YOU_INK  0xFFFFFF
#define CHAT_C_PAL      0xFDFDFD   // Puffs answers in white with black ink (owner, 10 Dec); not 0xFFFFFF, which the theme swaps on big objects
#define CHAT_C_PAL_INK  0x000000
#define CHAT_C_PAL_LIGHT 0xE8E8EA  // the same bubble in light mode
#define CHAT_C_TIME     0x8E8E93   // the empty-chat hint
#define CHAT_C_STAMP    0xFFFFFD   // a conversation's timestamp: white (owner, 19 Dec 7:53 AM); FD so the theme leaves it
#define CHAT_C_DOTS     0x8E8E93   // typing indicator dots
#define CHAT_C_GRABBER  0xFFFFFF   // the slim home bar, white at 34% (iOS redesign 05; was a #9A9A9A grabber)
#define CHAT_HOMEBAR_OPA 87
#define CHAT_C_SCROLL   0xFFFFFF

#define CHAT_FONT_BASE  inter_regular_26    // bubble text: Inter Regular 26, a step larger and not bold, like the laptop (owner, 11 Dec; was Medium 22)
#define CHAT_FONT_TIME  (&inter_semibold_20)   // grey notes in the chat
#define CHAT_FONT_STAMP (&inter_semibold_16)   // the conversation's timestamp: 16 px grey, so it stops competing (iOS redesign 05)
#define CHAT_FONT_HINT  (&s_chat_font)

// Layout (466 x 466 round glass). The column is 426 wide, x 20..446 (bubbles may clip on the round edge); the newest
// bubble's bottom edge sits at y = 388 (78 px up from the bottom).
#define CHAT_COL_X      40   // one fixed column, x 40..426 (owner, 10 Dec): bubbles move only up and down; near the top and bottom the round glass clips them
#define CHAT_MIC_ROOM   0    // no mic badge any more (the arc alone shows listening)
#define CHAT_COL_W      386
#define CHAT_LIST_W     466                              // full width: only the round glass clips your bubbles
#define CHAT_PAD_BOTTOM CHAT_PAD_BOTTOM_MIN              // above the grabber
#define CHAT_PAD_TOP    56                               // oldest message clears the top fade
#define CHAT_BUBBLE_MAX ((CHAT_COL_W - CHAT_MIC_ROOM) * 95 / 100)   // 351: long messages fit more per line, clear of the mic
#define CHAT_PAD_H      18                               // 2 px more each side, so long replies breathe (iOS redesign 03)
#define CHAT_PAD_V      11
#define CHAT_LINE_GAP   1                                // extra px between wrapped lines (iOS redesign 03; was 0)
#define CHAT_GAP_SAME   5                                // same sender, stacked
#define CHAT_GAP_GROUP  14                               // between senders
#define CHAT_GAP_TIME   18                               // above a timestamp
#define CHAT_GAP_AFTER_TIME 8
#define CHAT_GAP_CALL   32                               // above "Call ended" (owner, 21 Dec 11:31 AM: more space)
#define CHAT_TAIL_OUT   13                               // how far the tail tip sticks out
#define CHAT_TAIL_UP    24                               // where the tail leaves the bubble's side
#define CHAT_CONV_GAP_MS (30 * 60 * 1000)                // a pause this long starts a new conversation

enum { KIND_NONE, KIND_HINT, KIND_TIME, KIND_YOU, KIND_PAL, KIND_CARD, KIND_ACT, KIND_LINE, KIND_CALL };   // LINE: a small grey note under an answer; CALL: how a call ended, white

static lv_font_t s_chat_font;      // CHAT_FONT_BASE + fallback for curly quotes, ellipsis, degree
static int s_bubble_r;             // corner radius: half a one-line bubble
static lv_image_dsc_t s_tail_dsc[3];   // [0] yours (bottom-right), [1] the pal's (bottom-left), [2] the pal's in light mode
static int64_t s_last_msg_ms;      // uptime of the newest bubble, 0 = no conversation yet

// Apple's "swoosh" tail, drawn once into PSRAM as ARGB8888 with 4x4
// supersampling. In tail space (x outward from the bubble's side, y up from its
// bottom): the square under the bubble's rounded corner, plus a horn that
// leaves the side CHAT_TAIL_UP px up, curves concavely outward and ends in a
// point at the bottom, CHAT_TAIL_OUT px past the bubble.
static bool tail_inside(float x, float y, float r)
{
    if (y < 0 || y > r) return false;
    // squared-off corner: only the bit outside the bubble's own rounded corner
    // (the tail sits on top of the bubble, so painting the whole square hid the
    // bottom of the last letter, owner 9 Dec); 1 px of overlap so no seam shows
    if (x >= -r && x <= 0) return (x + r) * (x + r) + (y - r) * (y - r) > (r - 1.0f) * (r - 1.0f);
    const float out = CHAT_TAIL_OUT, ht = CHAT_TAIL_UP < r ? CHAT_TAIL_UP : r;
    if (x < 0 || x > out || y > ht) return false;
    // concave edge: outside a circle tangent to the side at (0, ht) through the tip (out, 0)
    float cx = (out * out + ht * ht) / (2 * out), cy = ht;
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) > cx * cx;
}

static void make_tail_r(lv_image_dsc_t *dsc, uint32_t rgb, bool left, int r);
static void make_tail(lv_image_dsc_t *dsc, uint32_t rgb, bool left) { make_tail_r(dsc, rgb, left, s_bubble_r); }
static void make_tail_r(lv_image_dsc_t *dsc, uint32_t rgb, bool left, int r)
{
    const int w = r + CHAT_TAIL_OUT, h = r;
    uint32_t *px = heap_caps_malloc((size_t)w * h * 4, MALLOC_CAP_SPIRAM);
    if (!px) return;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    float x = i + (sx + 0.5f) / 4 - r;      // image column -> tail x (bubble side at 0)
                    float y = h - (j + (sy + 0.5f) / 4);   // image row -> height above the bottom
                    hits += tail_inside(x, y, r);
                }
            int col = left ? w - 1 - i : i;
            px[j * w + col] = ((uint32_t)(hits * 255 / 16) << 24) | (rgb & 0xFFFFFF);
        }
    }
    *dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = w, .h = h, .stride = w * 4 },
        .data_size = (uint32_t)w * h * 4,
        .data = (const uint8_t *)px,
    };
}

// The same iMessage tail for any bubble (home, drafts): made once per colour,
// side and corner radius. Place it at the bubble's bottom corner, sticking
// NAV_TAIL_OUT px past its side (left: the pal's, right: yours).
const lv_image_dsc_t *nav_tail(uint32_t rgb, int radius, bool left)
{
    static struct { uint32_t rgb; int r; bool left; lv_image_dsc_t d; } cache[10];
    static int n;
    for (int i = 0; i < n; i++)
        if (cache[i].rgb == rgb && cache[i].r == radius && cache[i].left == left) return &cache[i].d;
    if (n == 10) return NULL;
    make_tail_r(&cache[n].d, rgb, left, radius);
    if (!cache[n].d.data) return NULL;
    cache[n].rgb = rgb; cache[n].r = radius; cache[n].left = left;
    return &cache[n++].d;
}

static int kind_of(lv_obj_t *o) { return o ? (int)(intptr_t)lv_obj_get_user_data(o) : KIND_NONE; }

// Spacing and tails follow who sent what: close stacks within a run, a wider
// gap between runs, and a tail only on the last bubble of a run.
static void regroup(void)
{
    uint32_t n = lv_obj_get_child_count(s_chat_list);
    int prev = KIND_NONE;
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
        int k = kind_of(row);
        int next = i + 1 < n ? kind_of(lv_obj_get_child(s_chat_list, i + 1)) : KIND_NONE;
        int gap = prev == KIND_NONE ? 0
                : k == KIND_CALL ? CHAT_GAP_CALL
                : k == KIND_TIME || k == KIND_LINE ? CHAT_GAP_TIME
                : prev == KIND_TIME || prev == KIND_LINE || prev == KIND_CALL ? CHAT_GAP_AFTER_TIME
                : k == KIND_CARD || prev == KIND_CARD ? 22   // clear space around the weather card (owner, 10 Dec)
                : k == KIND_ACT     ? 10   // the No / Yes pills, just under their message
                : prev == k         ? CHAT_GAP_SAME : CHAT_GAP_GROUP;
        if (lv_obj_get_style_margin_top(row, 0) != gap) lv_obj_set_style_margin_top(row, gap, 0);
        if (k == KIND_YOU || k == KIND_PAL) {
            lv_obj_t *tail = lv_obj_get_child(row, 1);
            if (tail) {
                if (next == k) lv_obj_add_flag(tail, LV_OBJ_FLAG_HIDDEN);
                else lv_obj_remove_flag(tail, LV_OBJ_FLAG_HIDDEN);
            }
        }
        prev = k;
    }
}

// Chat scrolls itself (LVGL momentum, a rubber band at the ends); the grabber
// strip at the bottom closes it. Each press logs how far it can scroll, so a
// "it won't scroll" report can be measured (owner, 9 Dec).
static void chat_press_cb(lv_event_t *e)
{
    (void)e;
    chat_touched();
    ESP_LOGI("nav", "chat press: can scroll %ld px up, %ld px down, %d exchanges",
             (long)lv_obj_get_scroll_top(s_chat_list), (long)lv_obj_get_scroll_bottom(s_chat_list), s_chat_count);
}
// the bottom-strip hunt (owner, 16 Dec 9:52: in chat "the bottom area ... isn't redrawing"): the
// colour LVGL sent for rows 420-465 just before the scroll-end repaint and just after it. Blue after
// the repaint: LVGL itself drew the bubble there; black or the bar while the glass shows blue: the
// panel never took the strip.
static void chat_after_repaint(lv_timer_t *t)
{
    (void)t;
    fbtrace_rgb_log("chat scroll end, after the repaint");
    extern void flushwatch_bottom_log(const char *why);
    flushwatch_bottom_log("chat scroll end");
}
static void chat_scroll_cb(lv_event_t *e)
{
    chat_touched();
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_BEGIN) ESP_LOGI("nav", "chat scrolling");
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_END) {
        // at most one pair a second: a scripted scroll ends every step, and two 600-character
        // lines a step held the LVGL task in the console (16 Dec profile: 69% in uart_tx_char)
        static uint32_t said;
        bool log = lv_tick_elaps(said) >= 1000;
        if (log) { said = lv_tick_get(); fbtrace_rgb_log("chat scroll end, before the repaint"); }
        lv_obj_invalidate(lv_screen_active());   // the bottom strip too
        if (log) {
            lv_timer_t *t = lv_timer_create(chat_after_repaint, 150, NULL);
            lv_timer_set_repeat_count(t, 1);
        }
    }
}

lv_obj_t *nav_chat_list(void) { return s_chat_list; }   // perf.c

static void chat_hint(void)
{
    lv_obj_t *empty = label(s_chat_list, CHAT_FONT_HINT, CHAT_C_TIME, "Hold the button\nto ask Claude.");
    if (!s_light) ui_backdrop_text_shadow(empty);   // text straight on the gradient (owner, 13 Dec)
    lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_user_data(empty, (void *)(intptr_t)KIND_HINT);
}

// Behind the chat: the pal, blurred and darkened, as one still picture
// (avatar_pal_blur), taken each time the chat opens. The pal is paused under
// it (HOLD_CHAT, then hidden), so nothing animates behind the bubbles. Dark
// mode only; with no pal on screen (or light mode) the sheet stays plain.
// The chat's backdrop: a gradient of the pal's own colours (ui_backdrop: opaque dithered
// bands, the shared library Music's look came from), computed once when the chat opens.
// (Until 13 Dec it was a blurred picture of the pal, 434 KB in PSRAM copied under every
// frame, about 10 ms of each, and 90-140 ms to blur at every open. Owner, 13 Dec: a
// gradient like Music's instead.) CHAT_BACK_PCT: Music's brightness (at 50% of the whole
// frame's average it was near black on the glass: owner, 13 Dec 10:11).
#define CHAT_BACK_PCT   65
// 150 KB, not Music's 300: a voice ask took the largest piece of PSRAM for the question first
// (in 64 KB pieces since 20 Dec: ptt_rec.h) and only then opened the chat; about 380 KB was free
// then, the bands need 141 KB, and at 300 the chat came up black on every spoken ask
// (owner, 13 Dec 1:26 PM). Still too short: a flat colour (chat_backdrop), never black.
#define CHAT_BACK_FLOOR (150 * 1024)   // PSRAM left free after the bands
static lv_obj_t *s_chat_bg;
static ui_backdrop_t s_chat_bd;
// Never plain black in the dark theme (owner, 13 Dec 1:26 PM, beta build: "the chat background
// is black"). The colours come from the pal's picture at the moment the chat opens, and that
// can fail: the pal's picture is hidden or not there (chat opened from a panel, by voice, by an
// alert), or its frame is all dark. Then the colours of the last good open are used, and before
// any, a default. And when PSRAM is too short for the bands (the gradient needs about 141 KB
// with 300 KB left free), the sheet is filled with the gradient's middle colour instead.
#define CHAT_BACK_DEF_TL 0x3A2F55
#define CHAT_BACK_DEF_TR 0x55324C
#define CHAT_BACK_DEF_B  0x242E4C
static uint32_t s_chat_col[3] = { CHAT_BACK_DEF_TL, CHAT_BACK_DEF_TR, CHAT_BACK_DEF_B };
static bool s_chat_col_pal;   // s_chat_col came from a pal's picture
static bool s_chat_flat;      // the sheet is filled with a flat colour of ours
#define CHAT_COL_NEAR 4      // of 255 per channel: half a step of RGB565 red/blue, under what the dither shows
static bool col_near(uint32_t a, uint32_t b)
{
    for (int sh = 0; sh <= 16; sh += 8) {
        int d = (int)((a >> sh) & 0xFF) - (int)((b >> sh) & 0xFF);
        if (d > CHAT_COL_NEAR || d < -CHAT_COL_NEAR) return false;
    }
    return true;
}
static void chat_backdrop(bool opening)
{
    if (!s_chat_bg) return;
    // (UI v2 had Messages on plain black, as its first mock-up; owner 19 Dec 3:34-3:36 PM: not black, the
    // pal's 4-colour gradient, as in Classic)
    bool ok = false, flat = false;
    if (opening && !s_light) {
        uint32_t tl, tr, bot;
        bool fresh = avatar_pal_colours(&tl, &tr, &bot, CHAT_BACK_PCT);
        // the pal's colours wobble a little frame to frame: within CHAT_COL_NEAR of the last open's, those
        // are kept, so the bands already drawn are used as they are (ui_backdrop_set, remembered)
        if (fresh && !(s_chat_col_pal && col_near(tl, s_chat_col[0]) && col_near(tr, s_chat_col[1]) && col_near(bot, s_chat_col[2]))) {
            s_chat_col[0] = tl; s_chat_col[1] = tr; s_chat_col[2] = bot; s_chat_col_pal = true;
        }
        ok = ui_backdrop_set(&s_chat_bd, s_chat_col[0], s_chat_col[1], s_chat_col[2], CHAT_BACK_FLOOR);
        flat = !ok;
        ESP_LOGI("nav", "chat backdrop: colours %s, %s", fresh ? "from the pal now" : s_chat_col_pal ? "from the last open (no pal picture now)" : "default (no pal picture yet)",
                 ok ? "gradient" : "flat colour (PSRAM too short for the bands)");
    }
    if (ok) {
        lv_obj_remove_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_TRANSP, 0);   // the bands cover it all: no black fill under them
    } else {
        if (flat)   // should not happen: the bands are taken at boot and kept (below)
            ESP_LOGW("nav", "chat: flat colour, no gradient (PSRAM free %u KB, largest %u KB; needs about %u KB)",
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                     (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024),
                     (unsigned)((ui_backdrop_bytes(466) + CHAT_BACK_FLOOR) / 1024));
        lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN);
        if (flat) lv_obj_set_style_bg_color(s_chat_sheet, lv_color_hex(music_mix3(s_chat_col[0], s_chat_col[1], s_chat_col[2])), 0);
        else if (s_chat_flat) lv_obj_set_style_bg_color(s_chat_sheet, lv_color_hex(s_light ? 0xFFFFFF : CHAT_C_BG), 0);   // as it was
        s_chat_flat = flat;
        lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_COVER, 0);
        // The bands (138 KB of PSRAM) are kept while the chat is closed: given back, they could not
        // be had again once a voice ask held the largest piece of PSRAM (60 s of sound, 1.9 MB
        // asked, all but 64 KB of the largest piece taken), and the chat came up black (13 Dec).
    }
}

// (No soft fades at the top and bottom edge any more: owner, 13 Dec, "get rid of soft fades".
// They were see-through strips mixed over the scrolling bubbles in every frame, about 3 ms.)
static lv_obj_t *s_chat_homebar;
static void chat_fades_theme(void)
{
    if (s_chat_homebar) lv_obj_set_style_bg_color(s_chat_homebar, lv_color_hex(s_light ? 0x000000 : CHAT_C_GRABBER), 0);
}

static void build_chat(void)
{
    // bubble text: the built-in font, falling back to Puffs' bold 22 for the
    // few glyphs it lacks (curly quotes, ellipsis, degree sign)
    s_chat_font = CHAT_FONT_BASE;
    s_chat_font.fallback = &lv_font_montserrat_22;   // symbols Inter lacks
    s_bubble_r = (lv_font_get_line_height(&s_chat_font) + 2 * CHAT_PAD_V + 1) / 2;
    make_tail(&s_tail_dsc[0], CHAT_C_YOU, false);
    make_tail(&s_tail_dsc[1], CHAT_C_PAL, true);
    make_tail(&s_tail_dsc[2], CHAT_C_PAL_LIGHT, true);   // light mode

    // a black full-screen sheet on home that slides down from the top
    s_chat_sheet = box(s_home, 466, 466, 0, CHAT_C_BG);
    lv_obj_center(s_chat_sheet);
    lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *chat = s_chat_sheet;
    s_chat_bg = ui_backdrop_create(&s_chat_bd, chat, 466);   // first child: under everything (hidden till it has colours)
    // taken now, at boot, while PSRAM is plentiful, and never given back (chat_backdrop)
    if (!ui_backdrop_set(&s_chat_bd, s_chat_col[0], s_chat_col[1], s_chat_col[2], 0)) ESP_LOGW("nav", "chat: no room for the gradient bands at boot");
    lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_GESTURE_BUBBLE);

    // a scrolling column from the very top down to y = CHAT_LIST_H, above the
    // grabber. Rows are the 426 px column (x 20..446); the newest bubble's
    // bottom edge sits at y = 388.
    s_chat_list = lv_obj_create(chat);
    lv_obj_remove_style_all(s_chat_list);
    lv_obj_set_size(s_chat_list, CHAT_LIST_W, CHAT_LIST_H);
    lv_obj_set_pos(s_chat_list, 0, 0);
    lv_obj_set_style_pad_left(s_chat_list, 0, 0);   // rows are the column's width, centred (CHAT_COL_X..); the weather card spans it all
    // + room on the right for the mic badge (right edge, just under where the arc would end)
    lv_obj_set_style_pad_right(s_chat_list, 0, 0);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_chat_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);   // rows from the top; scroll_newest pads a short chat down to the bottom
    lv_obj_set_style_pad_row(s_chat_list, 0, 0);   // gaps are per row (regroup)
    lv_obj_set_style_pad_top(s_chat_list, CHAT_PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(s_chat_list, CHAT_PAD_BOTTOM, 0);
    // dragging anywhere but the grabber scrolls the history (with momentum)
    // iOS feel: momentum that coasts a long way, and a rubber band at the ends
    lv_obj_add_flag(s_chat_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    ui_scroll_rubber(s_chat_list);   // the shared rubber band past the ends (owner, 16 Dec 9:08 PM)
    lv_obj_remove_flag(s_chat_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(s_chat_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_chat_list, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_style_width(s_chat_list, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(s_chat_list, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(s_chat_list, lv_color_hex(CHAT_C_SCROLL), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(s_chat_list, 71, LV_PART_SCROLLBAR);    // ~28%
    lv_obj_set_style_pad_top(s_chat_list, 110, LV_PART_SCROLLBAR);  // track y 110..320
    lv_obj_set_style_pad_bottom(s_chat_list, CHAT_LIST_H - 320, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(s_chat_list, 48, LV_PART_SCROLLBAR);   // scrollbar stays at x ~ 416
    lv_obj_add_event_cb(s_chat_list, chat_scroll_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s_chat_list, chat_scroll_cb, LV_EVENT_SCROLL_BEGIN, NULL);
    lv_obj_add_event_cb(s_chat_list, chat_scroll_cb, LV_EVENT_SCROLL_END, NULL);
    lv_obj_add_event_cb(s_chat_list, chat_press_cb, LV_EVENT_PRESSED, NULL);
    ui_glide_watch(s_chat_list, glide_rest);
    ui_cache_list(s_chat_list);   // a settled bubble is drawn once and its picture moved (ui_cache.c)

    // no home bar or swipe-up zone at the bottom: a pull down takes Messages home, as every app (pull_down_tick,
    // owner 20 Dec 12:35 PM). s_chat_homebar stays NULL (chat_fades_theme checks it).
    chat_fades_theme();

    chat_hint();
    voicechat_chat_attach(chat);   // Voice chat (beta): its mic and small pal go on this sheet
}

// A transparent row the width of the column, so each bubble can hug its side.
static lv_obj_t *chat_row(int kind)
{
    lv_obj_t *row = lv_obj_create(s_chat_list);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the tail pokes out past the column
    lv_obj_set_size(row, kind == KIND_CARD ? CHAT_LIST_W : CHAT_COL_W - CHAT_MIC_ROOM, LV_SIZE_CONTENT);
    lv_obj_set_user_data(row, (void *)(intptr_t)kind);
    return row;
}

// One small centred timestamp opens each conversation ("Today 9:41 PM").
static void maybe_timestamp(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    bool fresh = s_last_msg_ms == 0 || now - s_last_msg_ms > CHAT_CONV_GAP_MS;
    s_last_msg_ms = now;
    uint32_t n = lv_obj_get_child_count(s_chat_list);
    if (!fresh || (n && kind_of(lv_obj_get_child(s_chat_list, n - 1)) == KIND_TIME)) return;
    char t[24] = "Today";
    time_t wall = time(NULL);
    if (wall > 1735689600) {   // after 2025: the clock has been set
        struct tm tm;
        localtime_r(&wall, &tm);
        int h = tm.tm_hour % 12;
        snprintf(t, sizeof(t), "Today %d:%02d %s", h ? h : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
    }
    lv_obj_t *row = chat_row(KIND_TIME);
    lv_obj_t *l = label(row, CHAT_FONT_STAMP, s_light ? 0x8E8E93 : CHAT_C_STAMP, t);
    if (!s_light) ui_backdrop_text_shadow(l);   // text straight on the gradient (owner, 13 Dec)
    lv_obj_set_width(l, LV_PCT(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

// A bubble at the bottom of the chat; returns its label. Yours: right, blue.
// The pal's: left, dark grey. Each has its tail, shown when it ends a run.
static lv_obj_t *bubble(const char *text, bool you)
{
    lv_obj_t *row = chat_row(you ? KIND_YOU : KIND_PAL);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, you ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_t *b = box(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, s_bubble_r, you ? CHAT_C_YOU : CHAT_C_PAL);
    lv_obj_set_style_max_width(b, CHAT_BUBBLE_MAX, 0);
    lv_obj_set_style_pad_hor(b, CHAT_PAD_H, 0);
    lv_obj_set_style_pad_ver(b, CHAT_PAD_V, 0);
    lv_obj_t *l = label(b, &s_chat_font, you ? CHAT_C_YOU_INK : CHAT_C_PAL_INK, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_line_space(l, CHAT_LINE_GAP, 0);
    lv_obj_set_width(l, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(l, CHAT_BUBBLE_MAX - 2 * CHAT_PAD_H, 0);

    lv_image_dsc_t *td = &s_tail_dsc[you ? 0 : s_light ? 2 : 1];
    if (td->data) {
        lv_obj_t *tail = lv_image_create(row);
        lv_obj_remove_flag(tail, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(tail, LV_OBJ_FLAG_FLOATING);   // outside the row's flex
        lv_image_set_src(tail, td);
        if (you) lv_obj_align(tail, LV_ALIGN_BOTTOM_RIGHT, CHAT_TAIL_OUT, 0);
        else lv_obj_align(tail, LV_ALIGN_BOTTOM_LEFT, -CHAT_TAIL_OUT, 0);   // flush with the bubble's side (an inset left a dark curl, 10 Dec)
        lv_obj_move_to_index(tail, 0);   // behind the bubble: it never covers the text
    }
    s_last_msg_ms = esp_timer_get_time() / 1000;
    if (s_light) theme_apply(row);
    regroup();
    return l;
}

static void row_delete(lv_obj_t *lbl)
{
    if (lbl) lv_obj_delete(lv_obj_get_parent(lv_obj_get_parent(lbl)));   // label -> bubble -> row
}

// Apple's typing indicator: three grey dots in the pal's bubble, bouncing one
// after another, until the first words of the answer replace them.
static void dot_exec(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static lv_obj_t *typing_dots_c(lv_obj_t *bub, uint32_t color, bool inset);
static lv_obj_t *typing_dots(lv_obj_t *bub) { return typing_dots_c(bub, CHAT_C_DOTS, true); }
static lv_obj_t *typing_dots_c(lv_obj_t *bub, uint32_t color, bool inset)
{
    const int d = 11, gap = 7;   // the mockup's typing bubble (iOS redesign 05)
    lv_obj_t *c = lv_obj_create(bub);
    lv_obj_remove_style_all(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(c, 3 * d + 2 * gap, lv_font_get_line_height(&s_chat_font));
    if (inset) lv_obj_set_style_margin_left(c, 5, 0);   // 5 px in from the round edge (owner)
    for (int i = 0; i < 3; i++) {
        lv_obj_t *dot = box(c, d, d, LV_RADIUS_CIRCLE, color);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, i * (d + gap), 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, dot);
        lv_anim_set_exec_cb(&a, dot_exec);
        lv_anim_set_values(&a, 0, -5);
        lv_anim_set_duration(&a, 300);
        lv_anim_set_reverse_duration(&a, 300);
        lv_anim_set_repeat_delay(&a, 600);
        lv_anim_set_delay(&a, i * 150);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }
    return c;
}

// One ask in the chat: your bubble appears as soon as you start talking and
// fills in with rough captions; when the Mac has the real transcript the
// pal's bubble appears and types itself out a few words at a time, in step
// with the voice (each spoken sentence arrives with how long it plays).
static lv_obj_t *s_you;                  // your bubble's label during an ask
static lv_obj_t *s_you_dots;             // your blue typing bubble's dots, until your words arrive (owner, 9 Dec)
static int words_in(const char *t)
{
    int n = 0;
    for (const char *c = t; c && *c; c++) if (*c != ' ' && (c[1] == ' ' || c[1] == 0)) n++;
    return n;
}
static void you_set(const char *text)    // your words replace the dots
{
    if (!s_you) return;
    bool first = s_you_dots != NULL;
    if (s_you_dots) { lv_obj_delete(s_you_dots); s_you_dots = NULL; }
    lv_obj_remove_flag(s_you, LV_OBJ_FLAG_HIDDEN);
    int was = first ? 0 : words_in(lv_label_get_text(s_you));
    if (first && voicechat_on()) voicechat_words_in(s_you);   // Voice chat (beta): the words fade in over the voice message
    if (!strcmp(lv_label_get_text(s_you), text)) return;
    lv_label_set_text(s_you, text);
    if (words_in(text) > was) ui_micro_text_tick(true);   // your words as they fill in (owner, 18 Dec 10:43 AM)
}
static void you_typing(void)             // your bubble as the blue typing bubble: white dots
{
    s_you = bubble("", true);
    lv_obj_add_flag(s_you, LV_OBJ_FLAG_HIDDEN);
    if (voicechat_on() && (s_you_dots = voicechat_wave_bubble(lv_obj_get_parent(s_you)))) return;   // Voice chat (beta): the voice message
    s_you_dots = typing_dots_c(lv_obj_get_parent(s_you), 0xFFFFFF, false);
}
static lv_obj_t *s_live;                 // label of the newest reply (may still be typing)
static lv_obj_t *s_live_dots;            // the typing indicator in s_live's bubble, until words arrive
static enum { TURN_NONE, TURN_LISTENING, TURN_REPLYING } s_turn;
static char s_live_text[640];
static size_t s_live_len, s_live_shown;
static float s_live_rate, s_live_carry;  // characters per nav_tick (100 ms)

// --------------------------------------------------------- chat history
//
// Each finished exchange is appended to the card, so the chat survives a
// restart: "T <unix time>", "Y <your words>", "C <the answer>", one per line
// (newlines inside a message stored as \n). On the first open after boot the
// newest CHAT_MAX exchanges are put back. The file is cut back to its newest
// part when it passes 64 KB.
#define CHAT_FILE  STORAGE_ROOT "/puffs/chat.txt"
#define CHAT_KEEP  (64 * 1024)
#define CHAT_TAIL  (12 * 1024)

static void chat_put_line(FILE *f, char kind, const char *text)
{
    fputc(kind, f);
    fputc(' ', f);
    for (const char *c = text; *c; c++) {
        if (*c == '\n') fputs("\\n", f);
        else if (*c == '\\') fputs("\\\\", f);
        else if (*c != '\r') fputc(*c, f);
    }
    fputc('\n', f);
}

static bool s_card_preview;   // (defined below)
static void notes_flush(void);
static char *s_card_json;   // this answer's weather card, saved with it ("W <json>")

static void chat_save(const char *you, const char *claude)
{
    if (!storage_ready() || !you || !claude || !*claude || test_no_history()) return;
    FILE *f = fopen(CHAT_FILE, "a");
    if (!f) return;
    fprintf(f, "T %lld\n", (long long)time(NULL));
    chat_put_line(f, 'Y', you);
    chat_put_line(f, 'C', claude);
    if (s_card_json) chat_put_line(f, 'W', s_card_json);   // after a reboot it comes back as the card
    fclose(f);
    free(s_card_json);
    s_card_json = NULL;
}

static void chat_unescape(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '\\' && r[1]) { r++; *w++ = *r == 'n' ? '\n' : *r; }
        else *w++ = *r;
    }
    *w = 0;
}

static void stamp_text(time_t t, char *out, size_t n)
{
    if (t < 1735689600) { snprintf(out, n, "Earlier"); return; }
    struct tm tm, today;
    time_t now = time(NULL);
    localtime_r(&t, &tm);
    localtime_r(&now, &today);
    int h = tm.tm_hour % 12;
    char hm[24];
    snprintf(hm, sizeof(hm), "%d:%02d %s", h ? h : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
    int days = (int)((now - t) / 86400);
    static const char *wd[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    if (tm.tm_yday == today.tm_yday && tm.tm_year == today.tm_year) snprintf(out, n, "Today %s", hm);
    else if (days < 2 && (today.tm_yday - tm.tm_yday == 1 || (today.tm_yday == 0 && days < 2))) snprintf(out, n, "Yesterday %s", hm);
    else if (days < 7) snprintf(out, n, "%s %s", wd[tm.tm_wday], hm);
    else snprintf(out, n, "%d/%d/%02d %s", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100, hm);
}

static void chat_restore_once(void)
{
    static bool done;
    if (done || !s_chat_list || !storage_ready()) return;
    done = true;
    if (test_no_history()) return;
    if (s_chat_count) return;   // a conversation already started this boot
    FILE *f = fopen(CHAT_FILE, "r");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long from = size > CHAT_TAIL ? size - CHAT_TAIL : 0;
    char *buf = heap_caps_malloc(CHAT_TAIL + 1, MALLOC_CAP_SPIRAM);
    if (!buf) { fclose(f); return; }
    fseek(f, from, SEEK_SET);
    size_t n = fread(buf, 1, CHAT_TAIL, f);
    fclose(f);
    buf[n] = 0;
    if (size > CHAT_KEEP) {   // keep the file small: rewrite just the tail
        char *start = strstr(buf, "\nT ");
        FILE *w = start ? fopen(CHAT_FILE ".new", "w") : NULL;
        if (w) {
            fputs(start + 1, w);
            fclose(w);
            remove(CHAT_FILE ".old");
            rename(CHAT_FILE, CHAT_FILE ".old");
            if (rename(CHAT_FILE ".new", CHAT_FILE) == 0) remove(CHAT_FILE ".old");
        }
    }
    // find the exchanges: line starts of each "T "
    char *ex[64];
    int nex = 0;
    for (char *p = buf; p && *p; ) {
        if (p[0] == 'T' && p[1] == ' ' && (p == buf || p[-1] == '\n')) { if (nex < 64) ex[nex++] = p; else { memmove(ex, ex + 1, sizeof(ex[0]) * 63); ex[63] = p; } }
        p = strchr(p, '\n');
        if (p) p++;
    }
    if (from && nex) { memmove(ex, ex + 1, sizeof(ex[0]) * (nex - 1)); nex--; }   // the first may be cut
    int first = nex > CHAT_MAX ? nex - CHAT_MAX : 0;
    time_t last = 0;
    int restored = 0;
    for (int i = first; i < nex; i++) {
        char *end = i + 1 < nex ? ex[i + 1] : buf + n;
        end[-1] = 0;   // cut at the newline before the next exchange
        char *you = NULL, *claude = NULL, *card = NULL;
        time_t t = (time_t)strtoll(ex[i] + 2, NULL, 10);
        for (char *line = ex[i]; line && line < end; ) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            if (line[0] == 'Y' && line[1] == ' ') you = line + 2;
            if (line[0] == 'C' && line[1] == ' ') claude = line + 2;
            if (line[0] == 'W' && line[1] == ' ') card = line + 2;
            line = nl ? nl + 1 : NULL;
        }
        if (!you || !claude) continue;
        chat_unescape(you);
        chat_unescape(claude);
        if (restored == 0) lv_obj_clean(s_chat_list);   // the "hold the button" hint
        if (!last || t - last > CHAT_CONV_GAP_MS / 1000) {
            char st[48];
            stamp_text(t, st, sizeof(st));
            lv_obj_t *row = chat_row(KIND_TIME);
            lv_obj_t *l = label(row, CHAT_FONT_STAMP, s_light ? 0x8E8E93 : CHAT_C_STAMP, st);
            if (!s_light) ui_backdrop_text_shadow(l);   // text straight on the gradient (owner, 13 Dec)
            lv_obj_set_width(l, LV_PCT(100));
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        }
        last = t;
        bubble(you, true);
        lv_obj_t *crow = NULL;
        if (card) {   // a weather answer: the card again, as it was shown
            chat_unescape(card);
            crow = chat_row(KIND_CARD);
            if (!(music_card_json(card) ? music_card_create(crow, card) : weather_card_create(crow, card))) { lv_obj_delete(crow); crow = NULL; }
        }
        if (!crow) bubble(claude, false);
        restored++;
    }
    heap_caps_free(buf);
    s_chat_count = restored;
    s_last_msg_ms = 0;   // the next question opens with a fresh timestamp
    if (restored) {
        ESP_LOGI("nav", "chat: %d exchanges back from the card", restored);
        regroup();
        scroll_newest();
    }
}

static void make_room(void)
{
    chat_restore_once();
    if (s_chat_count == 0) {   // drop the "hold the button" hint (and any stray timestamp)
        lv_obj_clean(s_chat_list);
        s_last_msg_ms = 0;
    }
    while (s_chat_count >= CHAT_MAX) {   // keep the newest CHAT_MAX exchanges
        // the oldest exchange: your bubble and the reply under it. A timestamp
        // at the top stays unless the next exchange opens a conversation of its own.
        uint32_t at = kind_of(lv_obj_get_child(s_chat_list, 0)) == KIND_TIME ? 1 : 0;
        lv_obj_t *c;
        if ((c = lv_obj_get_child(s_chat_list, at)) && kind_of(c) == KIND_YOU) lv_obj_delete(c);
        while ((c = lv_obj_get_child(s_chat_list, at)) && (kind_of(c) == KIND_PAL || kind_of(c) == KIND_CARD || kind_of(c) == KIND_ACT || kind_of(c) == KIND_LINE || kind_of(c) == KIND_CALL)) lv_obj_delete(c);
        if (at && kind_of(lv_obj_get_child(s_chat_list, 1)) != KIND_YOU) lv_obj_delete(lv_obj_get_child(s_chat_list, 0));
        s_chat_count--;
    }
}

static void follow(void)
{
    // follow along unless scrolled back (rows still gliding up aren't)
    if (lv_obj_get_scroll_bottom(s_chat_list) - ui_glide_off(s_chat_list) < 80) scroll_newest();
}

static int s_live_sents;   // sentences of the reply on screen so far (a text tick for each new one)
static void live_show(void)
{
    if (!s_live_shown) return;   // still the bouncing dots
    bool first = false;
    if (s_live_dots) {
        lv_obj_delete(s_live_dots);
        s_live_dots = NULL;
        lv_obj_remove_flag(s_live, LV_OBJ_FLAG_HIDDEN);
        first = true;
    }
    char buf[sizeof(s_live_text)];
    memcpy(buf, s_live_text, s_live_shown);
    buf[s_live_shown] = 0;
    // a light tap as each block of text appears (owner, 17 Dec 5:51 PM): the reply, then each new sentence
    int sents = 0;
    for (size_t i = 0; i < s_live_shown; i++)
        if ((buf[i] == '.' || buf[i] == '!' || buf[i] == '?') && (buf[i + 1] == ' ' || buf[i + 1] == 0)) sents++;
    if (first || sents > s_live_sents) ui_micro_text_tick(true);
    s_live_sents = sents;
    lv_label_set_text(s_live, buf);
    s_last_msg_ms = esp_timer_get_time() / 1000;
    follow();
}

static void live_flush(void)
{
    if (s_live && s_live_shown < s_live_len) {
        s_live_shown = s_live_len;
        live_show();
    }
}

// The reply has arrived: if the chat is shut (asked from home), it slides
// down on the spring, opening at the newest message.
// Messages pops in (owner, 9 Dec: "pops in and bounces", more native than a
// slide): from 85 % on a springy, underdamped scale, pivot at the centre.
// The swipe-down sheet still slides when you open it by hand.
static float s_pop;
static void pop_apply(void *obj, int32_t v)
{
    // A scaled sheet renders through a full-screen layer (measured 231 ms a
    // step), so the pop is a short rise from below that overshoots and settles:
    // a plain move, ~12 ms a step.
    (void)obj;
    s_anim_steps++;
    lv_obj_set_style_translate_y(s_chat_sheet, v, 0);
}
static void pop_done(void *obj)
{
    (void)obj;
    lv_obj_set_style_translate_y(s_chat_sheet, 0, 0);
    sprites_hold(HOLD_SHEET, false);
    anim_clock_log("chat pop");
}
static void reply_arrived(void)
{
    chat_touched();
    if (s_v[SHEET_CHAT] >= 1.0f || s_drag == DRAG_CHAT || s_panel) return;
    scroll_newest();
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_CHAT, 1.0f);   // in place at once, then dropped and bounced
    lv_obj_set_style_translate_y(s_chat_sheet, 90, 0);   // rises from below, as it opens (20 Dec)
    sprites_hold(HOLD_SHEET, true);
    anim_clock_start();
    gp_spring(&s_pop, pop_apply, pop_done, 90, 0, 0, 0.38f, 0.55f);
}

// your words while you speak them: 60 %, as the mock-up. By part, not as a see-through group: that draws through a layer
static void live_look(lv_obj_t *l, lv_opa_t opa)
{
    lv_obj_t *b = lv_obj_get_parent(l), *row = lv_obj_get_parent(b);
    lv_obj_set_style_bg_opa(b, opa, 0);
    lv_obj_set_style_text_opa(l, opa, 0);
    for (uint32_t i = 0; i < lv_obj_get_child_count(row); i++)
        if (lv_obj_get_child(row, i) != b) lv_obj_set_style_image_opa(lv_obj_get_child(row, i), opa, 0);   // its tail
}
static void live_solid(void)
{
    if (s_faint && lv_obj_is_valid(s_faint)) live_look(s_faint, LV_OPA_COVER);
    s_faint = NULL;
}

static void start_reply(void)
{
    live_solid();         // an answer: what you said is a message
    nav_chat_mid_end();   // you've stopped talking
    s_live = bubble("", false);
    lv_obj_add_flag(s_live, LV_OBJ_FLAG_HIDDEN);
    s_live_dots = typing_dots(lv_obj_get_parent(s_live));
    s_live_sents = 0;
    s_live_len = s_live_shown = 0;
    s_live_text[0] = 0;
    s_turn = TURN_REPLYING;
    follow();
}

// Recordings waiting their turn (take_queue.h): their voice bubbles are in the chat already, oldest first
static struct { lv_obj_t *you, *dots; } s_waiting[TAKE_MAX];
static int s_waiting_n;
static bool s_waiting_next;
static bool queue_adopt(void)   // the oldest waiting bubble is this turn's; false: there's none
{
    if (!s_waiting_next) return false;
    s_waiting_next = false;
    if (!s_waiting_n) return false;
    s_you = s_waiting[0].you;
    s_you_dots = s_waiting[0].dots;
    memmove(s_waiting, s_waiting + 1, sizeof(s_waiting[0]) * --s_waiting_n);
    if (!lv_obj_is_valid(s_you)) return false;   // the chat was cleared meanwhile
    lv_obj_move_to_index(lv_obj_get_parent(lv_obj_get_parent(s_you)), -1);   // under whatever the last answer added...
    for (int i = 0; i < s_waiting_n; i++)                                    // ...and the later ones under it
        if (lv_obj_is_valid(s_waiting[i].you)) lv_obj_move_to_index(lv_obj_get_parent(lv_obj_get_parent(s_waiting[i].you)), -1);
    regroup();
    return true;
}
void nav_chat_queue_next(void) { s_waiting_next = true; }
void nav_chat_queue_add(void)
{
    bsp_display_lock(-1);
    chat_touched();
    if (s_waiting_n < TAKE_MAX) {
        lv_obj_t *you = s_you, *dots = s_you_dots;   // the turn being answered keeps its own
        you_typing();
        s_waiting[s_waiting_n].you = s_you;
        s_waiting[s_waiting_n++].dots = s_you_dots;
        s_you = you;
        s_you_dots = dots;
        regroup();
        scroll_newest();
    }
    bsp_display_unlock();
}
static bool chat_card_mid(const char *id);
static char s_fold_stay[24];         // the video's card stays in view as the mic opens (nav_chat_fold_in)
static int64_t s_fold_stay_at;
// Messages has slid to its place: right at the end, if a bubble grew meanwhile. Not under a finger
static void glide_rest(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return;
    follow();
}
void nav_chat_listen(void)
{
    bsp_display_lock(-1);
    chat_touched();
    live_flush();
    make_room();
    bool stay = *s_fold_stay && esp_timer_get_time() - s_fold_stay_at < 5000000;   // Tell Puffs: the video stays, just above the waveform
    if (!stay) nav_chat_mid_end();
    if (!stay) maybe_timestamp();   // (nothing but the waveform under the video)
    if (!queue_adopt()) you_typing();
    s_live = NULL;
    s_live_dots = NULL;
    s_turn = TURN_LISTENING;
    s_chat_count++;
    if (!stay || !chat_card_mid(s_fold_stay)) scroll_newest_ms(0);   // (the strip comes up now: nothing glides under it)
    s_fold_stay[0] = 0;
    bsp_display_unlock();
}

void nav_chat_partial(const char *text)
{
    if (voicechat_on()) return;   // Voice chat (beta): the voice message stays until the Mac's words (nav_chat_heard)
    bsp_display_lock(-1);
    if (s_turn == TURN_LISTENING && text && *text) {
        you_set(text);
        follow();
    } else ESP_LOGI("nav", "live caption not shown (turn %d)", (int)s_turn);
    bsp_display_unlock();
}

void nav_chat_heard(const char *you)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) nav_chat_listen();
    if (s_turn == TURN_LISTENING) start_reply();
    // the Mac's transcript replaces the rough caption (the dots still below it)
    if (s_turn == TURN_REPLYING && s_you && you && *you) you_set(you);
    follow();
    bsp_display_unlock();
}

void nav_chat_released(void)
{
    bsp_display_lock(-1);
    chat_touched();
    if (s_turn == TURN_LISTENING) start_reply();   // the typing dots under your words
    bsp_display_unlock();
}

// ---- Watching alerts in the chat (owner, 11 Dec 6:18: one chat for everything)
typedef struct { char id[24], word[24]; lv_obj_t *row; } chat_pill_t;
static char s_tap_id[24], s_tap_word[24];
static volatile bool s_tap_new;
static void chat_pill_free_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }
static void chat_pill_cb(lv_event_t *e)
{
    chat_pill_t *p = lv_event_get_user_data(e);
    if (!p || s_tap_new) return;
    // the pills go grey and stop taking taps: the answer is in (Ask only opens the
    // mic, so the answer buttons stay)
    uint32_t n = strcmp(p->word, "Ask") && strcmp(p->word, "Tell Puffs") ? lv_obj_get_child_count(p->row) : 0;
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *b = lv_obj_get_child(p->row, i);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(b, b == lv_event_get_target(e) ? LV_OPA_70 : LV_OPA_20, 0);
    }
    strlcpy(s_tap_id, p->id, sizeof(s_tap_id));
    strlcpy(s_tap_word, p->word, sizeof(s_tap_word));
    s_tap_new = true;
    ui_micro_answer_play(lv_event_get_target(e));   // the tick / X / envelope / clock (17 Dec, 1 2 E G)
    if (!strcmp(p->word, "Done")) {   // a to-do's Done: its bubble just above gets ticked off (9)
        lv_obj_t *list = lv_obj_get_parent(p->row);
        int32_t at = lv_obj_get_index(p->row);
        lv_obj_t *above = at > 0 ? lv_obj_get_child(list, at - 1) : NULL;
        for (uint32_t i = 0; above && i < lv_obj_get_child_count(above); i++) {
            lv_obj_t *c = lv_obj_get_child(above, i);   // the bubble (beside its tail image)
            lv_obj_t *l = lv_obj_get_child_count(c) ? lv_obj_get_child(c, 0) : NULL;
            if (l && lv_obj_check_type(l, &lv_label_class)) { ui_micro_todo_done(l); break; }
        }
    }
    ESP_LOGI("nav", "chat pill tapped: %s on %s", p->word, p->id);
    app_post(EV_CHAT_TAP, 0);
}
// The shared button (iOS redesign 09, owner approved 12 Dec): one pill, 60 px tall, 150 px wide
// (170 alone), fully rounded, white Inter SemiBold 22; red every no, green every yes
#define PILL_H     60
#define PILL_W     150
#define PILL_W_ONE 170
static void chat_pill(lv_obj_t *row, const char *id, const char *word, uint32_t color)
{
    lv_obj_t *b = box(row, LV_SIZE_CONTENT, PILL_H, PILL_H / 2, color);
    lv_obj_set_style_min_width(b, PILL_W, 0);
    lv_obj_set_style_pad_hor(b, 22, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    ui_press_own_haptic(b);   // its one Click comes from ui_micro_answer_play (through haptic_tap_ok), not the tap hook
    lv_obj_t *l = label(b, &inter_semibold_22, 0xFFFFFF, word);
    lv_obj_center(l);
    // every red and green answer animates on its tap (17 Dec, 1 2 E G); Ask (grey) only clicks
    if (color == 0x30D158 || color == 0xFF453A) ui_micro_answer_attach(b, color == 0x30D158, l, word);
    chat_pill_t *p = calloc(1, sizeof(*p));
    if (!p) return;
    strlcpy(p->id, id, sizeof(p->id));
    strlcpy(p->word, word, sizeof(p->word));
    p->row = row;
    lv_obj_add_event_cb(b, chat_pill_cb, LV_EVENT_CLICKED, p);
    lv_obj_add_event_cb(b, chat_pill_free_cb, LV_EVENT_DELETE, p);
}
bool nav_chat_alert(const char *id, const char *text, const char *no, const char *yes)
{
    return nav_chat_alert3(id, text, no, yes, NULL);
}
// an alert opened from the stack: its two answers and a grey "Ask" that opens the mic
// about it (owner, 11 Dec 8:13)
static lv_obj_t *s_alert_top;   // an alert opened from the stack: its first line goes at the top
bool nav_chat_alert3(const char *id, const char *text, const char *no, const char *yes, const char *ask)
{
    lv_obj_t *top = NULL;
    s_alert_top = NULL;
    if (!id || !text || (!*text && !(no && *no) && !(yes && *yes))) return false;
    bsp_display_lock(-1);
    if (s_turn != TURN_NONE || (s_live && s_live_shown < s_live_len)) { bsp_display_unlock(); return false; }
    chat_touched();
    live_flush();
    if (*text) {   // empty: only the pills, under the reply already there (a watch's plan)
        make_room();
        maybe_timestamp();
        s_chat_count++;   // an exchange of its own: the oldest go first (make_room)
        bubble(text, false);
        top = lv_obj_get_child(s_chat_list, -1);   // the bubble's row
    }
    if ((no && *no) || (yes && *yes)) {
        lv_obj_t *row = chat_row(KIND_ACT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 12, 0);
        if (no && *no) chat_pill(row, id, no, 0xFF453A);    // every no is red,
        if (yes && *yes) chat_pill(row, id, yes, 0x30D158); // every yes green (owner, 9 Dec)
        if (!(ask && *ask)) {   // one or two answers (a watch's Cancel / Watch it): centred under the chat
            lv_obj_set_width(row, CHAT_COL_W);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            if (lv_obj_get_child_count(row) == 1) lv_obj_set_style_min_width(lv_obj_get_child(row, 0), PILL_W_ONE, 0);
        }
        if (ask && *ask) {
            chat_pill(row, id, ask, 0x3A3A3C);   // Ask: grey
            s_alert_top = top;
            // three in a row: tighter pills, and a long word ("Stop watching") wraps to a second line
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
            lv_obj_set_style_pad_row(row, 10, 0);
            lv_obj_set_style_pad_column(row, 8, 0);
            for (uint32_t k = 0; k < lv_obj_get_child_count(row); k++) {
                lv_obj_set_style_min_width(lv_obj_get_child(row, k), 90, 0);
                lv_obj_set_style_pad_hor(lv_obj_get_child(row, k), 18, 0);
                lv_obj_set_height(lv_obj_get_child(row, k), 56);          // the alert's answers keep their look
                lv_obj_set_style_radius(lv_obj_get_child(row, k), 28, 0);
            }
        }
    }
    regroup();
    scroll_newest();
    if (s_alert_top) {   // a long alert starts at its first line, not its last (owner, 11 Dec 9:36)
        lv_area_t a, L;
        lv_obj_update_layout(s_chat_list);
        lv_obj_get_coords(s_alert_top, &a);
        lv_obj_get_coords(s_chat_list, &L);
        if (a.y1 - L.y1 < CHAT_PAD_TOP_MIN) lv_obj_scroll_by(s_chat_list, 0, -((a.y1 - L.y1) - CHAT_PAD_TOP_MIN), LV_ANIM_OFF);
        s_alert_top = NULL;
    }
    bsp_display_unlock();
    ESP_LOGI("nav", "alert %s in the chat (%d chars)", id, (int)strlen(text));
    return true;
}
// A camera alert in Messages (owner OK'd camera-surfaces.png, 18 Dec 8:30 AM): a card with the
// pink camera, the clip playing (twice, then it holds; a tap or the replay badge plays it again), what
// happened and where, and one grey Tell Puffs under it ("that was me").
#define CAMCARD_PAD  14
// The picture: the Mac's one sharp still at its exact size (owner, 18 Dec 5:21 PM "Sharp still +
// Live on tap", camera-still-live.png): no clip, no bar, never stretched
#define CAMCARD_PX     CAM_STILL_PX
#define CAMCARD_CLIP_H CAMCARD_PX
// Every camera alert is in Messages from the moment it arrives (owner, 18 Dec 5:15 PM; 6:19 PM
// "Preloading must happen"): opening the takeover or the alert jumps to its card, its picture
// already decoded here (the newest card) or on the SD card (older ones, decoded again on open).
// One card holds pixels at a time (CAM_STILL_PX squared, ~242 KB of PSRAM).
#define CAMCARDS 8
static struct { char id[24]; lv_obj_t *clip, *im, *sub, *title; uint16_t *px; lv_image_dsc_t dsc; } s_camcards[CAMCARDS];
static int s_camcard_n;
static void camcard_drop_px(int k)   // display lock held
{
    if (!s_camcards[k].px) return;
    camplay_stop(s_camcards[k].im);   // its clip points at these pixels
    if (s_camcards[k].im) lv_image_set_src(s_camcards[k].im, NULL);
    lv_image_cache_drop(&s_camcards[k].dsc);
    heap_caps_free(s_camcards[k].px);
    s_camcards[k].px = NULL;
}
// The newest card's still is decoded only while Messages is out (memory audit 19 Dec: a 242 KB copy was
// kept for good after the first camera alert). Asked for as Messages starts to open, or as the drawer's
// Chat tile is pressed, so it is there before the slide ends; given back when Messages hides.
static char s_camcard_newest[24];
static int64_t s_camcard_ask_us;   // when its pixels were asked for (0: not waiting)
static void camcards_prefetch(void)   // display lock held
{
    int k = -1;
    for (int j = 0; j < CAMCARDS; j++) if (s_camcards[j].clip && !strcmp(s_camcards[j].id, s_camcard_newest)) k = j;
    if (k < 0 || s_camcards[k].px || s_camcard_ask_us) return;
    s_camcard_ask_us = esp_timer_get_time();
    watch_camera_prefetch(s_camcard_newest);
}
static void camcards_release(void)   // display lock held: Messages hid
{
    for (int k = 0; k < CAMCARDS; k++) camcard_drop_px(k);
    s_camcard_ask_us = 0;
}
static void camcard_free_cb(lv_event_t *e)
{
    lv_obj_t *clip = lv_event_get_current_target(e);
    for (int k = 0; k < CAMCARDS; k++)
        if (s_camcards[k].clip == clip) {
            s_camcards[k].im = NULL;   // going with the card: nothing to clear on it
            camcard_drop_px(k);
            s_camcards[k].clip = s_camcards[k].sub = s_camcards[k].title = NULL;
            s_camcards[k].id[0] = 0;
        }
    free(lv_event_get_user_data(e));
}
static int camcard_find(const char *id)
{
    for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].clip && id && !strcmp(s_camcards[k].id, id)) return k;
    return -1;
}
// One camera player, stills everywhere else (owner, 19 Dec 8:37 AM): Messages' card is a still
// with a play mark; a tap opens the full-screen player (cam_alert.c), where the clip plays
static void camcard_tap_cb(lv_event_t *e)
{
    lv_obj_t *clip = lv_event_get_current_target(e);
    for (int k = 0; k < CAMCARDS; k++)
        if (s_camcards[k].clip == clip) {
            watch_open_camera(s_camcards[k].id, s_camcards[k].title ? lv_label_get_text(s_camcards[k].title) : "",
                              s_camcards[k].sub ? lv_label_get_text(s_camcards[k].sub) : "");
            return;
        }
}
bool nav_chat_camera_has(const char *id) { return camcard_find(id) >= 0; }
bool nav_chat_camera_has_px(const char *id) { int k = camcard_find(id); return k >= 0 && s_camcards[k].px; }
// The camera player covers everything (cam_alert.c player mode): the card's still copy (~242 KB) goes;
// opening the alert in Messages decodes it again from the SD card (watch.c, J_CAMSTILL). Display lock held.
void nav_chat_camera_drop_px(void) { camcards_release(); }   // the same as Messages hiding (nav.c camcards_release)

// The worker's decoded still (and the second line, once Claude's is in) for a card: px is taken
void nav_chat_camera_set(const char *id, uint16_t *px, const char *sub)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k < 0) { bsp_display_unlock(); if (px) heap_caps_free(px); return; }
    if (px && lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN) && s_camcard_ask_us == 0 && !nav_chat_open()) {
        heap_caps_free(px);   // Messages closed before it came: not kept (it comes again at the next open)
        px = NULL;
    }
    if (px) {
        for (int j = 0; j < CAMCARDS; j++) if (j != k) camcard_drop_px(j);   // one card's pixels at a time
        camcard_drop_px(k);
        s_camcards[k].px = px;
        if (s_camcard_ask_us) {   // how long the picture took, and whether Messages was already showing
            use_log("camera card: still in %d ms after the ask, %s", (int)((esp_timer_get_time() - s_camcard_ask_us) / 1000),
                    camcard_ready_word(s_v[SHEET_CHAT], lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN)));
            s_camcard_ask_us = 0;
        }
        s_camcards[k].dsc = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                        .w = CAM_STILL_PX, .h = CAM_STILL_PX, .stride = CAM_STILL_PX * 2 },
            .data_size = CAM_STILL_PX * CAM_STILL_PX * 2, .data = (const uint8_t *)px };
        lv_image_set_src(s_camcards[k].im, &s_camcards[k].dsc);
    }
    if (sub && *sub && s_camcards[k].sub) lv_label_set_text(s_camcards[k].sub, sub);
    bsp_display_unlock();
}

// Opening the alert: its card, already in Messages, comes into view resting above the grabber
// (owner, 19 Dec 8:32 AM: it was pinned to the top with the bottom half empty)
bool nav_chat_camera_focus(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k < 0) { bsp_display_unlock(); return false; }
    lv_obj_t *row = lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip));
    chat_pads_bottom();
    chat_show_row(row);
    bsp_display_unlock();
    ESP_LOGI("nav", "camera alert %s: its card in view%s", id, s_camcards[k].px ? "" : " (picture from the SD card)");
    return true;
}
// Tell Puffs on a video: while you talk its message rests just above the waveform, as far from it as two bubbles are
// from each other (owner 20 Dec 7:34 PM; its bottom was at mid-screen since 6:57 PM), and below that is only the
// waveform. So it's the last thing in the chat, its words wait out of sight (mid_show), and the end of the chat is held
// up there by the bottom pad (chat_pads_bottom puts that back).
#define VIDEO_REST_Y (VC_CAP_TOP - CHAT_GAP_GROUP)
static char s_mid_id[24];
// You're talking about this video: its Tell Puffs button has done its job and goes for good (owner, 20 Dec 7:16 PM:
// "if I come from a tell puffs button click, I should not see the tell puffs message in messages"). The still still
// opens the player, which has its own.
void nav_chat_camera_told(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k >= 0) {
        lv_obj_t *row = lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip));
        lv_obj_t *act = lv_obj_get_child(s_chat_list, lv_obj_get_index(row) + 1);
        if (act && kind_of(act) == KIND_ACT) { lv_obj_delete(act); regroup(); }
    }
    bsp_display_unlock();
}
static void mid_show(int k, bool words)
{
    lv_obj_t *o[] = { s_camcards[k].title, s_camcards[k].sub };
    for (int i = 0; i < 2; i++) {
        if (!o[i]) continue;
        if (words) lv_obj_remove_flag(o[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(o[i], LV_OBJ_FLAG_HIDDEN);
    }
}
void nav_chat_mid_end(void)
{
    bsp_display_lock(-1);
    int k = *s_mid_id ? camcard_find(s_mid_id) : -1;
    s_mid_id[0] = 0;
    if (k >= 0) {
        mid_show(k, true);
        chat_pads_bottom();
    }
    bsp_display_unlock();
}
static bool chat_card_mid(const char *id)   // display lock held
{
    int k = camcard_find(id);
    if (k < 0) return false;
    ui_glide_lift(s_chat_list);
    if (*s_mid_id && strcmp(s_mid_id, id)) nav_chat_mid_end();   // another video's
    lv_obj_t *card = lv_obj_get_parent(s_camcards[k].clip), *row = lv_obj_get_parent(card);
    if (strcmp(s_mid_id, id)) {
        nav_chat_camera_told(id);
        lv_obj_move_to_index(row, -1);   // an older video: what you talk about now is the newest
        regroup();
        snprintf(s_mid_id, sizeof(s_mid_id), "%s", id);
        mid_show(k, false);
    }
    int want = lv_obj_get_height(s_chat_list) - VIDEO_REST_Y;   // (0 in a call: the list ends there)
    if (lv_obj_get_style_pad_bottom(s_chat_list, 0) != want) lv_obj_set_style_pad_bottom(s_chat_list, want, 0);
    lv_obj_update_layout(s_chat_list);
    lv_area_t a, L;
    lv_obj_get_coords(card, &a);
    lv_obj_get_coords(s_chat_list, &L);
    lv_obj_scroll_by(s_chat_list, 0, -((a.y2 + 1 - L.y1) - VIDEO_REST_Y), LV_ANIM_OFF);
    return true;
}
bool nav_chat_camera(const char *id, const char *title, const char *sub, const char *when, bool focus)
{
    if (!id || !*id || !title) return false;
    bsp_display_lock(-1);
    if (s_turn != TURN_NONE || (s_live && s_live_shown < s_live_len)) { bsp_display_unlock(); return false; }
    chat_touched();
    live_flush();
    make_room();
    maybe_timestamp();
    s_chat_count++;
    lv_obj_t *row = chat_row(KIND_CARD);
    const int w = CAMCARD_PX + 2 * CAMCARD_PAD;
    lv_obj_t *c = box(row, w, LV_SIZE_CONTENT, 28, 0x2C2C2E);
    lv_obj_set_x(c, (CHAT_LIST_W - w) / 2);
    lv_obj_set_style_pad_all(c, CAMCARD_PAD, 0);
    lv_obj_set_style_pad_bottom(c, 16, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 6, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);

    lv_obj_t *top = box(c, CAMCARD_PX, 26, 0, 0);   // the camera, "Cameras", the time
    lv_obj_set_style_bg_opa(top, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_hor(top, 12, 0);   // in from the round edge (camera-messages-400.png)
    lv_obj_t *ic = watch_camera_icon(top);
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *src = label(top, &inter_semibold_20, 0xFFFFFF, "Cameras");
    lv_obj_align(src, LV_ALIGN_LEFT_MID, 22 + 8, 0);
    if (when && *when) lv_obj_align(label(top, &inter_semibold_16, 0xA0A0A5, when), LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_t *clip = box(c, CAMCARD_PX, CAMCARD_CLIP_H, 0, 0x111111);   // dark until the first frame lands
    lv_obj_set_style_margin_top(clip, 4, 0);
    lv_obj_t *im = lv_image_create(clip);
    lv_obj_center(im);
    lv_obj_add_flag(im, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    char *cid = strdup(id);
    if (cid) lv_obj_add_event_cb(clip, camcard_free_cb, LV_EVENT_DELETE, cid);
    lv_obj_add_flag(clip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);   // tap the still: the player
    lv_obj_add_event_cb(clip, camcard_tap_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *mark = box(clip, 56, 56, 28, 0x000000);   // the play mark, centred on the still
    lv_obj_set_style_bg_opa(mark, 150, 0);
    lv_obj_center(mark);
    lv_obj_remove_flag(mark, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *tri = label(mark, &lv_font_montserrat_22, 0xFFFFFF, LV_SYMBOL_PLAY);
    lv_obj_align(tri, LV_ALIGN_CENTER, 2, 0);

    lv_obj_t *t = label(c, &inter_semibold_22, 0xFFFFFF, title);
    lv_obj_set_width(t, CAMCARD_PX);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_margin_top(t, 4, 0);
    lv_obj_t *d = label(c, &inter_regular_22, 0xB4B4B9, sub ? sub : "");   // the place, then Claude's line once in
    lv_obj_set_width(d, CAMCARD_PX);
    lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);

    lv_obj_t *act = chat_row(KIND_ACT);   // Tell Puffs, centred under the card
    lv_obj_set_width(act, CHAT_COL_W);
    lv_obj_set_flex_flow(act, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(act, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    chat_pill(act, id, "Tell Puffs", 0x3A3A3C);
    lv_obj_set_style_min_width(lv_obj_get_child(act, 0), PILL_W_ONE, 0);

    if (cid) {   // remembered by id: opening the alert jumps here; the worker brings its picture
        int k = s_camcard_n++ % CAMCARDS;
        if (s_camcards[k].clip) camcard_drop_px(k);   // a ninth card: the oldest's slot (its card stays, dark)
        snprintf(s_camcards[k].id, sizeof(s_camcards[k].id), "%s", id);
        snprintf(s_camcard_newest, sizeof(s_camcard_newest), "%s", id);   // its pixels come as Messages opens
        s_camcards[k].clip = clip;
        s_camcards[k].im = im;
        s_camcards[k].sub = d;
        s_camcards[k].title = t;
    }
    regroup();
    // arriving while you read Messages: the view stays where you are (it's below, the newest)
    if (focus || !sheet_open(SHEET_CHAT)) scroll_newest();
    bsp_display_unlock();
    ESP_LOGI("nav", "camera alert %s in the chat%s", id, focus ? "" : " (ahead of time)");
    return true;
}

void nav_chat_watch_pills_gone(void)
{
    bsp_display_lock(-1);
    for (int i = s_chat_list ? (int)lv_obj_get_child_count(s_chat_list) - 1 : -1; i >= 0; i--) {
        lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
        if (kind_of(row) != KIND_ACT) continue;
        lv_obj_t *b = lv_obj_get_child(row, -1);    // Watch it is the last of the two
        bool its = false;
        for (uint32_t k = 0; b && k < lv_obj_get_child_count(b); k++) {
            lv_obj_t *l = lv_obj_get_child(b, k);
            its |= lv_obj_check_type(l, &lv_label_class) && !strcmp(lv_label_get_text(l), "Watch it");
        }
        // tapped already: greyed, it stays as the record of your answer
        if (its && lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE)) { lv_obj_delete(row); regroup(); break; }
    }
    bsp_display_unlock();
}

void nav_chat_tap_inject(const char *id, const char *word)
{
    if (!id || !word || s_tap_new) return;
    strlcpy(s_tap_id, id, sizeof(s_tap_id));
    strlcpy(s_tap_word, word, sizeof(s_tap_word));
    s_tap_new = true;
    ESP_LOGI("nav", "chat pill tapped: %s on %s (Tell Puffs)", word, id);
    app_post(EV_CHAT_TAP, 0);
}

bool nav_chat_take_tap(char *id, size_t idn, char *word, size_t wn)
{
    if (!s_tap_new) return false;
    strlcpy(id, s_tap_id, idn);
    strlcpy(word, s_tap_word, wn);
    s_tap_new = false;
    return true;
}

void nav_chat_show(void)
{
    bsp_display_lock(-1);
    reply_arrived();
    bsp_display_unlock();
}

bool nav_chat_open(void) { return s_v[SHEET_CHAT] > 0; }
// Voice chat (beta, voicechat.c): Messages in place at once, under its record screen as you send
void nav_chat_open_now(void)
{
    bsp_display_lock(-1);
    chat_touched();
    if (s_v[SHEET_CHAT] < 1.0f && s_drag != DRAG_CHAT && !s_panel) {
        scroll_newest();
        stop_settle(SHEET_CHAT);
        apply_sheet(SHEET_CHAT, 1.0f);
    }
    bsp_display_unlock();
}
#define SETTINGS_WARM_FULL_KB 450   // RGB565 466x466 is 424 KB
static bool s_pushing;   // Messages coming in from the right (nav_chat_push)
// Tell Puffs on a full-screen video (cam_alert.c, owner 20 Dec 6:19 PM): Messages rises on the sheets' spring while the
// caller moves the video's frame into its card, step(v) with the same v. Everything is laid out before the first step:
// the card made if it isn't there, its picture (still: taken) in, resting where it will be. An app open under the
// player goes first (from Cameras, Messages never opened at all). done() at the end; the pictures match, so no swap shows.
static void (*s_fold_step)(float v, const uint16_t *still, bool drawn);
static void (*s_fold_done)(void);
static bool s_fold_rise;             // Messages comes up too (it wasn't open already)
static int s_fold_prep, s_fold_laid; // ms to the first step: all of it, and before Messages' picture
// Messages moves as one picture of itself on black, made just before the first step (owner 20 Dec 6:42 PM: "a little
// janky": every step drew its live rows, up to 47 ms, and home beside them, under the video's repainted frame). The
// real sheet waits below the screen until it lands. No room for the picture: the live sheet moves, as before.
// 6:55 PM: 22 fps. Each frame the video was scaled into PSRAM, read back out of it, and drawn over the sheet's picture.
// Now both are written once, together, straight into LVGL's draw buffer (cam_fold_row), and nothing else is drawn.
static lv_obj_t *s_fold_back;
static lv_draw_buf_t *s_fold_shot;
static int s_fold_top, s_fold_vx, s_fold_vy, s_fold_side, s_fold_tx, s_fold_ty;   // the sheet's top; the video now; where it lands
static void fold_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    if (!s_fold_shot || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    if (!lv_area_intersect(&c, &layer->_clip_area, &s_fold_back->coords)) return;
    while (layer->draw_task_head) {   // what's under it, drawn first (as ui_backdrop.c)
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    int k = camcard_find(s_fold_stay);   // (looked up each time: a new alert's card can take the pixels)
    const uint16_t *still = k >= 0 ? s_camcards[k].px : NULL;
    int ext = ((int)s_fold_shot->header.w - 466) / 2;   // what the sheet draws past its edges
    for (int y = c.y1; y <= c.y2; y++) {
        uint16_t *d = (uint16_t *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride) + (c.x1 - layer->buf_area.x1);
        const uint16_t *sheet = y < s_fold_top ? NULL
            : (const uint16_t *)(s_fold_shot->data + (size_t)(y - s_fold_top + ext) * s_fold_shot->header.stride) + ext;
        cam_fold_row(d, c.x1, c.x2, y, sheet, still, s_fold_vx, s_fold_vy, s_fold_side);
    }
}
static void fold_cover_cb(lv_event_t *e)   // opaque: nothing under it is drawn
{
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res != LV_COVER_RES_MASKED && s_fold_shot && lv_area_is_in(lv_event_get_cover_area(e), &s_fold_back->coords, 0))
        info->res = LV_COVER_RES_COVER;
}
static void fold_shot_drop(void)     // display lock held
{
    if (s_fold_back) lv_obj_delete(s_fold_back);
    s_fold_back = NULL;
    if (!s_fold_shot) return;
    lv_draw_buf_destroy(s_fold_shot);
    s_fold_shot = NULL;
}
static void fold_shot_place(int32_t px)
{
    s_fold_top = s_fold_rise ? 466 - px : 0;
    if (s_fold_top < 0) s_fold_top = 0;
    s_fold_side = cam_fold_at(px / SHEET_D, s_fold_tx, s_fold_ty, &s_fold_vx, &s_fold_vy);
    lv_obj_invalidate(s_fold_back);
}
static void fold_shot_take(void)
{
    fold_shot_drop();
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < SETTINGS_WARM_FULL_KB * 1024) return;
    s_fold_shot = lv_snapshot_take(s_chat_sheet, LV_COLOR_FORMAT_RGB565);
    if (!s_fold_shot) return;
    if (s_fold_shot->header.w < 466 || s_fold_shot->header.h < s_fold_shot->header.w) { fold_shot_drop(); return; }
    s_fold_back = lv_obj_create(lv_obj_get_parent(s_chat_sheet));
    lv_obj_remove_style_all(s_fold_back);
    lv_obj_set_size(s_fold_back, 466, 466);
    lv_obj_remove_flag(s_fold_back, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_fold_back, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
    lv_obj_add_event_cb(s_fold_back, fold_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_fold_back, fold_cover_cb, LV_EVENT_COVER_CHECK, NULL);
    lv_obj_update_layout(s_fold_back);
    fold_shot_place(0);
}
static void fold_apply(void *o, int32_t px)
{
    (void)o;
    s_anim_steps++;
    if (s_fold_shot) { fold_shot_place(px); if (s_fold_rise) s_v[SHEET_CHAT] = px / SHEET_D; }
    else if (s_fold_rise) apply_sheet(SHEET_CHAT, px / SHEET_D);
    int k = camcard_find(s_fold_stay);
    s_fold_step(px / SHEET_D, k >= 0 ? s_camcards[k].px : NULL, s_fold_shot != NULL);
}
static void fold_end(void *o)
{
    (void)o;
    int ms = (int)((esp_timer_get_time() - s_sm_t0) / 1000);
    if (ms > 0) use_log("tell puffs fold: %.1f fps (%d frames in %d ms, max %d ms, Messages %s, %s; ready in %d ms, %d before its picture)", s_sm_frames * 1000.0f / ms,
                        s_sm_frames, ms, s_sm_max, s_fold_rise ? "rising" : "already open", s_fold_shot ? "one picture" : "live", s_fold_prep, s_fold_laid);
    sheet_meas_end(SHEET_CHAT);
    sprites_hold(HOLD_SHEET, false);
    s_fold_done();
}
void nav_chat_open_over(void)   // Messages in place at once, whatever app is open
{
    bsp_display_lock(-1);
    fold_shot_drop();
    panel_close_now();
    stop_settle(SHEET_TRAY);
    apply_sheet(SHEET_TRAY, 0);
    s_drag = DRAG_NONE;
    nav_chat_open_now();
    bsp_display_unlock();
}
void nav_chat_fold_landed(void)   // display lock held: the player is gone; the pal stays covered under Messages
{
    if (s_v[SHEET_CHAT] > 0) apply_sheet(SHEET_CHAT, 1.0f);
    fold_shot_drop();   // the real sheet is where its picture was
    sprites_hold(HOLD_SHEET, false);
}
bool nav_chat_fold_moving(void) { return gp_spring_running(&s_v[SHEET_CHAT]); }   // display lock held
bool nav_chat_fold_in(const char *id, const char *title, const char *sub, uint16_t *still, int *cx, int *cy,
                      void (*step)(float v, const uint16_t *still, bool drawn), void (*done)(void))   // display lock held
{
    int64_t t0 = esp_timer_get_time();
    stop_settle(SHEET_CHAT);
    gp_spring_stop(&s_pop);
    if (s_turn != TURN_NONE || s_pushing) { heap_caps_free(still); return false; }
    s_fold_rise = s_v[SHEET_CHAT] < 1.0f;
    if (camcard_find(id) < 0) nav_chat_camera(id, title, sub, "", true);   // an older video: its card, made now
    int k = camcard_find(id);
    if (k < 0) { heap_caps_free(still); return false; }
    panel_close_now();
    stop_settle(SHEET_TRAY);
    apply_sheet(SHEET_TRAY, 0);
    s_drag = DRAG_NONE;
    chat_touched();
    s_camcard_ask_us = esp_timer_get_time();   // its picture is here: none read from the card meanwhile
    if (s_fold_rise) apply_sheet(SHEET_CHAT, 0.002f);   // shown, still below the screen: its first-time work now, not mid-move
    s_camcard_ask_us = 0;
    nav_chat_camera_set(id, still, NULL);
    chat_card_mid(id);
    lv_area_t a;
    lv_obj_update_layout(s_chat_sheet);
    lv_obj_get_coords(s_camcards[k].clip, &a);
    *cx = (a.x1 + a.x2 + 1) / 2;
    *cy = (a.y1 + a.y2 + 1) / 2 - lv_obj_get_style_translate_y(s_chat_sheet, 0);   // where it will rest, the sheet up
    snprintf(s_fold_stay, sizeof(s_fold_stay), "%s", id);
    s_fold_stay_at = esp_timer_get_time();
    s_fold_step = step;
    s_fold_done = done;
    s_fold_tx = *cx; s_fold_ty = *cy;
    s_fold_laid = (int)((esp_timer_get_time() - t0) / 1000);
    fold_shot_take();
    s_fold_prep = (int)((esp_timer_get_time() - t0) / 1000);
    sheet_meas_begin(SHEET_CHAT);
    sheet_meas_release(SHEET_CHAT);
    sprites_hold(HOLD_SHEET, true);
    anim_clock_start();
    fold_apply(NULL, 1);
    gp_spring(&s_v[SHEET_CHAT], fold_apply, fold_end, 1, SHEET_D, 0, DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);
    return true;
}
// as the voice message folds in: in place at once. Gliding under it redrew Messages every frame (the fold: 26 -> 15 fps, 20 Dec 7:33 PM)
void nav_chat_newest(void) { bsp_display_lock(-1); scroll_newest_ms(0); bsp_display_unlock(); }

// Messages is all the way in, the drop-and-bounce done and no finger on it: only then do alerts
// and pills get built into it (owner, 17 Dec 4:07 PM: an alert opened, stalled halfway down for a
// second, then carried on: its bubble and three pills were built mid-bounce)
bool nav_chat_settled(void)
{
    return s_v[SHEET_CHAT] >= 0.999f && s_drag != DRAG_CHAT && !gp_spring_running(&s_v[SHEET_CHAT]) &&
           !gp_spring_running(&s_pop) && !s_pushing;
}

// An alert opened from the alerts list or stack (owner, 17 Dec 4:09 PM): an iOS push, the 250 ms
// ease-out slide the Haptics pages and its back to the drawer use. Messages comes in from the right
// and the alerts move off to the left with it, edge to edge (they're on the top layer, over Messages,
// so they can't stay behind it at -30 %); under(x) moves them, done() closes them once it's in.
static void (*s_push_under)(int32_t x);
static void (*s_push_done)(void);
static void push_exec(void *o, int32_t v)
{
    (void)o;
    s_anim_steps++;
    lv_obj_set_style_translate_x(s_chat_sheet, 466 - v, 0);
    if (s_push_under) s_push_under(-v);
}
static void push_end(lv_anim_t *a)
{
    (void)a;
    lv_obj_set_style_translate_x(s_chat_sheet, 0, 0);
    s_pushing = false;
    if (s_push_done) s_push_done();
    s_push_under = NULL;
    s_push_done = NULL;
    anim_clock_log("alert push");
}
bool nav_chat_push(void (*under)(int32_t x), void (*done)(void))
{
    bsp_display_lock(-1);
    chat_touched();
    bool ok = s_v[SHEET_CHAT] <= 0 && s_drag == DRAG_NONE && !s_panel && !s_pushing;
    if (ok) {
        scroll_newest();
        stop_settle(SHEET_CHAT);
        apply_sheet(SHEET_CHAT, 1.0f);
        sprites_hold(HOLD_SHEET, true);
        s_pushing = true;
        s_push_under = under;
        s_push_done = done;
        push_exec(NULL, 0);
        anim_clock_start();
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, &s_pushing);
        lv_anim_set_exec_cb(&a, push_exec);
        lv_anim_set_values(&a, 0, 466);
        lv_anim_set_duration(&a, 250);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_completed_cb(&a, push_end);
        lv_anim_start(&a);
    }
    bsp_display_unlock();
    return ok;
}

// For the guide's screenshots (POST /api/show): open a screen the way a tap would,
// with no sound and no listening. Returns false for an unknown name.
// Scroll test (POST /api/show "chatscroll"): scrolls the open chat up and down
// for 4 s, as a finger would, and logs frames drawn and render time. It is how
// the choppy chat scrolling was measured (owner, 10 Dec).
static int64_t s_st_t0, s_st_render, s_st_start;
static int s_st_frames, s_st_steps, s_st_max;
static lv_timer_t *s_st_timer;
static lv_obj_t *s_st_hidden[160];
static int s_st_nhidden, s_st_variant;
static bool s_st_opaque;   // the sheet was made opaque for this run: put back after
static void st_hide(lv_obj_t *o)
{
    if (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) && s_st_nhidden < 160) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        s_st_hidden[s_st_nhidden++] = o;
    }
}
static int64_t s_st_wait, s_st_wait0, s_st_flush_t, s_st_flush0;
static int s_st_flushes;
static void st_render_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_FLUSH_WAIT_START: s_st_wait0 = now; return;
    case LV_EVENT_FLUSH_WAIT_FINISH: if (s_st_wait0) s_st_wait += now - s_st_wait0; s_st_wait0 = 0; return;
    case LV_EVENT_FLUSH_START: s_st_flush0 = now; s_st_flushes++; return;
    case LV_EVENT_FLUSH_FINISH: if (s_st_flush0) s_st_flush_t += now - s_st_flush0; s_st_flush0 = 0; return;
    default: break;
    }
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_st_start = now; return; }
    if (!s_st_start) return;
    int ms = (int)((now - s_st_start) / 1000);
    s_st_render += now - s_st_start;
    s_st_start = 0;
    s_st_frames++;
    if (ms > s_st_max) s_st_max = ms;
}
static void st_tick(lv_timer_t *t)
{
    int64_t now = esp_timer_get_time();
    if (now - s_st_t0 > 4000000 || !s_chat_list) {
        lv_display_t *d = lv_display_get_default();
        lv_display_remove_event_cb_with_user_data(d, st_render_cb, NULL);
        for (int i = 0; i < s_st_nhidden; i++) lv_obj_remove_flag(s_st_hidden[i], LV_OBJ_FLAG_HIDDEN);
        if (s_st_opaque && !lv_obj_has_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN)) lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_TRANSP, 0);
        s_st_opaque = false;
        s_st_nhidden = 0;
        ESP_LOGI("nav", "chatscroll %d: %d frames in 4 s (%.1f fps), render avg %d ms, max %d ms, %d steps; "
                 "per frame %.1f flushes, %.1f ms waiting for the panel, %.1f ms in flush calls",
                 s_st_variant, s_st_frames, s_st_frames / 4.0f, s_st_frames ? (int)(s_st_render / 1000 / s_st_frames) : 0, s_st_max, s_st_steps,
                 s_st_frames ? (float)s_st_flushes / s_st_frames : 0, s_st_frames ? s_st_wait / 1000.0f / s_st_frames : 0,
                 s_st_frames ? s_st_flush_t / 1000.0f / s_st_frames : 0);
        perf_note("{\"k\":\"chatscroll\",\"variant\":%d,\"frames\":%d,\"fps\":%.1f,\"ravg\":%.1f,\"rmax\":%d,\"steps\":%d,"
                  "\"flushes\":%.1f,\"wait\":%.1f,\"flush\":%.1f,\"rows\":%d,\"scroll_px\":%d}",
                  s_st_variant, s_st_frames, s_st_frames / 4.0f, s_st_frames ? s_st_render / 1000.0f / s_st_frames : 0, s_st_max, s_st_steps,
                  s_st_frames ? (float)s_st_flushes / s_st_frames : 0, s_st_frames ? s_st_wait / 1000.0f / s_st_frames : 0,
                  s_st_frames ? s_st_flush_t / 1000.0f / s_st_frames : 0, (int)lv_obj_get_child_count(s_chat_list),
                  (int)(lv_obj_get_scroll_top(s_chat_list) + lv_obj_get_scroll_bottom(s_chat_list)));
        lv_timer_delete(t);
        s_st_timer = NULL;
        return;
    }
    // 24 px a step, turning every 20 steps
    lv_obj_scroll_by(s_chat_list, 0, (s_st_steps / 20) % 2 ? -24 : 24, LV_ANIM_OFF);
    s_st_steps++;
}
// variant 0: the chat as it is; 1: the floor, nothing but plain black;
// 2: no backdrop picture (plain black sheet); 3: no edge fades; 4: no bubbles
// (10 Dec: 16.5 fps -> 22 fps with one drawing thread and 48-line strips;
// the floor is ~48 fps. Hiding the weather card, the text or the tails each
// changed little: the cost is every object drawn again in every strip.)
static void chat_scroll_test(int variant)
{
    if (s_st_timer || !s_chat_list) return;
    s_st_variant = variant;
    s_st_nhidden = 0;
    // 2 and 4 hide one thing each (13 Dec): the backdrop, the bubbles. (3 hid the edge fades, now gone.)
    // What a variant gains over 0 is what that one thing costs a frame.
    if (variant == 1 || variant == 2) {
        st_hide(s_chat_bg);
        s_st_opaque = lv_obj_get_style_bg_opa(s_chat_sheet, 0) != LV_OPA_COVER;
        lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_COVER, 0);
    }
    if (variant == 1 || variant == 4)
        for (uint32_t i = 0; i < lv_obj_get_child_count(s_chat_list); i++) st_hide(lv_obj_get_child(s_chat_list, i));
    s_st_t0 = esp_timer_get_time();
    s_st_render = 0; s_st_frames = 0; s_st_steps = 0; s_st_max = 0; s_st_start = 0;
    s_st_wait = s_st_flush_t = 0; s_st_flushes = 0; s_st_wait0 = s_st_flush0 = 0;
    lv_display_t *d = lv_display_get_default();
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_RENDER_READY, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_START, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_FINISH, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_WAIT_START, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_WAIT_FINISH, NULL);
    s_st_timer = lv_timer_create(st_tick, 16, NULL);
}

#if CONFIG_PUFFS_TEST_HOOKS
static bool s_handsfree;   // (defined with the chat's hands-free code below)
// the first label's text under o (a bubble row), for the test state dump
static const char *row_text(lv_obj_t *o)
{
    if (lv_obj_check_type(o, &lv_label_class)) return lv_label_get_text(o);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        const char *t = row_text(lv_obj_get_child(o, i));
        if (t && *t) return t;
    }
    return NULL;
}
void nav_test_dump(cJSON *o)
{
    bsp_display_lock(-1);
    cJSON_AddBoolToObject(o, "chat_open", nav_chat_open());
    cJSON_AddBoolToObject(o, "panel_open", nav_panel_open());
    cJSON_AddBoolToObject(o, "on_home", nav_on_home());
    cJSON_AddNumberToObject(o, "chat_turn", s_turn);
    cJSON_AddBoolToObject(o, "chat_handsfree_badge", s_handsfree);
    cJSON_AddBoolToObject(o, "pal_dots", s_live_dots != NULL);
    cJSON_AddBoolToObject(o, "you_dots", s_you_dots != NULL);
    cJSON *rows = cJSON_AddArrayToObject(o, "rows");
    static const char *kinds[] = { "none", "hint", "time", "you", "pal", "card" };
    uint32_t n = s_chat_list ? lv_obj_get_child_count(s_chat_list) : 0;
    for (uint32_t i = n > 10 ? n - 10 : 0; i < n; i++) {
        lv_obj_t *r = lv_obj_get_child(s_chat_list, i);
        int k = kind_of(r);
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "kind", k >= 0 && k <= 5 ? kinds[k] : "?");
        const char *t = row_text(r);
        char buf[161];
        snprintf(buf, sizeof(buf), "%s", t ? t : "");
        cJSON_AddStringToObject(e, "text", buf);
        cJSON_AddBoolToObject(e, "hidden", lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN));
        cJSON_AddItemToArray(rows, e);
    }
    bsp_display_unlock();
}
#endif

// Perf runs (13 Dec): made-up exchanges in the open chat so there is something to scroll.
// In memory only: nothing is saved to the card, "chatseed 0" (or a restart) takes them out.
static lv_obj_t *s_seed_rows[40];
static int s_seed_n;
static void chat_seed(int pairs)
{
    if (!s_chat_list) return;
    uint32_t n = lv_obj_get_child_count(s_chat_list);
    for (int k = 0; k < s_seed_n; k++)   // only rows still in the list (a new question may have cleared it)
        for (uint32_t i = 0; i < n; i++)
            if (lv_obj_get_child(s_chat_list, i) == s_seed_rows[k]) { lv_obj_delete(s_seed_rows[k]); n--; break; }
    s_seed_n = 0;
    static const char *you[] = { "What's the weather like on Saturday?", "Remind me what I said about the boat trip", "How long do I boil an egg?" };
    static const char *pal[] = {
        "Saturday looks dry and bright, around 14 degrees by the afternoon, with a light wind from the west.",
        "You said the boat trip needs booking before Friday, and that Sam is bringing the life jackets and the lunch.",
        "Six minutes for a soft yolk, nine for a firm one. Start timing once the water is back at a rolling boil." };
    if (pairs > 20) pairs = 20;
    for (int i = 0; i < pairs; i++) {
        s_seed_rows[s_seed_n++] = lv_obj_get_parent(lv_obj_get_parent(bubble(you[i % 3], true)));
        s_seed_rows[s_seed_n++] = lv_obj_get_parent(lv_obj_get_parent(bubble(pal[i % 3], false)));
    }
    regroup();
    scroll_newest();
}

static void m_show(int page);
bool nav_show(const char *what)
{
    if (what[0] == 'm' && (what[1] == ':' || isdigit((unsigned char)what[1]))) {   // "m:<cmd>", "m3000:<cmd>": that command, every frame timed
        int ms = what[1] == ':' ? 1500 : atoi(what + 1);
        const char *cmd = strchr(what, ':');
        if (!cmd || ms < 100 || ms > 20000) return false;
        cmd++;
        bsp_display_lock(-1);
        bool ok = perf_meter_begin(cmd, ms);
        bsp_display_unlock();
        if (!ok) return false;
        int64_t t0 = esp_timer_get_time();
        ok = nav_show(cmd);
        perf_meter_cmd_ms((int)((esp_timer_get_time() - t0) / 1000));
        return ok;
    }
    if (!strcmp(what, "awake")) {   // counts as a touch: the screen wakes and stays (no finger sent)
        bsp_display_lock(-1); lv_display_trigger_activity(NULL); bsp_display_unlock(); return true;
    }
    if (!strcmp(what, "wait")) return true;   // "m2000:wait": meter what is on screen, change nothing
    if (!strncmp(what, "heap", 4) && (!what[4] || what[4] == ' ')) { perf_heap_report(what[4] ? what + 5 : ""); return true; }
    if (!strcmp(what, "swapbench")) { perf_swap_bench(); return true; }
    if (!strncmp(what, "stroke ", 7)) {
        int x0, y0, x1, y1, ms;
        if (sscanf(what + 7, "%d %d %d %d %d", &x0, &y0, &x1, &y1, &ms) != 5) return false;
        bsp_display_lock(-1); bool r = ui_fps_stroke(x0, y0, x1, y1, ms); bsp_display_unlock(); return r;
    }
    if (!strncmp(what, "camera ", 7)) { watch_camera(what); return true; }   // the bridge: a camera alert, now (cam_alert.h)
    if (!strncmp(what, "alertseed", 9)) { watch_perf_seed(atoi(what + 9)); return true; }
    if (!strcmp(what, "alertpos")) { watch_perf_pos(); return true; }
    if (!strcmp(what, "camplayer")) return watch_test_player();   // the screen pass: the Nest player, silent, marks nothing
    if (!strncmp(what, "musicpage ", 10) || !strncmp(what, "musicvol ", 9)) {
        bsp_display_lock(-1); bool r = music_perf_show(what); bsp_display_unlock(); return r;
    }
    if (!strcmp(what, "state")) {   // is someone using it? (ms since the last touch), and what is up
        bsp_display_lock(-1);
        uint32_t idle = lv_display_get_inactive_time(NULL);
        uint32_t rows = s_chat_list ? lv_obj_get_child_count(s_chat_list) : 0;
        bsp_display_unlock();
        perf_note("{\"k\":\"state\",\"touch_idle_ms\":%u,\"incognito\":%s,\"chat_open\":%s,\"on_home\":%s,\"panel_open\":%s,"
                  "\"talk_busy\":%s,\"note_active\":%s,\"amb_active\":%s,\"light\":%s,\"chat_rows\":%u,\"uptime_s\":%u}",
                  (unsigned)idle, audio_incognito() ? "true" : "false", nav_chat_open() ? "true" : "false",
                  nav_on_home() ? "true" : "false", nav_panel_open() ? "true" : "false", talk_busy() ? "true" : "false",
                  audio_note_active() ? "true" : "false", audio_ambient_active() ? "true" : "false", s_light ? "true" : "false", (unsigned)rows,
                  (unsigned)(esp_timer_get_time() / 1000000));
        return true;
    }
    if (!strncmp(what, "chatexp ", 8)) {   // Messages scroll cost by part (20 Dec): bits 1 text, 2 bubble fills, 4 backdrop, 8 tails
        int x = atoi(what + 8);            // hidden / see-through while set; 0 puts all back. Test hooks only, nothing kept
        bsp_display_lock(-1);
        if (s_chat_bg) { if (x & 4) lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN); else if (ui_backdrop_ready(&s_chat_bd)) lv_obj_remove_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN); }
        for (uint32_t i = 0; s_chat_list && i < lv_obj_get_child_count(s_chat_list); i++) {
            lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
            if (kind_of(row) != KIND_YOU && kind_of(row) != KIND_PAL) continue;
            for (uint32_t j = 0; j < lv_obj_get_child_count(row); j++) {
                lv_obj_t *c = lv_obj_get_child(row, j);
                if (lv_obj_check_type(c, &lv_image_class)) {   // the tail (shown again by regroup: only where a run ends)
                    if (x & 8) lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
                    continue;
                }
                lv_obj_set_style_bg_opa(c, x & 2 ? LV_OPA_TRANSP : LV_OPA_COVER, 0);   // the bubble
                for (uint32_t k = 0; k < lv_obj_get_child_count(c); k++) {
                    lv_obj_t *l = lv_obj_get_child(c, k);
                    if (x & 1) lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
                }
            }
        }
        if (s_chat_list && !(x & 8)) regroup();
        lv_obj_invalidate(lv_screen_active());
        bsp_display_unlock();
        return true;
    }
    if (!strcmp(what, "chatplain 1") || !strcmp(what, "chatplain 0")) {   // the chat on plain black: the same picture every time (checksums)
        bsp_display_lock(-1);
        if (s_chat_bg && s_chat_sheet) {
            bool plain = what[10] == '1';
            if (plain || !ui_backdrop_ready(&s_chat_bd)) lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_opa(s_chat_sheet, plain || !ui_backdrop_ready(&s_chat_bd) ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        bsp_display_unlock();
        return true;
    }
    if (!strncmp(what, "chatseed", 8)) { bsp_display_lock(-1); chat_seed(atoi(what + 8)); bsp_display_unlock(); return true; }
    if (!strcmp(what, "chatcard")) {   // the newest weather card's last rows in view
        bsp_display_lock(-1);
        for (int i = (int)lv_obj_get_child_count(s_chat_list) - 1; i >= 0; i--) {
            lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
            lv_obj_t *card = kind_of(row) == KIND_CARD ? lv_obj_get_child(row, 0) : NULL;
            if (card && lv_obj_get_child_count(card)) {
                lv_obj_scroll_to_view_recursive(lv_obj_get_child(card, lv_obj_get_child_count(card) - 1), LV_ANIM_OFF);
                break;
            }
        }
        bsp_display_unlock();
        return true;
    }
    if (!strcmp(what, "chatfit") && s_chat_list) {   // the newest row's bottom near the screen's bottom (guide shots)
        bsp_display_lock(-1);
        uint32_t n = lv_obj_get_child_count(s_chat_list);
        if (n) {
            lv_area_t a;
            lv_obj_get_coords(lv_obj_get_child(s_chat_list, n - 1), &a);
            lv_obj_scroll_by(s_chat_list, 0, 400 - a.y2, LV_ANIM_OFF);
        }
        bsp_display_unlock();
        return true;
    }
    if (!strcmp(what, "chatdown")) { bsp_display_lock(-1); if (s_chat_list) lv_obj_scroll_by(s_chat_list, 0, -420, LV_ANIM_OFF); bsp_display_unlock(); return true; }
    // overnight work with the household asleep (owner, 11 Dec 10:31): Incognito on or off
    // from the Mac (saved; no chime, voice or beep while on)
    if (!strcmp(what, "quiet") || !strcmp(what, "loud")) {
        ESP_LOGI("nav", "incognito was %s", audio_incognito() ? "on" : "off");
        audio_set_incognito(!strcmp(what, "quiet"));
        return true;
    }
    if (!strcmp(what, "alerts")) { nav_home(); watch_show_stack(); return true; }
    if (!strcmp(what, "alertdrag")) { nav_home(); watch_drag_test(); return true; }
    if (!strcmp(what, "watchdrag")) { nav_home(); return home_watch_show(what); }   // the Watch face's stack, flipped by itself
    if (!strcmp(what, "mem")) { mem_mark("asked"); return true; }
    if (!strcmp(what, "fbtrace on") || !strcmp(what, "fbtrace off")) {   // read-only: copies what's flushed
        bsp_display_lock(-1); bool r = fbtrace_set(what[9] == 'n'); bsp_display_unlock(); return r;
    }
    if (!strncmp(what, "fpsswipe ", 9)) { bsp_display_lock(-1); bool r = ui_fps_swipe(what + 9); bsp_display_unlock(); return r; }
    if (!strncmp(what, "chatscroll", 10)) { bsp_display_lock(-1); chat_scroll_test(atoi(what + 10)); bsp_display_unlock(); return true; }
    bool ok = true;
    bsp_display_lock(-1);
    if (!strcmp(what, "home")) {
        bsp_display_unlock();
        nav_home();
        return true;
    }
    // the picker over Wi-Fi, for the swipe test (owner, 11 Dec 7:15: swiping, not only
    // open/close); before the panel_close_now below, which would close the picker
    if (!strncmp(what, "pal", 3) && strcmp(what, "pals")) {
        ok = s_panel == s_pals;
        if (ok && (!strcmp(what, "palnext") || !strcmp(what, "palprev"))) {
            s_pal_go = what[3] == 'n' ? 1 : -1;
            pal_glide_done(NULL);
        } else if (ok && !strcmp(what, "palpick")) pals_choose_cb(NULL);
        else ok = false;
        bsp_display_unlock();
        return ok;
    }
    panel_close_now();
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_CHAT, 0);
    if (!strcmp(what, "apps")) settle(SHEET_TRAY, true);
    else if (!strcmp(what, "chat")) tile_open(TILE_CHAT);
    else if (!strcmp(what, "pals")) tile_open(TILE_PALS);

    else if (!strcmp(what, "settings")) tile_open(TILE_SETTINGS);
    else if (!strcmp(what, "live")) tile_open(TILE_LIVE);
    else if (!strcmp(what, "guide")) tile_open(TILE_GUIDE);   // the Guide QR page (screen captures)
    else if (!strcmp(what, "settings:sound")) { tile_open(TILE_SETTINGS); m_show_sound(); }   // the longest page (perf runs)
    else if (!strcmp(what, "sound")) { tile_open(TILE_SETTINGS); m_show(3 /* MP_SOUND */); lv_obj_scroll_to_y(s_set_scroll, 260, LV_ANIM_OFF); }
    else if (!strncmp(what, "haptics", 7) && (!what[7] || what[7] == ':')) {   // "haptics", "haptics:make", "haptics:feel:3"
        tile_open(TILE_HAPTICS);
        ok = hlab_show(what[7] ? what + 8 : "");
    }
    else if (!strcmp(what, "music")) { bsp_display_unlock(); nav_home(); bsp_display_lock(-1); music_open_panel(); }
    else if (!strcmp(what, "watching")) { bsp_display_unlock(); nav_home(); bsp_display_lock(-1); tile_open(TILE_WATCH); }
    else ok = false;
    bsp_display_unlock();
    return ok;
}

#ifdef CONFIG_PUFFS_SPEAKER
#define NAV_SPEAKER 1
#else
#define NAV_SPEAKER 0
#endif
#define TYPE_CHARS_PER_TICK 3.2f   // no voice to keep pace with: ~32 characters a second (30% slower, owner 9 Dec)

void nav_chat_say(const char *sentence, int ms)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_LISTENING) start_reply();
    // no reply_arrived() here: the chat pops once, from main (EV_TALK_SPEAKING),
    // so a chat you swiped away doesn't spring back for every sentence (owner)
    if (s_turn == TURN_REPLYING) {
        // with the voice, the previous sentence has finished playing by now;
        // without it, sentences arrive at network speed and queue up to type
        if (NAV_SPEAKER) live_flush();
        size_t n = strlen(sentence);
        // a piece starting a bullet list line ("\n• item") brings its own line break
        if (s_live_len && sentence[0] != '\n' && s_live_len + 1 < sizeof(s_live_text)) s_live_text[s_live_len++] = ' ';
        if (n > sizeof(s_live_text) - 1 - s_live_len) n = sizeof(s_live_text) - 1 - s_live_len;
        memcpy(s_live_text + s_live_len, sentence, n);
        s_live_len += n;
        s_live_text[s_live_len] = 0;
        int ticks = ms / 100;
        s_live_rate = NAV_SPEAKER ? (float)(s_live_len - s_live_shown) / (ticks > 1 ? ticks : 1) : TYPE_CHARS_PER_TICK;
        if (NAV_SPEAKER) s_live_carry = 0;
    }
    bsp_display_unlock();
}

// ---- a live call (live_chat.c): the words come in pieces that already have their spaces
static void live_row(void)             // a new turn's place in the chat; no empty bubble while nobody has spoken
{
    chat_touched();
    live_flush();
    nav_chat_mid_end();
    make_room();
    maybe_timestamp();
    s_you = s_you_dots = s_live = s_live_dots = NULL;
    s_chat_count++;
}
void nav_chat_live_open(void)
{
    bsp_display_lock(-1);
    if (s_v[SHEET_CHAT] < 1.0f && s_drag != DRAG_CHAT && !s_panel && !gp_spring_running(&s_v[SHEET_CHAT])) {
        chat_touched();
        scroll_newest();
        settle(SHEET_CHAT, true);
    }
    bsp_display_unlock();
}
void nav_chat_live_call(bool on)
{
    bsp_display_lock(-1);
    live_solid();
    s_live_call = on;
    lv_obj_set_height(s_chat_list, on ? LIVE_LIST_H : CHAT_LIST_H);
    lv_obj_set_style_pad_bottom(s_chat_list, on ? 12 : CHAT_LIST_H - 320, LV_PART_SCROLLBAR);
    if (on) scroll_newest();
    else follow();                     // back down over the mic as the waveform goes
    bsp_display_unlock();
    if (on) nav_chat_live_open();
}
void nav_chat_live_sent(void)
{
    bsp_display_lock(-1);
    live_solid();
    follow();
    bsp_display_unlock();
}
void nav_chat_live_break(void)
{
    bsp_display_lock(-1);
    live_solid();
    s_turn = TURN_NONE;                // (live_row starts the next one, and counts it)
    bsp_display_unlock();
}
void nav_chat_live_you(const char *all, bool faint)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) {
        live_row();
        s_you = bubble("", true);
        s_turn = TURN_LISTENING;
        if (faint) { s_faint = s_you; live_look(s_you, LV_OPA_60); }
    }
    if (s_you) you_set(all);
    chat_touched();
    follow();
    bsp_display_unlock();
}
void nav_chat_live_say(const char *more)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) live_row();   // Puffs spoke first
    if (s_turn != TURN_REPLYING || !s_live) start_reply();   // (a card came: the words go on under it)
    size_t n = strlen(more);
    if (s_live_len + n >= sizeof(s_live_text)) {   // a long answer goes on in the next bubble
        live_flush();
        start_reply();
    }
    if (n >= sizeof(s_live_text)) n = sizeof(s_live_text) - 1;
    memcpy(s_live_text + s_live_len, more, n);
    s_live_len += n;
    s_live_text[s_live_len] = 0;
    s_live_rate = (float)(s_live_len - s_live_shown) / 3;   // in over the next ~0.3 s, about as it is said
    bsp_display_unlock();
}
void nav_chat_live_card(const char *json)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) live_row();
    s_turn = TURN_REPLYING;
    live_solid();
    if (s_live && s_live_len) {        // "Let me look" stays, as a message of its own
        live_flush();
        s_live = s_live_dots = NULL;
    }
    nav_chat_weather(json);
    bsp_display_unlock();
}
void nav_chat_live_done(void)          // it ended with no answer to keep: your words stay
{
    bsp_display_lock(-1);
    if (s_turn == TURN_REPLYING && s_live && !s_live_len) row_delete(s_live);
    live_solid();
    if (s_turn != TURN_NONE) s_live = s_live_dots = NULL;
    s_turn = TURN_NONE;
    notes_flush();
    follow();
    bsp_display_unlock();
}
void nav_chat_live_fail(const char *msg)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) { live_row(); start_reply(); }
    nav_chat_fail(NULL, msg);
    bsp_display_unlock();
}

// every word of the answer so far, now (the voice was interrupted)
void nav_chat_flush(void)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_REPLYING && s_live_len > s_live_shown) s_live_rate = (float)(s_live_len - s_live_shown);
    bsp_display_unlock();
}

void nav_chat_end(const char *you, const char *claude)
{
    bsp_display_lock(-1);
    bool have_answer = claude && *claude;
    nav_chat_mid_end();
    if (s_turn == TURN_REPLYING && !have_answer && s_live_len == 0 && s_live) {
        // let go, then cancelled or too short: take the typing dots back out
        row_delete(s_live);
        s_live = NULL;
        s_live_dots = NULL;
        s_turn = TURN_LISTENING;
    }
    if (s_turn == TURN_LISTENING && !have_answer) {
        // too short or cancelled: take your bubble back out
        row_delete(s_you);
        s_you = NULL;
        s_you_dots = NULL;
        s_chat_count--;
        uint32_t n = lv_obj_get_child_count(s_chat_list);
        if (s_chat_count == 0) {
            lv_obj_clean(s_chat_list);
            s_last_msg_ms = 0;
            chat_hint();
        } else if (n && kind_of(lv_obj_get_child(s_chat_list, n - 1)) == KIND_TIME) {
            lv_obj_delete(lv_obj_get_child(s_chat_list, n - 1));   // a timestamp with nothing under it
        }
        regroup();
        s_turn = TURN_NONE;
        bsp_display_unlock();
        return;
    }
    if (s_turn == TURN_NONE) {
        if (!have_answer) {
            bsp_display_unlock();
            return;
        }
        make_room();
        maybe_timestamp();
        you_typing();
        s_chat_count++;
        s_turn = TURN_LISTENING;
    }
    if (s_turn == TURN_LISTENING) {
        you_set(you && *you ? you : "(not heard)");
        start_reply();
    }
    if (have_answer) chat_save(you && *you ? you : "(not heard)", claude);
    if (s_live_len == 0 && have_answer) {
        // nothing was streamed (an older bridge): type the whole answer out briskly
        snprintf(s_live_text, sizeof(s_live_text), "%s", claude);
        s_live_len = strlen(s_live_text);
        s_live_rate = NAV_SPEAKER ? 4.2f : TYPE_CHARS_PER_TICK;
        s_live_carry = 0;
    }
    if (have_answer) notes_flush();
    s_turn = TURN_NONE;
    follow();
    bsp_display_unlock();
}

// A failed ask (owner, 10 Dec): the typing dots give way, in place, to a short
// grey line saying what went wrong and what to do; your bubble keeps your
// words, or goes if nothing was heard (never the blue dots left behind). Not
// saved in the history: it's about that moment only.
void nav_chat_fail(const char *you, const char *msg)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE && !s_you_dots) {   // nothing of this ask on screen
        bsp_display_unlock();
        return;
    }
    if (s_you && (s_turn != TURN_NONE || s_you_dots)) {   // only this ask's bubble
        if (you && *you) you_set(you);
        else if (s_you_dots) {
            row_delete(s_you);
            s_you = NULL;
            s_you_dots = NULL;
        }
    }
    if (s_turn == TURN_LISTENING || !s_live) start_reply();
    if (s_live_dots) { lv_obj_delete(s_live_dots); s_live_dots = NULL; }
    snprintf(s_live_text, sizeof(s_live_text), "%s", msg && *msg ? msg : "That didn't work. Try again.");
    s_live_len = s_live_shown = strlen(s_live_text);
    lv_obj_remove_flag(s_live, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_live, s_live_text);
    lv_obj_set_style_text_color(s_live, lv_color_hex(0x8E8E93), 0);
    ui_micro_text_tick(true);   // an error's words click too (owner, 18 Dec 10:43 AM: the Mac error didn't)
    ui_micro_shake(lv_obj_get_parent(lv_obj_get_parent(s_live)), false);   // the row shakes: nope (17 Dec, #3; main buzzes)
    s_live = NULL;   // done: the next answer starts a new bubble
    s_turn = TURN_NONE;
    follow();
    bsp_display_unlock();
}

// The weather card instead of the reply bubble: the typing dots (or the start
// of the reply) make way for it; the spoken line still plays but isn't typed.
void nav_chat_weather(const char *json)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) {   // not during an ask (the Mac's test route): a card on its own
        make_room();
        maybe_timestamp();
    }
    if (s_live) {
        row_delete(s_live);
        s_live = NULL;
        s_live_dots = NULL;
    }
    lv_obj_t *row = chat_row(KIND_CARD);
    lv_obj_t *card = music_card_json(json) ? music_card_create(row, json) : weather_card_create(row, json);
    if (card && !music_card_json(json)) home_watch_weather(json);   // the Watch face's Weather card, for 3 h
    if (!card) lv_obj_delete(row);
    else {
        if (!s_card_preview) {   // an answer's card: kept with the answer in the history
            free(s_card_json);
            s_card_json = strdup(json);
        }
        if (s_turn == TURN_LISTENING) s_turn = TURN_REPLYING;
        s_last_msg_ms = esp_timer_get_time() / 1000;
        regroup();
        follow();
        chat_touched();
    }
    bsp_display_unlock();
}

// Notes for this answer (from the Mac, before its last words): put under the
// answer when it ends. A note is a small grey line ("Saved to memory"); a list
// is a Puffs bubble that isn't spoken ("what do you remember about me").
static char *s_note_text, *s_note_list;
static bool s_note_call;
void nav_chat_call_over(const char *text)
{
    bsp_display_lock(-1);
    s_note_call = true;
    nav_chat_note(text, false);
    bsp_display_unlock();
}
void nav_chat_note(const char *text, bool list)
{
    if (!text || !*text) return;
    bsp_display_lock(-1);
    char **slot = list ? &s_note_list : &s_note_text;
    free(*slot);
    *slot = strdup(text);
    bsp_display_unlock();
}
static void notes_flush(void)   // display lock held
{
    if (s_note_list) {
        bubble(s_note_list, false);
        free(s_note_list);
        s_note_list = NULL;
    }
    if (s_note_text) {
        lv_obj_t *row = chat_row(s_note_call ? KIND_CALL : KIND_LINE);
        uint32_t c = s_note_call ? (s_light ? 0x000000 : 0xFFFFFF) : s_light ? 0x8E8E93 : CHAT_C_TIME;
        lv_obj_t *l = label(row, CHAT_FONT_TIME, c, s_note_text);
        if (!s_light) ui_backdrop_text_shadow(l);   // text straight on the gradient (owner, 13 Dec)
        lv_obj_set_width(l, LV_PCT(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        free(s_note_text);
        s_note_text = NULL;
        s_note_call = false;
        regroup();                     // its gap (it had none till now)
    }
}

static void live_tick(void)
{
    if (!s_live || s_live_shown >= s_live_len) return;
    s_live_carry += s_live_rate;
    size_t step = (size_t)s_live_carry;
    if (step == 0) return;
    s_live_carry -= step;
    size_t to = s_live_shown + step;
    while (to < s_live_len && s_live_text[to] != ' ') to++;   // whole words only
    s_live_shown = to < s_live_len ? to : s_live_len;
    live_show();
    chat_touched();   // the idle clock starts once the answer has typed out
}

// ----------------------------------------------------- voice over the chat
//
// In Messages the purple arc shows while it listens, as on home (owner, 9 Dec).
static bool s_handsfree;
void nav_chat_handsfree(bool armed) { s_handsfree = armed; voicechat_handsfree(armed); }   // (Voice chat beta: its mic pulses)

static bool s_card_preview;   // a card shown from the Mac's test route: the chat doesn't listen
void nav_chat_card_preview(const char *json)
{
    s_card_preview = true;
    nav_chat_weather(json);
    nav_chat_show();
}

bool nav_chat_ready_for_voice(void)
{
    if (s_card_preview && s_v[SHEET_CHAT] < 0.01f) s_card_preview = false;
    return !s_card_preview && s_v[SHEET_CHAT] >= 0.99f && !s_panel && s_drag == DRAG_NONE && s_turn == TURN_NONE &&
           !(s_live && s_live_shown < s_live_len) && !gp_spring_running(&s_v[SHEET_CHAT]);
}

// A minute with no listening, no talking and no touch: the chat slides up and away,
// back to the pal, silently (owner, 11 Dec 6:38; it stayed open forever since 10 Dec)
#define CHAT_IDLE_MS 60000
static bool s_chat_timed_out;
bool nav_chat_take_swiped_away(void) { bool t = s_chat_swiped; s_chat_swiped = false; return t; }
bool nav_chat_take_timed_out(void) { bool t = s_chat_timed_out; s_chat_timed_out = false; return t; }
static void chat_idle_tick(void)
{
    if (s_v[SHEET_CHAT] < 1.0f || s_drag == DRAG_CHAT || gp_spring_running(&s_v[SHEET_CHAT])) {
        if (s_v[SHEET_CHAT] <= 0) chat_touched();   // the clock starts when it opens
        return;
    }
    if (talk_busy() || live_busy() || s_turn != TURN_NONE || s_handsfree || (s_live && s_live_shown < s_live_len)) {
        chat_touched();   // listening, replying or typing out: the minute starts after
        return;
    }
    if (esp_timer_get_time() / 1000 - s_chat_touch_at > CHAT_IDLE_MS) {
        ESP_LOGI("nav", "chat idle %d s: closing by itself", CHAT_IDLE_MS / 1000);
        s_chat_timed_out = true;   // closed by itself: no end chime (main)
        settle(SHEET_CHAT, false);
    }
}

// --------------------------------------------------------------- settings

// Settings: a status screen for now (battery, Wi-Fi, Mac, files waiting, always-on).
// Settings, layout A (owner, 9 Dec): one scrolling iOS-style grouped list.
// DISPLAY: brightness, Dark mode. RECORDING: Always on. STATUS: Wi-Fi,
// Battery, Mac, Card (live). Built dark; theme_apply swaps the colours.
enum { SET_WIFI, SET_BATT, SET_MAC, SET_CARD, SET_ROWS };
static lv_obj_t *s_set_val[SET_ROWS], *s_set_dark, *s_set_rec, *s_set_boost;
// Settings > Voices: a "Voice" row that opens the list of the Mac's voices
#define VOICE_ROWS 6
static lv_obj_t *s_voice_val, *s_voice_row[VOICE_ROWS], *s_voice_sep[VOICE_ROWS], *s_voice_name[VOICE_ROWS],
                *s_voice_check[VOICE_ROWS], *s_set_wake,
                *s_voice_busy[VOICE_ROWS];   // per row: three bouncing dots (loading) and a green wave (talking)
static int s_voice_busy_kind[VOICE_ROWS];      // what each row shows now: 0 nothing, 1 dots, 2 wave

// Voices loading (owner-approved mockup, 10 Dec): grey dots bounce while the Mac
// makes the hello; a small green wave moves while it says it
static void bob_cb(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void bar_cb(void *o, int32_t v) { lv_obj_set_height(o, v); }
// a list row's busy sign (Voice and Chime share it, owner 11 Dec): 1 dots, 2 green wave
static void row_busy_set(lv_obj_t *b, lv_obj_t *name, int *cur, int kind)
{
    if (*cur == kind) return;
    *cur = kind;
    for (uint32_t k = 0; k < lv_obj_get_child_count(b); k++) lv_anim_delete(lv_obj_get_child(b, k), NULL);
    lv_obj_clean(b);
    if (!kind) { lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(b, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(name);
    lv_obj_align_to(b, name, LV_ALIGN_OUT_RIGHT_MID, 12, 0);
    int n = kind == 1 ? 3 : 5;
    for (int k = 0; k < n; k++) {
        lv_obj_t *d = lv_obj_create(b);
        lv_obj_remove_style_all(d);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, d);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_playback_duration(&a, kind == 1 ? 300 : 220);
        if (kind == 1) {   // dots: 7 px, grey, bouncing one after another
            lv_obj_set_size(d, 7, 7);
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(0x8E8E93), 0);
            lv_obj_set_pos(d, k * 12, 10);
            lv_anim_set_exec_cb(&a, bob_cb);
            lv_anim_set_values(&a, 0, -7);
            lv_anim_set_duration(&a, 300);
            lv_anim_set_delay(&a, k * 150);
            lv_anim_set_repeat_delay(&a, 300);
        } else {           // wave: 5 green bars, 3 px wide, rising and falling out of step
            lv_obj_set_width(d, 3);
            lv_obj_set_height(d, 6);
            lv_obj_set_style_radius(d, 2, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(0x34C759), 0);
            lv_obj_set_align(d, LV_ALIGN_LEFT_MID);
            lv_obj_set_x(d, k * 6);
            lv_anim_set_exec_cb(&a, bar_cb);
            lv_anim_set_values(&a, 5, 10 + (k * 7) % 12);
            lv_anim_set_duration(&a, 220 + k * 37);
            lv_anim_set_delay(&a, k * 60);
        }
        lv_anim_start(&a);
    }
}
static lv_obj_t *s_set_wifiname, *s_set_macval;   // the Recording dot is gone (owner, 17 Dec 4:10 PM: nothing listens on its own)
static int s_voice_shown = -2;   // which check is showing
static int s_voice_phase_shown = -1;   // dots, wave or failure line last drawn
#define SET_W     466   // edge to edge (owner, 9 Dec: clipping at the round edge is fine)
#define SET_ROW_H 54
#define SET_CARD_BG 0x1C1C1E   // light: 0xFFFFFE (theme table)
#define SET_GRAY  0x8E8E93




static void set_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (sw == s_set_dark) { if (on == s_light) theme_toggle(); }   // on = dark
    else if (sw && sw == s_set_rec) audio_set_ambient_saved(on);
    else if (sw == s_set_boost) { audio_set_boost(on); if (on) audio_chime(true); }
}


static void voice_busy_set(int i, int kind) { row_busy_set(s_voice_busy[i], s_voice_name[i], &s_voice_busy_kind[i], kind); }

static void set_if_changed(lv_obj_t *l, const char *text);
// Settings' once-a-second refresh rewrote every value label even when nothing changed, and each
// rewrite redrew it: a frame mid-scroll every second (owner, 17 Dec 4:36 PM: janky). Only changes now.
static void set_fmt_if_changed(lv_obj_t *l, const char *fmt, ...)
{
    char t[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof(t), fmt, ap);
    va_end(ap);
    set_if_changed(l, t);
}
// Voice's list: the Mac's voices, or GPT's when that's on. Each keeps its own pick
static lv_obj_t *s_voice_pick, *s_voice_head, *s_voice_say;
static unsigned s_voice_rev;
static void m_choice_set(lv_obj_t *c, int on);
#if CONFIG_PUFFS_LIVE_VOICE
static int vlist_count(void) { return voices_gpt() ? live_voice_count() : voices_count(); }
static int vlist_cur(void) { return voices_gpt() ? live_voice_get() : voices_shown_current(); }
static const char *vlist_name(int i) { return voices_gpt() ? live_voice_name(i) : voices_name(i); }
#else
static int vlist_count(void) { return voices_count(); }
static int vlist_cur(void) { return voices_shown_current(); }
static const char *vlist_name(int i) { return voices_name(i); }
#endif
static int vlist_pending(void) { return voices_gpt() ? voices_hello_pending() : voices_pending(); }
static int vlist_phase(void) { return voices_gpt() ? voices_hello_phase() : voices_phase(); }
static void voices_show(void)
{
    int n = vlist_count(), cur = vlist_cur();
    const char *failed = voices_failed();
    s_voice_rev = voices_gpt_rev();
    if (s_voice_pick) m_choice_set(s_voice_pick, voices_gpt());
    if (s_voice_say) set_if_changed(s_voice_say, *voices_gpt_say() ? voices_gpt_say() : "Runs all of Puffs: talking, mail, watches and what cameras saw.");
    if (s_voice_head) set_if_changed(s_voice_head, voices_gpt() ? "GPT VOICES" : "MAC VOICES");
    set_if_changed(s_voice_val, *failed ? failed
                                   : n == 0 ? (mac_online() ? "Loading" : !sync_connected() ? "No Wi-Fi yet" : "Mac offline")
                                   : cur >= 0 ? vlist_name(cur) : "");
    for (int i = 0; i < VOICE_ROWS; i++) {
        bool vis = i < n;   // on its own page now: every voice the Mac has
        if (lv_obj_has_flag(s_voice_row[i], LV_OBJ_FLAG_HIDDEN) == vis) {
            if (vis) { lv_obj_remove_flag(s_voice_row[i], LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(s_voice_sep[i], LV_OBJ_FLAG_HIDDEN); }
            else { lv_obj_add_flag(s_voice_row[i], LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s_voice_sep[i], LV_OBJ_FLAG_HIDDEN); }
        }
        if (i < n) set_if_changed(s_voice_name[i], vlist_name(i));
        bool chk = i == cur;
        if (lv_obj_has_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN) == chk) {
            if (chk) lv_obj_remove_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN);
        }
        voice_busy_set(i, i == vlist_pending() ? vlist_phase() : 0);
    }
    s_voice_shown = cur;
    s_voice_phase_shown = vlist_phase() * 16 + vlist_pending() + (*failed ? 8 : 0);
}

static const char *wake_word_name(void)
{
    int c = wake_choice();
    return c == 0 ? "Off" : c == 1 ? "Hey Muse" : "Hey Puff";
}
// Settings > Sound & voice > Chime: a list like Voice (owner, 11 Dec): tap the
// row to open it, tap a chime to hear its start sound and pick it (green check)
#define CHIME_ROWS 7
static const int s_chime_order[CHIME_ROWS] = { 4, 5, 0, 3, 1, 6, 2 };   // Marimba, Glass bell, Kalimba, Bubble, Bubble (louder), Breath, Beep
static lv_obj_t *s_set_chime, *s_chime_row[CHIME_ROWS], *s_chime_check[CHIME_ROWS], *s_chime_name[CHIME_ROWS],
                *s_chime_busy[CHIME_ROWS];
static int s_chime_busy_kind[CHIME_ROWS];
static int64_t s_chime_playing_until;   // the picked row shows the green wave while its chime plays
static int64_t s_chime_wait_from;       // tapped, not playing yet: only the dots (owner, 11 Dec 6:24)
static int s_chime_wait_row = -1;
static void chimes_show(void)
{
    lv_label_set_text(s_set_chime, audio_chime_name(audio_chime_style()));
    for (int i = 0; i < CHIME_ROWS; i++) {
        if (s_chime_order[i] == audio_chime_style()) lv_obj_remove_flag(s_chime_check[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_chime_check[i], LV_OBJ_FLAG_HIDDEN);
    }
}
static void chime_row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0) {
        s_chime_wait_from = esp_timer_get_time() / 1000;
        s_chime_wait_row = i;
        s_chime_playing_until = 0;
        // until it plays: the chat's three bouncing dots alone, no check yet. Drawn
        // and on the glass BEFORE the slow save (owner, 11 Dec 7:38: a gap between
        // the tap and the dots, while the flash write ran first)
        for (int k = 0; k < CHIME_ROWS; k++) {
            row_busy_set(s_chime_busy[k], s_chime_name[k], &s_chime_busy_kind[k], k == i ? 1 : 0);
            lv_obj_add_flag(s_chime_check[k], LV_OBJ_FLAG_HIDDEN);
        }
        lv_label_set_text(s_set_chime, audio_chime_name(s_chime_order[i]));
        lv_refr_now(NULL);
        audio_set_chime_style(s_chime_order[i]);   // saved; its sounds are made, then the start chime plays
        return;
    }
    chimes_show();
}

// Settings > Appearance > Home screen: Pals or Watch
static lv_obj_t *s_home_check[2];
static void home_checks_show(void)
{
    for (int i = 0; i < 2; i++)
        if ((i == 1) == home_watch_on()) lv_obj_remove_flag(s_home_check[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_home_check[i], LV_OBJ_FLAG_HIDDEN);
}
static void home_row_cb(lv_event_t *e)
{
    home_watch_set((int)(intptr_t)lv_event_get_user_data(e) == 1);   // saved; home changes at once
    home_checks_show();
}

// Settings > Appearance > UI: Classic or UI v2 (was Voice strip (beta)) (voicechat.c; owner, 19 Dec 10:05 AM)
static lv_obj_t *s_vchat_check[2];
static void vchat_checks_show(void)
{
    for (int i = 0; i < 2; i++)
        if ((i == 1) == voicechat_on()) lv_obj_remove_flag(s_vchat_check[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_vchat_check[i], LV_OBJ_FLAG_HIDDEN);
}
static void vchat_row_cb(lv_event_t *e)
{
    voicechat_set((int)(intptr_t)lv_event_get_user_data(e) == 1);   // saved; the next turn uses it
    vchat_checks_show();
}

static void wake_row_cb(lv_event_t *e)
{
    (void)e;
    int c = wake_choice();
    // Hey Puffs -> Hey Muse -> Off -> Hey Puffs (skipping Hey Puffs without its model)
    int next = c == 2 ? 1 : c == 1 ? 0 : (wake_puffs_available() ? 2 : 1);
    wake_set_choice(next);
    lv_label_set_text(s_set_wake, wake_word_name());
}

#if CONFIG_PUFFS_LIVE_VOICE
static void voice_side_cb(lv_event_t *e)
{
    bool gpt = (intptr_t)lv_event_get_user_data(e);
    if (gpt == voices_gpt()) return;
    voices_ask_gpt(gpt);   // the Mac switches all of Puffs; the control moves once it says so
    voices_show();
}
#endif
static void voice_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0) {   // the "Voice" row opens its own page, like Chime (owner, 19 Dec 7:50 AM: no dropdown)
#if CONFIG_PUFFS_MILESTONE >= 5
        if (!voices_count() && sync_connected()) voices_refresh();
#endif
        m_show_voice();
    }
#if CONFIG_PUFFS_LIVE_VOICE
    else if (voices_gpt()) { live_voice_set(i); voices_gpt_hello(i); }   // used from the next call; it says hello
#endif
    else {
        voices_pick(i);   // the check moves now; it says "Hey, I'm ..." in that voice when the Mac has it
    }
    voices_show();
}

// ------------------------------------------------- Settings, Muse style (owner, 9 Dec)
// Plain black pages, no cards: a spaced monospace title, rows of a warm line
// icon, a label (and a grey subline), and a grey value, chevron or greyscale
// toggle on the right. Settings is a short list of sections; a row opens its
// page, and a swipe right goes back. Clipping at the round edge is fine.
#define M_PAD    20   // edge to edge (owner): the round screen clips the top and bottom rows
#define M_ROW_H  72
#define M_ICON   0xE9B48C
#define M_LABEL  0xECECEC
#define M_SUB    0x8A8A8A
#define M_VALUE  0x9A9A9A
#define M_CHEV   0x6A6A6A
enum { MP_HOME, MP_CONN, MP_LOOK, MP_SOUND, MP_DEVICE, MP_CHIME, MP_BATT, MP_VOICE, MP_COUNT };
// Settings > Battery (owner, 17 Dec 11:12 AM, from the mock-up)
static lv_obj_t *s_bat_root, *s_bat_pct, *s_bat_fill, *s_bat_state, *s_bat_mv, *s_bat_stop, *s_bat_usb, *s_bat_ma, *s_bat_temp;
#define BAT_BAR_W 230
static int s_mp_cur;
static lv_obj_t *s_mpage[MP_COUNT];
// iOS-style grouped lists (owner, 17 Dec 10:54 AM, from the mock-up): rows go into the open
// group, a rounded card; m_page and m_title close it. Plain fills only (no shadow, opacity or
// corner clipping), so scrolling draws no more than the old flat rows.
#define M_CARD_W 426
#define M_TILE   36
static lv_obj_t *s_m_grp;
// pages not shown wait here, outside the scroll (17 Dec speed pass): a scroll moves every child of
// the scrolling list each frame, hidden ones too, so all six pages (~490 objects) moved on every frame
static lv_obj_t *s_set_park;
static lv_obj_t *m_group(lv_obj_t *pg, const char *header)
{
    if (header) {
        lv_obj_t *h = label(pg, &inter_semibold_16, SET_GRAY, header);
        lv_obj_set_width(h, M_CARD_W - 32);
        lv_obj_set_style_margin_top(h, 6, 0);
        lv_obj_set_style_margin_bottom(h, 6, 0);
    }
    lv_obj_t *g = lv_obj_create(pg);
    lv_obj_remove_style_all(g);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(g, M_CARD_W, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g, lv_color_hex(SET_CARD_BG), 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g, 24, 0);
    lv_obj_set_style_margin_bottom(g, 16, 0);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_COLUMN);
    s_m_grp = g;
    return g;
}
// the icon's coloured tile (iOS Settings colours), white glyph; 0xFFFFFD so the light theme keeps it white
static uint32_t m_tile_color(const char *sym)
{
    if (!strcmp(sym, LV_SYMBOL_WIFI)) return 0x0A84FF;
    if (!strcmp(sym, LV_SYMBOL_IMAGE) || !strcmp(sym, LV_SYMBOL_EYE_CLOSE)) return 0x5E5CE6;
    if (!strcmp(sym, LV_SYMBOL_VOLUME_MAX)) return 0xFF375F;
    if (!strcmp(sym, LV_SYMBOL_EYE_OPEN) || !strcmp(sym, LV_SYMBOL_PLUS)) return 0xFF9F0A;
    if (!strcmp(sym, LV_SYMBOL_AUDIO)) return 0xFF453A;
    if (!strcmp(sym, LV_SYMBOL_BELL)) return 0xFF9500;
    if (!strcmp(sym, LV_SYMBOL_LIST) || !strcmp(sym, LV_SYMBOL_BATTERY_FULL)) return 0x30D158;
    if (!strcmp(sym, LV_SYMBOL_CHARGE)) return 0xFF9F0A;
    if (!strcmp(sym, LV_SYMBOL_WARNING)) return 0xFF453A;   // the thermometer's place
    return 0x636366;   // Device, Mac, Card
}

static lv_obj_t *m_page(void)
{
    lv_obj_t *pg = lv_obj_create(s_set_scroll);
    lv_obj_remove_style_all(pg);
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(pg, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(pg, 466, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_m_grp = NULL;
    return pg;
}

static void m_back_cb(lv_event_t *e);
static void m_title(lv_obj_t *pg, const char *text, bool back)
{
    s_m_grp = NULL;
    lv_obj_t *h = lv_obj_create(pg);
    lv_obj_remove_style_all(h);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(h, 466, 64);
    lv_obj_set_style_margin_bottom(h, 14, 0);
    lv_obj_set_style_margin_top(h, 12, 0);   // clear of the status strip (17 Dec 2:04 PM)
    if (back) {   // back one level: chevron and title, one big target (ui_press, shared)
        ui_back_button(h, &inter_bold_28, 0xF2F2F2, text, m_back_cb, NULL, NULL);
        return;
    }
    lv_obj_t *t = label(h, &inter_bold_28, 0xF2F2F2, text);   // Inter, like everything else
    lv_obj_center(t);
}

static lv_obj_t *m_row(lv_obj_t *pg, const char *sym, const char *name, const char *sub)
{
    if (!s_m_grp) m_group(pg, NULL);   // a row outside a group opens one
    lv_obj_t *g = s_m_grp;
    bool first = lv_obj_get_child_count(g) == 0;
    lv_obj_t *r = lv_obj_create(g);
    lv_obj_remove_style_all(r);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(r, M_CARD_W, M_ROW_H);
    if (!first) {   // the hairline between rows
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(0x38383A), 0);
    }
    if (sym) {
        lv_obj_t *t = lv_obj_create(r);
        lv_obj_remove_style_all(t);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(t, M_TILE, M_TILE);
        lv_obj_set_style_radius(t, 9, 0);
        lv_obj_set_style_bg_color(t, lv_color_hex(m_tile_color(sym)), 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, M_PAD - 4, 0);
        lv_obj_t *ic = label(t, &lv_font_montserrat_20, 0xFFFFFD, sym);
        lv_obj_center(ic);
    }
    int x = M_PAD + (sym ? 46 : 0);
    lv_obj_t *l = label(r, &inter_regular_28, M_LABEL, name);   // Settings rows: Regular 28 (owner, 11 Dec 8:00)
    lv_obj_align(l, sub ? LV_ALIGN_TOP_LEFT : LV_ALIGN_LEFT_MID, x, sub ? 8 : 0);
    if (sub) {
        lv_obj_t *sl = label(r, &inter_semibold_16, M_SUB, sub);
        lv_obj_align(sl, LV_ALIGN_BOTTOM_LEFT, x, -7);
    }
    return r;
}

static lv_obj_t *m_value(lv_obj_t *r, const char *text, bool chevron)
{
    if (chevron) {
        lv_obj_t *c = label(r, &lv_font_montserrat_22, M_CHEV, LV_SYMBOL_RIGHT);
        lv_obj_align(c, LV_ALIGN_RIGHT_MID, -M_PAD, 0);
    }
    if (!text) return NULL;
    lv_obj_t *v = label(r, &inter_regular_28, M_VALUE, text);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, -M_PAD - (chevron ? 30 : 0), 0);
    return v;
}

static lv_obj_t *m_switch(lv_obj_t *r, bool on)
{
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 56, 32);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -M_PAD, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x39393D), 0);   // iOS: grey track off, green on, white knob
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x39393D), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x34C759), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xFFFFFD), LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xFFFFFD), LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);   // 22 px knob in the 28 px track
    lv_obj_set_style_anim_duration(sw, 120, 0);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, set_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    ui_micro_squish_switch(sw);   // the squishy knob and a Click (person, 17 Dec, #5)
    return sw;
}

// One of two, side by side in a row of its own (iOS's segmented control): both names always show and the
// one in use is raised. cb gets 0 or 1 as its user data; m_choice_set moves the raised part
#define M_CHOICE_W 386
#define M_CHOICE_H 52
static void m_choice_set(lv_obj_t *c, int on)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_t *h = lv_obj_get_child(c, i);
        lv_opa_t want = i == on ? LV_OPA_COVER : LV_OPA_TRANSP;
        if (lv_obj_get_style_bg_opa(h, 0) != want) lv_obj_set_style_bg_opa(h, want, 0);
    }
}
static lv_obj_t *m_choice(lv_obj_t *pg, const char *a, const char *b, int on, lv_event_cb_t cb)
{
    lv_obj_t *r = m_row(pg, NULL, "", NULL);
    lv_obj_t *c = box(r, M_CHOICE_W, M_CHOICE_H, 14, 0x39393D);
    lv_obj_add_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_center(c);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *h = box(c, M_CHOICE_W / 2 - 4, M_CHOICE_H - 8, 11, 0x626267);
        lv_obj_align(h, i ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, i ? -4 : 4, 0);
        lv_obj_add_flag(h, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(h, 8);
        lv_obj_center(label(h, &inter_semibold_22, M_LABEL, i ? b : a));
        lv_obj_add_event_cb(h, cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    m_choice_set(c, on);
    return c;
}

// a slider on its own line under its row, indented
static void m_slider(lv_obj_t *pg, pill_t *pl)
{
    lv_obj_t *r = lv_obj_create(s_m_grp ? s_m_grp : pg);   // in its row's card, under the row
    lv_obj_remove_style_all(r);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(r, M_CARD_W, 52);
    pill_build(r, pl);
    lv_obj_align(pl->track, LV_ALIGN_TOP_LEFT, M_PAD + 46, 4);
    lv_obj_set_style_bg_color(pl->track, lv_color_hex(0x3A3A3C), 0);   // iOS: dark track, white fill (blue in light)
    lv_obj_set_style_bg_color(pl->fill, lv_color_hex(0xFEFEFE), 0);
    lv_obj_set_ext_click_area(pl->track, 20);   // a finger 20 px off the bar still drives it (owner, 11 Dec 6:30)
}

static void m_show(int page)
{
    s_mp_cur = page;
    for (int k = 0; k < MP_COUNT; k++)
        if (s_mpage[k]) {
            if (k == page) {
                if (lv_obj_get_parent(s_mpage[k]) != s_set_scroll) lv_obj_set_parent(s_mpage[k], s_set_scroll);
                lv_obj_remove_flag(s_mpage[k], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(s_mpage[k], LV_OBJ_FLAG_HIDDEN);
                if (s_set_park && lv_obj_get_parent(s_mpage[k]) != s_set_park) lv_obj_set_parent(s_mpage[k], s_set_park);
            }
        }
    lv_obj_scroll_to_y(s_set_scroll, 0, LV_ANIM_OFF);
}
static void m_open_cb(lv_event_t *e)
{
    int page = (int)(intptr_t)lv_event_get_user_data(e);
    if (page < 0) { go(s_home, LV_SCR_LOAD_ANIM_NONE); m_show(MP_HOME); watch_open_list(); return; }
    m_show(page);
}
static void m_show_sound(void) { m_show(MP_SOUND); }
static void m_show_voice(void) { m_show(MP_VOICE); }
static int m_parent(void) { return s_mp_cur == MP_CHIME || s_mp_cur == MP_VOICE ? MP_SOUND : MP_HOME; }   // Chime and Voice sit in Sound & voice
static void m_back_cb(lv_event_t *e) { (void)e; m_show(m_parent()); }
// Swipe back follows the finger (owner, 17 Dec 4:36-4:37 PM; ui_page_follow_back, shared): the page
// it goes back to is drawn underneath, in the park (shown for the drag, laid out like the list).
static bool m_can_back(void) { return s_mp_cur != MP_HOME; }
static lv_obj_t *m_under(void)
{
    lv_obj_t *pg = s_mpage[m_parent()];
    lv_obj_remove_flag(s_set_park, LV_OBJ_FLAG_HIDDEN);
    if (lv_obj_get_parent(pg) != s_set_park) lv_obj_set_parent(pg, s_set_park);
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_HIDDEN);
    return s_set_park;
}
static void m_back_done(void) { lv_obj_add_flag(s_set_park, LV_OBJ_FLAG_HIDDEN); m_show(m_parent()); }
static void m_back_cancel(void)
{
    lv_obj_add_flag(s_mpage[m_parent()], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_set_park, LV_OBJ_FLAG_HIDDEN);
}
static const ui_back_t s_m_back = { m_can_back, m_under, m_back_done, m_back_cancel };
static void m_gesture_cb(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) m_show(m_parent());   // back
}
static lv_obj_t *m_link(lv_obj_t *pg, const char *sym, const char *name, int page)
{
    lv_obj_t *r = m_row(pg, sym, name, NULL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, m_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)page);
    ui_press_click(r);   // Settings rows Click too (owner, 16 Dec 10:21 PM); they're too wide for the touch-wide hook
    m_value(r, NULL, true);
    return r;
}

// The first open of Settings drew every one of its rows for the first time, mid-slide (19 Dec,
// owner: "the first tap on Settings janks, the second is smooth"). Once, at idle after boot, the
// whole panel is drawn off screen into a throwaway PSRAM picture (lv_snapshot), so the slide's first
// frame finds everything ready, like the second open. Skipped if Settings is already up.
#define SETTINGS_WARM_L8_KB   230   // L8 is 212 KB
static lv_color_format_t settings_warm_format(size_t blk)
{
    if (blk >= SETTINGS_WARM_FULL_KB * 1024) return LV_COLOR_FORMAT_RGB565;
    if (blk >= SETTINGS_WARM_L8_KB * 1024) return LV_COLOR_FORMAT_L8;
    return LV_COLOR_FORMAT_UNKNOWN;
}
static void settings_warm(lv_timer_t *t)
{
    (void)t;
    if (!s_settings || s_settings_warm || s_panel == s_settings) return;
    int64_t t0 = esp_timer_get_time();
    // the picture is thrown away: only the drawing matters. Full colour when PSRAM has a 450 KB block,
    // else one byte a pixel (the same rows drawn, half the room), else skipped, not failed (memory audit 19 Dec)
    size_t blk = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    lv_color_format_t cf = settings_warm_format(blk);
    if (cf == LV_COLOR_FORMAT_UNKNOWN) { use_log("settings warm: skipped, PSRAM largest block %u KB", (unsigned)(blk / 1024)); return; }
    lv_draw_buf_t *b = lv_snapshot_take(s_settings, cf);
    if (!b) { use_log("settings warm: no room for the picture"); return; }
    lv_draw_buf_destroy(b);
    s_settings_warm = true;
    use_log("settings warm: %d ms", (int)((esp_timer_get_time() - t0) / 1000));
}

// Messages built ahead the same way (owner, 19 Dec 2:28 PM: "Can we use that approach to messages as well?"):
// its first open after boot read the history from the SD card, made every row and drew them all for the
// first time mid-slide (first frame 1022 ms, 7.7 fps, 14:14). At idle, after Settings' warm, the history
// is read and its rows made, then the newest screenful drawn once off screen, so the first open is like
// the second. Skipped while Messages is out or the pal is talking.
#define CHAT_WARM_MS (SETTINGS_WARM_MS + 5000)
static bool s_chat_warm;
static void chat_warm(lv_timer_t *t)
{
    (void)t;
    if (s_chat_warm || !s_chat_sheet || !s_chat_list) return;
    // (a camera video too: 20 Dec 6:54 PM the history held the screen ~1 s and the clip never started)
    if (!lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN) || talk_busy() || cam_alert_showing()) {   // busy: try again in a minute
        lv_timer_set_repeat_count(lv_timer_create(chat_warm, 60000, NULL), 1);
        return;
    }
    int64_t t0 = esp_timer_get_time();
    chat_restore_once();   // the history and its rows, now instead of at the first pull
    int64_t t1 = esp_timer_get_time();
    scroll_newest();
    size_t blk = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    lv_color_format_t cf = settings_warm_format(blk);
    lv_draw_buf_t *b = cf == LV_COLOR_FORMAT_UNKNOWN ? NULL : lv_snapshot_take(s_chat_sheet, cf);
    if (b) lv_draw_buf_destroy(b);
    s_chat_warm = true;
    use_log("messages warm: %d rows, history %d ms, drawn %s in %d ms", (int)lv_obj_get_child_count(s_chat_list),
            (int)((t1 - t0) / 1000), b ? "once" : "skipped (PSRAM)", (int)((esp_timer_get_time() - t1) / 1000));
}

static volatile int s_card_n = -1;   // the card's recordings for the Mac (nav_card_count_poll)

static void build_settings(void)
{
    s_settings = new_screen();
    lv_obj_set_style_bg_color(s_settings, lv_color_black(), 0);
    s_set_scroll = lv_obj_create(s_settings);
    lv_obj_remove_style_all(s_set_scroll);
    lv_obj_set_size(s_set_scroll, 466, 466);   // to the bottom edge (17 Dec 11:29 AM); the close strip sits over its bottom
    lv_obj_set_pos(s_set_scroll, 0, 0);
    lv_obj_set_flex_flow(s_set_scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_set_scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_set_scroll, UI_SHEET_TOP, 0);   // below the grab bar
    lv_obj_set_style_pad_bottom(s_set_scroll, 70, 0);
    lv_obj_add_flag(s_set_scroll, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    ui_page_follow_back(s_set_scroll, &s_m_back);   // stretches with the finger, even a short page; swipe back follows it (ui_drag)
    lv_obj_remove_flag(s_set_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(s_set_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_set_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_set_scroll, set_scroll_cb, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(s_set_scroll, m_gesture_cb, LV_EVENT_GESTURE, NULL);
    s_set_park = lv_obj_create(s_settings);   // hidden: the pages not shown
    lv_obj_remove_style_all(s_set_park);
    lv_obj_add_flag(s_set_park, LV_OBJ_FLAG_HIDDEN);
    // shown only under a swipe back, with the page it goes back to laid out as in the list
    lv_obj_set_size(s_set_park, 466, 466);
    lv_obj_set_flex_flow(s_set_park, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_set_park, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_set_park, UI_SHEET_TOP, 0);
    lv_obj_remove_flag(s_set_park, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_background(s_set_park);   // behind the list
    lv_obj_t *r;

    // SETTINGS: the sections
    lv_obj_t *pg = s_mpage[MP_HOME] = m_page();
    m_title(pg, "Settings", false);
    // most-used first: Connectivity moved down to lead Battery and Device (owner, 19 Dec 7:50 AM)
    m_link(pg, LV_SYMBOL_IMAGE, "Appearance", MP_LOOK);
    m_link(pg, LV_SYMBOL_VOLUME_MAX, "Sound & voice", MP_SOUND);
    m_group(pg, NULL);
    m_link(pg, LV_SYMBOL_WIFI, "Connectivity", MP_CONN);
    r = m_link(pg, LV_SYMBOL_BATTERY_FULL, "Battery", MP_BATT);
    s_bat_root = m_value(r, "", false);
    lv_obj_align(s_bat_root, LV_ALIGN_RIGHT_MID, -M_PAD - 30, 0);   // left of the chevron
    m_link(pg, LV_SYMBOL_SETTINGS, "Device", MP_DEVICE);

    // CONNECTIVITY
    pg = s_mpage[MP_CONN] = m_page();
    m_title(pg, "Connectivity", true);
    r = m_row(pg, LV_SYMBOL_WIFI, "Wi-Fi", NULL);
    s_set_wifiname = m_value(r, "", false);
    r = m_row(pg, LV_SYMBOL_DRIVE, "Mac", "Asks, drafts, sync");
    s_set_macval = m_value(r, "", false);

    // APPEARANCE
    pg = s_mpage[MP_LOOK] = m_page();
    m_title(pg, "Appearance", true);
    r = m_row(pg, LV_SYMBOL_IMAGE, "Brightness", NULL);
    {
        nvs_handle_t n;
        uint8_t v = 100;
        if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "bright", &v); nvs_close(n); }
        s_bright_pill.pct = v < BRIGHT_MIN ? BRIGHT_MIN : v > 100 ? 100 : v;
        char bt[8];
        snprintf(bt, sizeof(bt), "%d%%", s_bright_pill.pct);
        s_bright_val = m_value(r, bt, false);
        s_bright_pill.apply = bright_apply;
        m_slider(pg, &s_bright_pill);
    }
    m_group(pg, "DISPLAY");
    r = m_row(pg, LV_SYMBOL_EYE_CLOSE, "Dark mode", NULL);
    s_set_dark = m_switch(r, !s_light);
    // Home screen: Pals (today's home) or Watch (home_watch.c; owner approved 18 Dec 8:37 PM). The
    // same choice rows as Chime: the name, the green check on the left; a tap applies it at once.
    m_group(pg, "HOME SCREEN");
    for (int i = 0; i < 2; i++) {
        r = m_row(pg, NULL, i ? "Watch" : "Characters", NULL);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, home_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        ui_press_click(r);
        lv_obj_t *nm = lv_obj_get_child(r, 0);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, M_PAD + 46, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(M_VALUE), 0);
        s_home_check[i] = label(r, &lv_font_montserrat_22, 0x34C759, LV_SYMBOL_OK);
        lv_obj_align(s_home_check[i], LV_ALIGN_LEFT_MID, M_PAD + 6, 0);
    }
    home_checks_show();
    // UI: the same choice rows; Classic is today's, unchanged. "UI v2" was Voice strip (beta) (owner,
    // 19 Dec 12:49 PM: the name only; NVS chat_style and its values are unchanged, so the choice survives)
    m_group(pg, "UI");
    for (int i = 0; i < 2; i++) {
        r = m_row(pg, NULL, i ? "UI v2" : "Classic", NULL);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, vchat_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        ui_press_click(r);
        lv_obj_t *nm = lv_obj_get_child(r, 0);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, M_PAD + 46, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(M_VALUE), 0);
        s_vchat_check[i] = label(r, &lv_font_montserrat_22, 0x34C759, LV_SYMBOL_OK);
        lv_obj_align(s_vchat_check[i], LV_ALIGN_LEFT_MID, M_PAD + 6, 0);
    }
    vchat_checks_show();

    // SOUND & VOICE
    pg = s_mpage[MP_SOUND] = m_page();
    m_title(pg, "Sound & voice", true);
#if NAV_SPEAKER
    {
        lv_obj_t *vr = m_row(pg, LV_SYMBOL_VOLUME_MAX, "Volume", NULL);
        char vt[8];
        snprintf(vt, sizeof(vt), "%d%%", audio_volume());
        s_vol_val = m_value(vr, vt, false);
    }
    s_vol_pill.pct = audio_volume();
    s_vol_pill.apply = vol_apply;
    m_slider(pg, &s_vol_pill);
    // no read-aloud switch: answers are always spoken, and Silent is the one mute
    // (owner, 15 Dec 5:59 PM: it was off, so no voice was heard while testing)
    m_group(pg, "SPEAKER");
    r = m_row(pg, LV_SYMBOL_PLUS, "Boost", "Louder than max");
    s_set_boost = m_switch(r, audio_boost());
    r = m_row(pg, LV_SYMBOL_BELL, "Chime", NULL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, m_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)MP_CHIME);   // its own page (owner, 11 Dec)
    ui_press_click(r);
    s_set_chime = m_value(r, audio_chime_name(audio_chime_style()), true);
    lv_obj_t *cp = s_mpage[MP_CHIME] = m_page();
    m_title(cp, "Chime", true);
    for (int i = 0; i < CHIME_ROWS; i++) {   // the same rows as the voices: name, green check on the left
        r = m_row(cp, NULL, audio_chime_name(s_chime_order[i]), NULL);
        s_chime_row[i] = r;
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, chime_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *nm = s_chime_name[i] = lv_obj_get_child(r, 0);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, M_PAD + 46, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(M_VALUE), 0);
        s_chime_check[i] = label(r, &lv_font_montserrat_22, 0x34C759, LV_SYMBOL_OK);
        lv_obj_align(s_chime_check[i], LV_ALIGN_LEFT_MID, M_PAD + 6, 0);
        s_chime_busy[i] = lv_obj_create(r);   // the same busy sign as a voice row
        lv_obj_remove_style_all(s_chime_busy[i]);
        lv_obj_remove_flag(s_chime_busy[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_chime_busy[i], 40, 24);
        lv_obj_add_flag(s_chime_busy[i], LV_OBJ_FLAG_HIDDEN);
    }
    chimes_show();
#endif
    m_group(pg, "VOICE");
    r = m_row(pg, LV_SYMBOL_AUDIO, "Voice", NULL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, voice_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    ui_press_click(r);
    s_voice_val = m_value(r, "", true);
    // no Replies-in-chat switch: replies always open in chat (owner, 19 Dec 7:51 AM)
#if CONFIG_PUFFS_WAKE_WORD
    // tap to step through Hey Puffs, Hey Muse and Off (Hey Puffs only once its model is on the card)
    r = m_row(pg, LV_SYMBOL_BELL, "Wake word", "Always, down to 10% battery");
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, wake_row_cb, LV_EVENT_CLICKED, NULL);
    ui_press_click(r);
    s_set_wake = m_value(r, wake_word_name(), true);
#endif
    // (the list is fetched once Settings is open and Wi-Fi is up: at build time
    // the network isn't started yet, and asking then crashed at boot, 9 Dec)
    // Settings > Sound & voice > Voice: its own page, the same rows as Chime (owner, 19 Dec 7:50 AM)
    lv_obj_t *vp = s_mpage[MP_VOICE] = m_page();
    m_title(vp, "Voice", true);
#if CONFIG_PUFFS_LIVE_VOICE
    // two voices to pick from, not one to switch on (owner, 21 Dec 11:12 AM)
    s_voice_pick = m_choice(vp, "Mac + Claude", "GPT", voices_gpt(), voice_side_cb);
    s_voice_say = label(vp, &inter_semibold_16, M_SUB, "");
    lv_obj_set_width(s_voice_say, M_CARD_W - 60);
    lv_obj_set_style_text_align(s_voice_say, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *vg = m_group(vp, "MAC VOICES");
    s_voice_head = lv_obj_get_child(vp, lv_obj_get_index(vg) - 1);
#endif
    for (int i = 0; i < VOICE_ROWS; i++) {
        r = m_row(vp, NULL, "", NULL);
        s_voice_sep[i] = r;   // (no separators in this style: the row stands in)
        s_voice_row[i] = r;
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, voice_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_voice_name[i] = lv_obj_get_child(r, 0);
        lv_obj_align(s_voice_name[i], LV_ALIGN_LEFT_MID, M_PAD + 46, 0);
        lv_obj_set_style_text_color(s_voice_name[i], lv_color_hex(M_VALUE), 0);
        // the check sits left, where the icons are: on the right it fell
        // outside the round screen on the lower rows (owner, 9 Dec)
        s_voice_check[i] = label(r, &lv_font_montserrat_22, 0x34C759, LV_SYMBOL_OK);
        lv_obj_align(s_voice_check[i], LV_ALIGN_LEFT_MID, M_PAD + 6, 0);
        s_voice_busy[i] = lv_obj_create(r);
        lv_obj_remove_style_all(s_voice_busy[i]);
        lv_obj_remove_flag(s_voice_busy[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_voice_busy[i], 40, 24);
        lv_obj_add_flag(s_voice_busy[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN);
    }

    // DEVICE
    pg = s_mpage[MP_DEVICE] = m_page();
    m_title(pg, "Device", true);
#ifdef CONFIG_PUFFS_ALWAYS_ON   // gone with always-on listening (owner, 17 Dec)
    m_group(pg, "RECORDING");
    r = m_row(pg, LV_SYMBOL_AUDIO, "Always on", "Record everything to the vault");
    s_set_rec = m_switch(r, CONFIG_PUFFS_MILESTONE >= 3 && audio_ambient_enabled());
#endif
    static const char *names[SET_ROWS] = { "Wi-Fi", "Battery", "Mac", "Card" };
    static const char *syms[SET_ROWS] = { LV_SYMBOL_WIFI, LV_SYMBOL_BATTERY_FULL, LV_SYMBOL_DRIVE, LV_SYMBOL_SD_CARD };
    m_group(pg, "STATUS");
    for (int i = 0; i < SET_ROWS; i++) {
        r = m_row(pg, syms[i], names[i], NULL);
        s_set_val[i] = m_value(r, "", false);
    }

    // BATTERY: the charge large, then the readings (the background task makes them, settings_tick shows them)
    pg = s_mpage[MP_BATT] = m_page();
    m_title(pg, "Battery", true);
    {
        lv_obj_t *g = m_group(pg, NULL);
        lv_obj_t *h = lv_obj_create(g);
        lv_obj_remove_style_all(h);
        lv_obj_remove_flag(h, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_set_size(h, M_CARD_W, 92);
        s_bat_pct = label(h, &lv_font_montserrat_48, 0xF2F2F2, "--");
        lv_obj_align(s_bat_pct, LV_ALIGN_LEFT_MID, M_PAD, 0);
        lv_obj_t *track = box(h, BAT_BAR_W, 16, 8, 0x3A3A3C);
        lv_obj_align(track, LV_ALIGN_TOP_RIGHT, -M_PAD, 24);
        s_bat_fill = box(track, 0, 16, 8, 0x30D158);
        lv_obj_align(s_bat_fill, LV_ALIGN_LEFT_MID, 0, 0);
        s_bat_state = label(h, &inter_semibold_16, 0x30D158, "");
        lv_obj_align(s_bat_state, LV_ALIGN_TOP_RIGHT, -M_PAD, 50);
        lv_obj_set_width(s_bat_state, BAT_BAR_W);
    }
    m_group(pg, "BATTERY");
    s_bat_mv = m_value(m_row(pg, LV_SYMBOL_BATTERY_FULL, "Voltage", NULL), "", false);
    s_bat_stop = m_value(m_row(pg, LV_SYMBOL_CHARGE, "Charging stops at", NULL), "", false);
    m_group(pg, "USB");
    s_bat_usb = m_value(m_row(pg, LV_SYMBOL_USB, "USB power", NULL), "", false);
    s_bat_ma = m_value(m_row(pg, LV_SYMBOL_CHARGE, "Charge current", "Limit we set, not measured"), "", false);
    m_group(pg, "TEMPERATURE");
    s_bat_temp = m_value(m_row(pg, LV_SYMBOL_WARNING, "Charger chip", "The battery has no thermometer"), "", false);

    m_show(MP_HOME);
    // no bar at the bottom: a pull down closes it (owner 20 Dec 4:27 PM: "Ditto for settings")
}

static void battery_page_show(const power_detail_t *d)
{
    if (!d->fresh || !s_bat_pct) return;
    const power_status_t *p = &d->st;
    bool known = p->battery && p->percent >= 0;
    if (known) set_fmt_if_changed(s_bat_root, "%d%%", p->percent);
    else set_if_changed(s_bat_root, p->battery ? "?" : "None");
    if (s_mp_cur != MP_BATT) return;   // the page's own labels only while it shows
    if (known) set_fmt_if_changed(s_bat_pct, "%d%%", p->percent); else set_if_changed(s_bat_pct, "--");
    lv_obj_set_width(s_bat_fill, known ? BAT_BAR_W * p->percent / 100 : 0);
    static const char *phase[] = { "Charging \xE2\x80\xA2 trickle", "Charging \xE2\x80\xA2 starting", "Charging \xE2\x80\xA2 fast",
                                   "Charging \xE2\x80\xA2 topping off", "Full", "Not charging" };
    set_if_changed(s_bat_state, !p->usb ? "On battery" : d->phase >= 0 && d->phase <= 5 ? phase[d->phase] : "Plugged in");
    if (p->battery_mv > 0) set_fmt_if_changed(s_bat_mv, "%d.%02d V", p->battery_mv / 1000, p->battery_mv % 1000 / 10);
    else set_if_changed(s_bat_mv, "--");
    set_fmt_if_changed(s_bat_stop, "%d.%02d V", d->stop_mv / 1000, d->stop_mv % 1000 / 10);
    if (p->usb && p->usb_mv > 0) set_fmt_if_changed(s_bat_usb, "%d.%02d V", p->usb_mv / 1000, p->usb_mv % 1000 / 10);
    else set_if_changed(s_bat_usb, "Unplugged");
    set_fmt_if_changed(s_bat_ma, "%d mA", d->charge_ma);
    if (d->die_c10 != POWER_NO_TEMP) set_fmt_if_changed(s_bat_temp, "%d \xC2\xB0" "C", (d->die_c10 + (d->die_c10 >= 0 ? 5 : -5)) / 10);
    else set_if_changed(s_bat_temp, "--");
}

static void settings_tick(void)
{
    static int64_t last;
    int64_t now = esp_timer_get_time() / 1000;
#if NAV_SPEAKER
    if (s_chime_wait_from && (audio_chime_played_at() >= s_chime_wait_from || now - s_chime_wait_from > 10000)) {
        // it's playing (or can't, muted): the dots go and the check comes. No green
        // wave beside the name (owner, 11 Dec 7:38)
        bool played = audio_chime_played_at() >= s_chime_wait_from;
        int i = s_chime_wait_row;
        s_chime_wait_from = 0;
        s_chime_wait_row = -1;
        for (int k = 0; k < CHIME_ROWS; k++)
            row_busy_set(s_chime_busy[k], s_chime_name[k], &s_chime_busy_kind[k], 0);
        (void)played; (void)i;
        chimes_show();
    }
    if (s_chime_playing_until && now > s_chime_playing_until) {   // the chime has played: the wave goes
        s_chime_playing_until = 0;
        for (int k = 0; k < CHIME_ROWS; k++) row_busy_set(s_chime_busy[k], s_chime_name[k], &s_chime_busy_kind[k], 0);
    }
#endif
    if (s_voice_val && (vlist_cur() != s_voice_shown || voices_gpt_rev() != s_voice_rev ||
        vlist_phase() * 16 + vlist_pending() + (*voices_failed() ? 8 : 0) != s_voice_phase_shown ||
        (vlist_count() &&
        lv_obj_has_flag(s_voice_row[0], LV_OBJ_FLAG_HIDDEN)))) voices_show();   // a pick or the list just landed
    if (now - last < 1000) return;   // once a second is plenty
    last = now;
    if (s_voice_val) {
        static int64_t asked;
#if CONFIG_PUFFS_MILESTONE >= 5
        if (!voices_count() && sync_connected() && now - asked > 5000) { asked = now; voices_refresh(); }
#endif
        voices_show();
    }
    // the switches follow the real state (the power button can change recording)
    if (lv_obj_has_state(s_set_dark, LV_STATE_CHECKED) == s_light) {
        if (s_light) lv_obj_remove_state(s_set_dark, LV_STATE_CHECKED); else lv_obj_add_state(s_set_dark, LV_STATE_CHECKED);
    }
    bool aon = CONFIG_PUFFS_MILESTONE >= 3 && audio_ambient_enabled();
    if (s_set_rec && lv_obj_has_state(s_set_rec, LV_STATE_CHECKED) != aon) {
        if (aon) lv_obj_add_state(s_set_rec, LV_STATE_CHECKED); else lv_obj_remove_state(s_set_rec, LV_STATE_CHECKED);
    }
    power_detail_watch();   // readings once a second while Settings is open, made off this task
    power_detail_t pd = power_detail();
    power_status_t p = pd.st;
    if (!pd.fresh) set_if_changed(s_set_val[SET_BATT], "");
    else if (p.battery && p.percent >= 0) set_fmt_if_changed(s_set_val[SET_BATT], "%d%%%s", p.percent, p.charging ? " - Charging" : "");
    else set_if_changed(s_set_val[SET_BATT], p.battery ? "?" : "No battery");
    battery_page_show(&pd);
#if CONFIG_PUFFS_MILESTONE < 4
    set_if_changed(s_set_val[SET_WIFI], "Off");
    set_if_changed(s_set_val[SET_MAC], "Off");
#else
    set_if_changed(s_set_val[SET_WIFI], sync_connected() ? "Connected" : sync_enabled() ? "Connecting…" : "Off");
#if CONFIG_PUFFS_MILESTONE >= 5
    set_if_changed(s_set_val[SET_MAC], mac_online() ? "Online" : "Not found");
#else
    set_if_changed(s_set_val[SET_MAC], sync_connected() ? "When plugged in" : "Off");
#endif
#endif
    set_if_changed(s_set_macval, lv_label_get_text(s_set_val[SET_MAC]));
    {   // the network's name (the keychain knows it; nothing secret)
        wifi_ap_record_t ap;
        if (sync_connected() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) set_fmt_if_changed(s_set_wifiname, "%.20s", (char *)ap.ssid);
        else set_if_changed(s_set_wifiname, lv_label_get_text(s_set_val[SET_WIFI]));
    }
    // The card's recordings: counting them reads the card's folder and took up to half a second. Under the
    // display lock it stalled the Settings scroll and slide (17 Dec 4:36 PM), and still froze Settings' first
    // frame for ~0.5 s (screen pass, 19 Dec: 507 and 569 ms). Now counted in main's loop, off the display
    // lock (nav_card_count_poll); this only shows the number.
    (void)now;
    int card_n = s_card_n;
    if (!storage_ready()) set_if_changed(s_set_val[SET_CARD], "No card");
    else if (card_n > 0) set_fmt_if_changed(s_set_val[SET_CARD], "%d recording%s for the Mac", card_n, card_n == 1 ? "" : "s");
    else if (card_n == 0) set_if_changed(s_set_val[SET_CARD], "Ready");
}

// main's loop (no display lock): the card's recordings counted once at start, then every 30 s while
// Settings is up
void nav_card_count_poll(int64_t now_ms)
{
    static int64_t at;
    if (!storage_ready()) { s_card_n = -1; return; }
    if (s_card_n >= 0 && !(s_panel == s_settings && now_ms - at > 30000)) return;
    at = now_ms;
    s_card_n = storage_count_inbox();
}

// --------------------------------------------------------------- gestures

// Notetaker closes like an iPhone app: drag up from the bottom and the card
// follows the finger; past a third of the way it slides off, else snaps back.
static void notes_slide_back(void) { if (s_panel) panel_slide(s_panel, 0, false); }
static void notes_drag_cb(lv_event_t *e)
{
    static bool active;
    static ui_drag_t g;
    static int32_t x0;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        // Apps closes by pulling down from anywhere; other panels by swiping up from the bottom
        // (with the app grid scrolled down, the drag is the grid's own scroll)
        // (owner, 19 Dec 3:39 PM: a scroll near the bottom closed Settings): only from the bottom edge band
        // every other app: a pull down anywhere (pull_down_tick); the bottom edge's swipe up is gone (owner 20 Dec 12:35 PM)
        active = s_panel == s_apps && !(s_apps_grid && lv_obj_get_scroll_y(s_apps_grid) > 0);
        ui_drag_begin(&g, p.y);
        x0 = p.x;
        if (active && s_panel) gp_spring_stop(s_panel);   // the pal is uncovered only once it moves
        else active = false;
        break;
    case LV_EVENT_PRESSING:
        // the panel can close under a held finger (17 Dec 7:34 PM crash: translate_y on NULL)
        if (active && !s_panel) active = false;
        if (active) {
            int32_t dy = ui_drag_move(&g, p.y);
            // a real drag (not a tap on a button down here): show the pal underneath
            if ((s_panel == s_apps ? dy : -dy) > 6) {
                if (s_panel == s_pals) pal_live_stop();
                avatar_cover(false);
            }
            if (s_panel == s_apps) lv_obj_set_style_translate_y(s_panel, dy > 0 ? dy : 0, 0);
            else lv_obj_set_style_translate_y(s_panel, dy < 0 ? dy : 0, 0);
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (active && !s_panel) active = false;
        if (active) {
            // project the flick: a quick one closes even from a short drag
            int go_dir = ui_drag_release(&g, p.y, 466, 0);   // past half the screen, flick included
            s_release_v = ui_drag_velocity(&g);
            (void)x0;
            if (go_dir == 1) go(s_home, LV_SCR_LOAD_ANIM_NONE);
            else notes_slide_back();
        }
        active = false;
        break;
    default:
        break;
    }
}

// ---- Pull down closes every app (owner 20 Dec 12:29-12:35 PM: "all surfaces come up and then they can all be swiped
// down ... alerts is the only difference"). One place for every panel on home's screen (Settings and its pages,
// Haptics, Cameras, Guide, Pals, Notes): the drawer keeps its own (notes_drag_cb), Music has its own pull
// (music_pull_home), and the camera player over an app its own swipes. Read from the pointer each tick, so a list
// or a button under the finger needn't pass the drag on. A press that starts with no scrolled list under it and
// goes down (more down than sideways) takes the app: it follows the finger 1:1, leaves past half the screen or on
// a flick (ui_drag_past_half), else springs back. A list scrolled down scrolls; once at its top, a new pull closes.
//
// Messages is the one surface that isn't a panel (the chat sheet, s_v[SHEET_CHAT]), and its list is bottom-anchored:
// it opens on the newest message, so a pull down on the bubbles means "show me older ones" and the list is almost
// never at its top. Top edge only (owner's pick, 20 Dec 1:07 PM, option a): a pull that starts in the top band
// (y < PD_CHAT_BAND: the pill and the faded strip above the first bubble) closes Messages; a pull on the bubbles
// always scrolls the history, even at the oldest message or in a short chat. The close is the
// chat's own spring (settle_v) and marks s_chat_swiped, so the ask is cancelled as the swipe up did (main.c).
// Easier (owner 20 Dec 3:24 PM: "still a bit hard to drag down messages"; the log showed runs of spring-backs, pulls
// that let go short of half): the band takes the pill and the title area, and Messages closes past a third (a flick
// projected past a third counts too). Messages only: every other app keeps past half.
#define PD_CHAT_BAND 110
#define PD_CHAT_CLOSE_FRAC 3
static struct { int mode; lv_point_t p0; ui_drag_t g; lv_obj_t *panel, *scroller; bool top, chat; } s_pd;   // mode: 0 up, 1 deciding, 2 ours, -1 not ours
bool nav_pull_down_on(void) { return s_pd.mode == 2; }   // whichever takes the finger first keeps it (ui_pager.c)
static bool pd_chat_ok(void)
{
    return !s_panel && s_v[SHEET_CHAT] >= 0.999f && !gp_spring_running(&s_v[SHEET_CHAT]) && !gp_spring_running(&s_pop) &&
           s_drag != DRAG_CHAT && !cam_alert_showing() && !watch_active();
}
static bool pd_panel_ok(void)
{
    return s_panel && s_panel != s_apps && s_panel != s_music && !lv_obj_has_flag(s_panel, LV_OBJ_FLAG_HIDDEN) &&
           !gp_spring_running(s_panel) && !cam_alert_showing() && s_v[SHEET_TRAY] <= 0 && s_v[SHEET_CHAT] <= 0;
}
static void pd_find_scroller(lv_point_t p)   // the scrolling list under the finger, and whether it's at its top
{
    s_pd.scroller = NULL;
    s_pd.top = true;
    for (lv_obj_t *o = lv_indev_search_obj(s_pd.panel, &p); o && o != lv_obj_get_parent(s_pd.panel); o = lv_obj_get_parent(o)) {
        if (lv_obj_has_flag(o, UI_DRAG_OWN_VERTICAL)) { s_pd.top = false; return; }   // its own drags (the feel pad)
        if (s_pd.scroller) continue;
        if (!lv_obj_has_flag(o, LV_OBJ_FLAG_SCROLLABLE) || (lv_obj_get_scroll_top(o) <= 0 && lv_obj_get_scroll_bottom(o) <= 0)) continue;
        s_pd.scroller = o;
        s_pd.top = lv_obj_get_scroll_y(o) <= 0;
    }
}
static void pd_release(void)
{
    lv_obj_t *p = s_pd.panel;
    float v = ui_drag_velocity(&s_pd.g);
    int32_t dy = s_pd.g.d > 0 ? s_pd.g.d : 0;
    if (s_pd.chat) {   // Messages: its own spring, the same rule
        bool gone = ui_drag_past_half((float)dy, v, 2.0f * 466 / PD_CHAT_CLOSE_FRAC);   // past a third (half of 2/3)
        use_log("messages pull: from y %d, %d px, %.2f px/ms: %s", (int)s_pd.p0.y, (int)dy, (double)v, gone ? "closed" : "sprang back");
        if (gone) { s_chat_swiped = true; ESP_LOGI("nav", "messages: pulled down: home"); }
        s_last_was_drag = true;
        settle_v(SHEET_CHAT, !gone, -v);
        return;
    }
    if (!p || s_panel != p) return;
    if (ui_drag_past_half((float)dy, v, 466)) {
        ESP_LOGI("nav", "pulled down: home");
        s_release_v = v;
        go(s_home, LV_SCR_LOAD_ANIM_NONE);
    } else {
        notes_slide_back();
    }
}
static void pull_down_tick(lv_timer_t *t)
{
    (void)t;
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in) return;
    bool pressed = lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
    if (!pressed) {
        if (s_pd.mode == 2) pd_release();
        s_pd.mode = 0;
        return;
    }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (s_pd.mode == 0) {
        s_pd.chat = pd_chat_ok();
        if (!s_pd.chat && !pd_panel_ok()) { s_pd.mode = -1; return; }
        // a panel: only a press on it on the active screen, nothing on the top layer over it (1605a8e). Messages'
        // sheet is on s_home itself, checked by pd_chat_ok
        if (!s_pd.chat) {
            lv_obj_t *over = lv_indev_search_obj(lv_layer_top(), &p);
            if (lv_obj_get_screen(s_panel) != lv_screen_active() || (over && over != lv_layer_top())) { s_pd.mode = -1; return; }
        }
        s_pd.mode = 1;
        // where the finger landed, not where this tick first saw it: a quick pull from the very top is caught by the
        // top band, and every app measures it from the same place (owner 20 Dec 1:49 PM: Messages "inconsistent")
        if (!ui_fps_down_point(&s_pd.p0)) s_pd.p0 = p;
        s_pd.panel = s_pd.chat ? s_chat_sheet : s_panel;
        pd_find_scroller(s_pd.p0);
        if (s_pd.chat) {   // Messages: the top band only; the bubbles always scroll
            if (s_pd.p0.y >= PD_CHAT_BAND) { s_pd.mode = -1; return; }
            s_pd.scroller = NULL;
            s_pd.top = true;
        }
        return;
    }
    if (s_pd.mode == 1) {
        int dx = p.x - s_pd.p0.x, dy = p.y - s_pd.p0.y;
        if (LV_ABS(dx) < 8 && LV_ABS(dy) < 8) return;   // still a tap (LVGL's own scroll starts at 10)
        bool top = s_pd.top && (!s_pd.scroller || lv_obj_get_scroll_y(s_pd.scroller) <= 0);   // false on a feel pad too
        bool still = s_pd.chat ? pd_chat_ok() : s_panel == s_pd.panel;
        if (dy <= 0 || dy <= LV_ABS(dx) || !top || !still || ui_pager_dragging()) { s_pd.mode = -1; return; }
        s_pd.mode = 2;
        ui_press_cancel();               // the row or button under the finger: no press, no click
        lv_indev_reset(in, NULL);        // no list scroll, no gesture under it
        lv_indev_wait_release(in);
        if (s_pd.scroller && lv_obj_get_scroll_y(s_pd.scroller) < 0) lv_obj_scroll_to_y(s_pd.scroller, 0, LV_ANIM_OFF);   // an elastic start: back
        ui_drag_begin(&s_pd.g, s_pd.p0.y);
        if (s_pd.chat) {
            chat_touched();
            sheet_meas_begin(SHEET_CHAT);   // "sheet messages ... close" lines, as before
        } else {
            gp_spring_stop(s_pd.panel);
            if (s_pd.panel == s_pals) pal_live_stop();
        }
    }
    // only a pull this tick took (mode 2). A press it turned down (-1) is left alone till it lifts: it used to fall
    // through here and move whatever s_pd last held, or NULL before the first pull since boot (20 Dec 13:09 panics,
    // cause 28 at 0x30 in lv_obj_set_style_translate_y from here)
    if (s_pd.mode != 2) return;
    int32_t dy = ui_drag_move(&s_pd.g, p.y);
    if (s_pd.chat) {   // 1:1, the pal under it
        // something else took Messages mid-pull (an app opened over it, a tile's spring): leave it to that, never
        // drag it back. pd_release only runs for mode 2, so the let-go is left alone too
        if (s_panel || gp_spring_running(&s_v[SHEET_CHAT])) {
            use_log("messages pull: from y %d, %d px: taken over (%s)", (int)s_pd.p0.y, (int)dy, s_panel ? "an app" : "a spring");
            s_pd.mode = -1;
            return;
        }
        apply_sheet(SHEET_CHAT, 1.0f - (dy > 0 ? dy : 0) / SHEET_D);
        return;
    }
    if (!s_pd.panel || s_panel != s_pd.panel) { s_pd.mode = -1; return; }   // never a NULL or a panel that went
    if (dy > 6) avatar_cover(false);   // a real drag: the pal shows underneath
    lv_obj_set_style_translate_y(s_pd.panel, dy > 0 ? dy : 0, 0);
}


// ------------------------------------------------------------- status bar
//
// On the Apps page (home stays clean): Wi-Fi strength, the time, battery.
static lv_obj_t *s_sb, *s_sb_wifi, *s_sb_time, *s_sb_batt, *s_sb_pct;

static void build_status_bar(void)
{
    s_sb = box(s_apps_grid ? s_apps_grid : s_apps, 320, 48, 0, 0x000000);   // scrolls with the drawer
    at(s_sb, 233, 66);   // big and readable (owner): 36 px, up from 28
    lv_obj_set_flex_flow(s_sb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_sb, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_sb, 11, 0);
    // a little smaller (owner, 9 Dec): 28 px, down from 36
    s_sb_wifi = label(s_sb, &lv_font_montserrat_28, 0x4A4642, LV_SYMBOL_WIFI);
    s_sb_time = label(s_sb, &inter_bold_28, 0xFFFFFF, "--:--");
    s_sb_batt = label(s_sb, &lv_font_montserrat_28, 0x34D36B, LV_SYMBOL_CHARGE);   // the bolt, while it charges
    s_sb_pct = label(s_sb, &inter_regular_26, 0x9A9A9A, "");                       // the percent (owner, 9 Dec)
    lv_obj_set_style_pad_left(s_sb_pct, -6, 0);   // tight to the bolt
    // the status strip (ui_status, on every screen) has the time, Wi-Fi and battery now: this row
    // drew under it in a jumble (owner's photo, 17 Dec 2:23 PM), so it stays hidden and idle
    lv_obj_add_flag(s_sb, LV_OBJ_FLAG_HIDDEN);
}

// USB just went in (person, 17 Dec, #4): the drawer's bolt shows at once and pops (the ring only
// if the drawer is what's showing). shown: what status_bar_tick would decide for the bolt.
void nav_bolt_pop(bool shown)
{
    if (!shown) return;
    if (bsp_display_lock(2000) != ESP_OK) return;   // never an endless wait from the main loop
    if (s_sb_batt) {
        lv_obj_remove_flag(s_sb_batt, LV_OBJ_FLAG_HIDDEN);
        ui_micro_bolt_pop(s_sb_batt, 0x34D36B);
    }
    bsp_display_unlock();
}

static void set_if_changed(lv_obj_t *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text) != 0) lv_label_set_text(l, text);
}
static void set_color_if_changed(lv_obj_t *l, uint32_t rgb)
{
    if (lv_color_to_u32(lv_obj_get_style_text_color(l, 0)) != lv_color_to_u32(lv_color_hex(rgb)))
        lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
}

static void status_bar_tick(void)
{
    // the strip (ui_status) shows the time, Wi-Fi and battery; only the recording dot comes from here
    if (!s_sb || lv_obj_has_flag(s_sb, LV_OBJ_FLAG_HIDDEN)) return;
    static int64_t last;
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (last && now_ms - last < 5000) return;   // labels only change when the text does
    last = now_ms;
    // time, h:mm, 12-hour, local
    char t[8] = "--:--";
    time_t now = time(NULL);
    if (now > 1735689600) {   // after 2025: the clock has been set
        struct tm tm;
        localtime_r(&now, &tm);
        int h = tm.tm_hour % 12;
        snprintf(t, sizeof(t), "%d:%02d", h ? h : 12, tm.tm_min);
    }
    set_if_changed(s_sb_time, t);
    // Wi-Fi: white when connected (a weak signal looked "off", owner 9 Dec),
    // softer only when very weak, dark only when off
    int rssi = sync_rssi();
    bool on = sync_connected();
    static int logged_rssi = 1;
    if ((rssi / 5) != (logged_rssi / 5)) { logged_rssi = rssi; ESP_LOGI("nav", "wifi icon: connected %d, rssi %d", on, rssi); }
    set_color_if_changed(s_sb_wifi, theme_text(!on ? 0x4A4642 : (rssi == 0 || rssi > -82) ? 0xFFFFFF : 0xBDB3A6));
    // battery: the percent in small grey, a green bolt before it while it
    // charges (no battery: just the bolt on USB)
    power_status_t p = power_read();
    bool bolt = p.battery ? p.charging : p.usb;
    if (bolt == lv_obj_has_flag(s_sb_batt, LV_OBJ_FLAG_HIDDEN)) {
        if (bolt) lv_obj_remove_flag(s_sb_batt, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_sb_batt, LV_OBJ_FLAG_HIDDEN);
    }
    char b[16];
    if (p.battery && p.percent >= 0) snprintf(b, sizeof(b), "%d%%", p.percent);
    else b[0] = 0;
    set_if_changed(s_sb_pct, b);
    set_color_if_changed(s_sb_pct, p.battery && p.percent < 12 && !p.usb ? COL_RED : 0x9A9A9A);
}

// --------------------------------------------------------------- public

// ------------------------------------------------------------------ theme
//
// Light mode, iOS style. Every screen except home (the pal stays on black)
// is built with the dark colours; theme_apply walks a screen and swaps each
// colour for its light partner (or back), so the builders stay simple.
// Black/white backgrounds swap only on big objects (pages, sheets, the
// status bar): small white shapes (icons) keep their colour. Text swaps only
// where it sits on a swapped background, so white text on the blue bubbles
// and coloured tiles stays white.
typedef struct { uint32_t dark, light; } tpair_t;
static const tpair_t T_BG[] = {
    { 0xFDFDFD, 0xE8E8EA },   // the pal's chat bubble (white, 10 Dec)
    { 0x262628, 0xE9E9EB },   // the old grey one
    { 0x2A2724, 0xE5E5EA },   // empty-pal disc, separators
    { 0x2E2C2A, 0xD1D1D6 },
    { 0x4A4642, 0xC7C7CC },   // page dots (off)
    { 0x6A6662, 0xBDBDC2 },   // home bars
    { 0xA8A8AD, 0xC6C6CB },   // Apps grabber
    { 0x6E6862, 0xE5E5EA },   // toast
    { 0x3A3A3C, 0xD1D1D6 },   // brightness track
    { 0x1C1C1E, 0xFFFFFE },   // Settings cards (0xFFFFFE: not mistaken for white icons)
    { 0xFEFEFE, 0x007AFF },   // brightness fill: white in dark, blue in light
    { 0x38383A, 0xC6C6C8 },   // Settings separators
    { 0x39393D, 0xE9E9EA },   // switch track (off)
    { 0x626267, 0xFFFFFC },   // the raised half of a choice of two
    { 0x333333, 0xD6D6D6 },   // Muse slider track
    { 0xBDBDBD, 0x555557 },   // Muse slider fill
};
static const tpair_t T_TEXT[] = {
    { 0xFFFFFF, 0x000000 },
    { 0xF3EDE4, 0x1C1C1E },   // A_INK
    { 0xBDB3A6, 0x6C6C70 },   // muted
    { 0x8A847C, 0x8A8A8E },
    { 0x7E766D, 0x8E8E92 },
    { 0x7A746C, 0xAEAEB2 },   // weak Wi-Fi
    { 0x4A4642, 0xC7C7CC },   // Wi-Fi off
    // Muse-style Settings and Watching: black text on light (owner, 9 Dec)
    { 0xECECEC, 0x010101 },   // labels
    { 0xF2F2F2, 0x020202 },   // titles
    { 0xA0A0A0, 0x030303 },   // back arrow
    { 0x8A8A8A, 0x555555 },   // sublines
    { 0x9A9A9A, 0x565656 },   // values
    { 0x6A6A6A, 0x8E8E8F },   // chevrons
    { 0xE9B48C, 0xB0703A },   // warm icons, a shade deeper on white
};

static uint32_t tmap(const tpair_t *t, int n, uint32_t rgb, bool to_light)
{
    for (int i = 0; i < n; i++) {
        if (to_light && t[i].dark == rgb) return t[i].light;
        if (!to_light && t[i].light == rgb) return t[i].dark;
    }
    return rgb;
}
#define TN(a) ((int)(sizeof(a) / sizeof((a)[0])))

static uint32_t theme_text(uint32_t dark_rgb)
{
    return s_light ? tmap(T_TEXT, TN(T_TEXT), dark_rgb, true) : dark_rgb;
}

static uint32_t rgb_of(lv_color_t c) { return lv_color_to_u32(c) & 0xFFFFFF; }

// the colour behind o: the nearest ancestor (or o) with an opaque background
static uint32_t backdrop(lv_obj_t *o)
{
    for (; o; o = lv_obj_get_parent(o))
        if (lv_obj_get_style_bg_opa(o, 0) >= LV_OPA_50) return rgb_of(lv_obj_get_style_bg_color(o, 0));
    return s_light ? 0xFFFFFF : 0x000000;
}

static bool page_bg(uint32_t rgb) { return rgb == 0x000000 || rgb == 0xFFFFFF || rgb == 0x1C1C1E || rgb == 0xF2F2F7; }

static void theme_obj(lv_obj_t *o)
{
    bool L = s_light;
    uint32_t bg = rgb_of(lv_obj_get_style_bg_color(o, 0));
    if (lv_obj_get_width(o) >= 300 && (bg == 0x000000 || bg == 0xFFFFFF)) {
        uint32_t want = L ? 0xFFFFFF : 0x000000;
        lv_obj_set_style_bg_color(o, lv_color_hex(want), 0);
        uint32_t g = rgb_of(lv_obj_get_style_bg_grad_color(o, 0));
        if (g == 0x000000 || g == 0xFFFFFF) lv_obj_set_style_bg_grad_color(o, lv_color_hex(want), 0);
    } else {
        uint32_t m = tmap(T_BG, TN(T_BG), bg, L);
        if (m != bg) lv_obj_set_style_bg_color(o, lv_color_hex(m), 0);
    }
    if (lv_obj_check_type(o, &lv_switch_class)) {   // greyscale toggles, readable on both
        lv_obj_set_style_bg_color(o, lv_color_hex(L ? 0xCFCFCF : 0x2E2E2E), 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(L ? 0xCFCFCF : 0x2E2E2E), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(o, lv_color_hex(L ? 0x3A3A3A : 0x9A9A9A), LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(o, lv_color_hex(L ? 0xFFFFFF : 0x7A7A7A), LV_PART_KNOB);
        lv_obj_set_style_bg_color(o, lv_color_hex(L ? 0xFFFFFF : 0xF2F2F2), LV_PART_KNOB | LV_STATE_CHECKED);
    }
    if (lv_obj_check_type(o, &lv_label_class)) {
        uint32_t tc = rgb_of(lv_obj_get_style_text_color(o, 0));
        uint32_t under = backdrop(lv_obj_get_parent(o));
        bool on_page = page_bg(under) || tmap(T_BG, TN(T_BG), under, !L) != under;
        if (on_page) {
            uint32_t m = tmap(T_TEXT, TN(T_TEXT), tc, L);
            if (m != tc) lv_obj_set_style_text_color(o, lv_color_hex(m), 0);
        }
    }
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) theme_obj(lv_obj_get_child(o, i));
}

static void theme_apply(lv_obj_t *root)
{
    if (root) theme_obj(root);
}
void nav_theme(lv_obj_t *root) { theme_apply(root); }   // Watching's pages
bool nav_light(void) { return s_light; }

static void theme_apply_all(void)
{
    lv_obj_t *roots[] = { s_apps, s_pals, s_settings, s_notes, s_chat_sheet };
    for (int i = 0; i < (int)(sizeof(roots) / sizeof(roots[0])); i++) theme_apply(roots[i]);
    // the pal's chat tails are pictures: swap them
    if (s_chat_list) {
        uint32_t n = lv_obj_get_child_count(s_chat_list);
        for (uint32_t i = 0; i < n; i++) {
            lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
            if (kind_of(row) == KIND_PAL && lv_obj_get_child_count(row) > 1)
                lv_image_set_src(lv_obj_get_child(row, 1), &s_tail_dsc[s_light ? 2 : 1]);
        }
    }
    if (s_chat_list) lv_obj_set_style_bg_color(s_chat_list, lv_color_hex(s_light ? 0x000000 : CHAT_C_SCROLL), LV_PART_SCROLLBAR);
    chat_fades_theme();
    if (s_theme_label) lv_label_set_text(s_theme_label, s_light ? "Light" : "Dark");
    if (s_settings) lv_obj_set_style_bg_color(s_settings, lv_color_hex(s_light ? 0xF2F2F7 : 0x000000), 0);   // iOS grouped grey
    sprites_set_light(s_light);   // pal video on white, when the pal has it
    board_margin_light(s_light);   // the edge strip LVGL never draws
    if (s_theme_cut) lv_obj_align(s_theme_cut, LV_ALIGN_CENTER, s_light ? 40 : 16, s_light ? -40 : -12);   // full disc = sun
    // pal pictures are re-made with the new backdrop next time they're shown
    for (int i = 0; i < PALS_MAX; i++) pal_free(i);
    for (int k = 0; k < 3; k++) if (s_pal_img[k]) lv_image_set_src(s_pal_img[k], NULL);
    apps_tile_refresh();
    lv_obj_invalidate(lv_screen_active());
}

static void theme_toggle(void)
{
    s_light = !s_light;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_u8(n, "light", s_light);
        nvs_commit(n);
        nvs_close(n);
    }
    ESP_LOGI("nav", "theme: %s", s_light ? "light" : "dark");
    theme_apply_all();
}

// ---------------------------------------------------------------- Music
// A panel like Settings (music.c draws it). Its own finger code pages left and
// right; up and down come here: the drawer rises over Music and the chat comes
// down over it, following the finger like on home (owner, 11 Dec 7:35).
static void music_open_panel(void)   // display lock held
{
    if (!s_music) {
        s_music = new_screen();
        music_build(s_music);
    }
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_CHAT, 0);   // from the chat's card: the chat makes way
    music_shown();
    go(s_music, LV_SCR_LOAD_ANIM_NONE);
}
void nav_open_music_locked(void) { music_open_panel(); }   // home's Sonos button (display lock held)
void nav_open_music(void)
{
    bsp_display_lock(-1);
    music_open_panel();
    bsp_display_unlock();
}
bool nav_music_open(void) { return s_music && s_panel == s_music; }

// ---------------------------------------------------------------- Haptics lab (haptic_lab.c)
static lv_obj_t *s_hlab;
static void notes_drag_cb(lv_event_t *e);
static void hlab_open_panel(void)   // display lock held
{
    if (!s_hlab) {
        s_hlab = new_screen();
        hlab_build(s_hlab);
    }
    hlab_shown();
    go(s_hlab, LV_SCR_LOAD_ANIM_NONE);
}
// ---------------------------------------------------------------- Guide (a QR code for guide.html)
// Owner, 19 Dec 1:19 PM: "a QR code people can scan to navigate to guide.html". The code is a
// picture made once on the Mac (tools/make_guide_qr.py -> guide_qr.c, 7 px modules, L8) and drawn
// 1:1 on a white card whose 14 px margin is the quiet zone: nothing is computed on the keychain.
// The page is made on first open and kept. Not themed: black ink on white reads best in either mode.
extern const lv_image_dsc_t guide_qr;
#define GUIDE_QR_PAD 14   // two modules of quiet zone
#define GUIDE_QR_CY  240
static lv_obj_t *s_guide;
static void guide_open_panel(void)   // display lock held
{
    if (!s_guide) {
        s_guide = new_screen();
        lv_obj_t *t = label(s_guide, &inter_semibold_26, 0xFFFFFF, "Puffs guide");
        at(t, 233, 82);
        const int card = guide_qr.header.w + 2 * GUIDE_QR_PAD;
        lv_obj_t *c = box(s_guide, card, card, 22, 0xFFFFFF);
        at(c, 233, GUIDE_QR_CY);
        lv_obj_t *q = lv_image_create(c);
        lv_image_set_src(q, &guide_qr);
        lv_obj_center(q);
        lv_obj_t *cap = label(s_guide, &inter_regular_22, 0xB4B4B9, "Scan to open the guide");
        at(cap, 233, GUIDE_QR_CY + card / 2 + 30);
    }
    go(s_guide, LV_SCR_LOAD_ANIM_NONE);
}
// ---------------------------------------------------------------- Live voice (live_app.c)
static void live_open_panel(void)   // display lock held
{
#if CONFIG_PUFFS_LIVE_VOICE
    if (!s_livep) {
        s_livep = new_screen();
        liveapp_build(s_livep);
    }
    liveapp_shown();
    go(s_livep, LV_SCR_LOAD_ANIM_NONE);
#endif
}
// ---------------------------------------------------------------- Cameras (cameras_app.c)
static void cams_open_panel(void)   // display lock held
{
    if (!s_cams) {
        s_cams = new_screen();
        camapp_build(s_cams);
    }
    camapp_shown();
    go(s_cams, LV_SCR_LOAD_ANIM_NONE);
}
// the library's back chevron: the drawer comes back up over it (display lock held: an LVGL event)
// Back from the Haptics library (owner, 16 Dec 6:27 PM): iOS-style, the app slides out to the
// right over the drawer, which follows from -30 %, 250 ms ease-out. The drawer then is the open
// panel, as after go(s_apps); only these two move, only while they do.
static void hlab_slide_exec(void *o, int32_t v)
{
    s_anim_steps++;
    lv_obj_set_style_translate_x(o, v, 0);
    lv_obj_set_style_translate_x(s_apps, -140 + v * 140 / 466, 0);
}
static void hlab_slid(lv_anim_t *a)
{
    lv_obj_set_style_translate_x(s_apps, 0, 0);
    lv_obj_set_style_translate_x(a->var, 0, 0);
    panel_opened(a);   // hides the Haptics panel (s_prev_panel), the pal stays covered
}
void nav_hlab_to_drawer(void)
{
    if (!s_hlab || s_panel != s_hlab) return;
    s_prev_panel = s_hlab;
    s_panel = s_apps;
    lv_obj_set_style_translate_y(s_apps, 0, 0);
    lv_obj_remove_flag(s_apps, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_apps);
    lv_obj_move_foreground(s_hlab);   // the app on top, the drawer under it
    sprites_hold(HOLD_PANEL, true);
    anim_clock_start();
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_hlab);
    lv_anim_set_exec_cb(&a, hlab_slide_exec);
    lv_anim_set_values(&a, 0, 466);
    lv_anim_set_duration(&a, 250);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, hlab_slid);
    lv_anim_start(&a);
    hlab_slide_exec(s_hlab, 0);
    log_ram("panel opening");
}

// phase 0: the finger started up or down (dy's sign), 1: it moved, 2: let go (v px/ms, + = down).
// Called from music.c's timer, in the LVGL task.
static int s_music_sheet = -1;
// A pull down on Music closes it to home, as every app; it never opens Messages or Alerts (owner 20 Dec 12:28 PM:
// "if I swipe down, it should get rid of music and go to the home screen ... Alerts should only be available from
// the home screen"). Music follows the finger down and leaves past half the screen or on a flick, else springs back.
#define MUSIC_PULL_HOME 2
static void music_pull_home(int phase, int dy, float v)
{
    if (!s_music || s_panel != s_music) { s_drag = DRAG_NONE; s_music_sheet = -1; return; }
    if (phase == 0) { gp_spring_stop(s_music); s_drag = DRAG_IGNORE; }
    if (dy > 6) avatar_cover(false);   // a real drag: the pal shows underneath
    if (phase < 2) { lv_obj_set_style_translate_y(s_music, dy > 0 ? dy : 0, 0); return; }
    s_drag = DRAG_NONE;
    s_music_sheet = -1;
    if (ui_drag_past_half(dy > 0 ? dy : 0, v, 466)) {
        ESP_LOGI("nav", "music: pulled down: home");
        music_left_by_hand();
        s_release_v = v;
        panel_leave(466);
    } else {
        panel_slide(s_music, 0, false);
    }
}
void nav_music_sheet(int phase, int dy, float v)
{
    if (phase == 0 && dy > 0) s_music_sheet = MUSIC_PULL_HOME;
    if (s_music_sheet == MUSIC_PULL_HOME) { music_pull_home(phase, dy, v); return; }
    if (phase == 0) {
        s_music_sheet = SHEET_TRAY;   // up: the drawer, as from home
        stop_settle(s_music_sheet);
        if (s_music_sheet == SHEET_CHAT) {
            scroll_open_mid();   // open at the newest, as from home
            lv_obj_move_foreground(s_chat_sheet);
            chat_touched();
        } else {
            lv_obj_move_foreground(s_apps);
        }
        s_drag = s_music_sheet == SHEET_CHAT ? DRAG_CHAT : DRAG_TRAY;   // no "half open" fix-up meanwhile
        s_base = 0;
    }
    if (s_music_sheet < 0) return;
    float raw = (s_music_sheet == SHEET_CHAT ? dy : -dy) / 466.0f;
    if (phase < 2) { apply_sheet(s_music_sheet, rubber(raw)); return; }
    float toward = s_music_sheet == SHEET_CHAT ? v : -v;
    bool open = ui_drag_settle_open(0, s_v[s_music_sheet] * SHEET_D, toward, SHEET_D);   // from Music it starts closed
    if (s_music_sheet == SHEET_CHAT && sheet_opens(dy, toward)) open = true;
    settle_v(s_music_sheet, open, toward);
    s_drag = DRAG_NONE;
    s_music_sheet = -1;
}

// once the chat or the drawer has fully come over Music, Music steps aside
static void music_panel_tick(void)
{
    // no status bar over Music: it covered the speaker pill on Now playing (owner, 17 Dec 5:49 PM)
    ui_status_hold(UI_STATUS_HOLD_MUSIC, s_music && s_panel == s_music && !lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN));
    if (!s_music || lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN) || s_drag != DRAG_NONE) return;
    if (s_panel == s_music && s_v[SHEET_CHAT] >= 0.999f && !gp_spring_running(&s_v[SHEET_CHAT])) {
        panel_close_now();               // the chat is on top now, as if opened from home
        apply_sheet(SHEET_CHAT, 1.0f);   // (keeps the pal covered under it)
    } else if (s_panel != s_music && !gp_spring_running(s_music) && !gp_spring_running(&s_v[SHEET_TRAY])) {
        panel_closed(&(lv_anim_t){ .var = s_music });   // the drawer took over (apps_became_panel)
    }
}

void nav_init(lv_obj_t *home)
{
    TaskHandle_t lv = xTaskGetHandle("lvgl");
    ESP_LOGI("nav", "lvgl task core: %d", lv ? (int)xTaskGetCoreID(lv) : -2);
    bsp_display_lock(-1);
    s_home = home;
    build_apps();
    build_status_bar();
    build_pals();
    lv_timer_set_repeat_count(lv_timer_create(pal_thumbs_boot, 20000, NULL), 1);   // every pal's small picture, once settled
#if CONFIG_PUFFS_NOTETAKER
    build_notes();
#endif
    build_chat();
    home_watch_init();   // the Watch face, over the pal, hidden; reads the Home screen choice
    voicechat_init();    // Voice chat (beta): reads the choice; builds nothing in Classic
    build_settings();
    lv_timer_set_repeat_count(lv_timer_create(settings_warm, SETTINGS_WARM_MS, NULL), 1);   // drawn once at idle (settings_warm)
    lv_timer_set_repeat_count(lv_timer_create(chat_warm, CHAT_WARM_MS, NULL), 1);   // Messages too (chat_warm)
    apply_sheet(SHEET_TRAY, 0);
    apply_sheet(SHEET_CHAT, 0);
    lv_timer_create(pull_down_tick, 10, NULL);   // a pull down closes every app (pull_down_tick)
    ui_fps_watch_real();   // the touch's own landing point for it (ui_fps_down_point)
    lv_obj_t *panels[] = { s_apps };   // the drawer's own drag; every other app is pull_down_tick's alone
    for (int i = 0; i < 1; i++) {
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_PRESS_LOST, NULL);
    }
    // home has no home bar: the gestures are implied (panels keep theirs)
    nvs_handle_t nh;
    uint8_t light = 0;
    if (nvs_open("puffs", NVS_READONLY, &nh) == ESP_OK) { nvs_get_u8(nh, "light", &light); nvs_close(nh); }
    s_light = light;
    if (s_light) theme_apply_all();
    sprites_set_light(s_light);
    apps_tile_refresh();
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_remove_flag(s_home, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_home, LV_OBJ_FLAG_CLICKABLE);
    // a flick coasts like iOS (0.998 per ms ~ 2% per 10 ms step; LVGL's default is 10%)
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) lv_indev_set_scroll_throw(in, 3);
    ui_micro_tap_everywhere();   // every tap that acts clicks (owner, 16 Dec 10:21 PM)
    bsp_display_unlock();
    ui_status_init();   // the status strip at 12 o'clock, on every screen (owner, 17 Dec 2:04 PM)
    ui_status_silent(audio_incognito());
    ui_status_wifi(sync_connected());
}

// The chat's minute, for every other screen too (owner, 11 Dec 9:39): Settings and its
// pages, the drawer, Pals, Watching and Alerts slide away to the pal after a minute
// with no touch, silently. Never while listening, talking or a sound plays.
static int64_t s_screens_busy_at;
static bool screens_busy(void)
{
    if (talk_busy() || live_busy() || s_turn != TURN_NONE || s_handsfree || audio_note_active()) return true;
    int64_t now = esp_timer_get_time() / 1000;
    if (now - audio_chime_played_at() < 5000 || (s_chime_wait_from && now - s_chime_wait_from < 10000)) return true;
    for (int k = 0; k < VOICE_ROWS; k++) if (s_voice_busy_kind[k]) return true;   // a voice's hello loading or playing
    for (int k = 0; k < CHIME_ROWS; k++) if (s_chime_busy_kind[k]) return true;
    return false;
}
// what's open besides home and the chat (the chat keeps its own clock, chat_idle_tick)
// Music up as home (Sonos playing, mockup v5) is home: the idle return leaves it alone, unless it's
// on another page or the Volume panel: then it goes back to Now playing, never closing (11 Dec 1:29)
static bool music_up_home(void) { return s_music && s_panel == s_music && music_wants_home(); }
// Alerts isn't closed by the idle minute (owner 20 Dec 12:21 PM: it closed while being read): only by a gesture,
// a talk press, or the screen resting (main.c screen_doze). The Watching app still is.
static bool screens_open(void) { return (s_panel && !(music_up_home() && !music_off_now())) || s_v[SHEET_TRAY] > 0 || (watch_active() && !watch_alerts_open()); }
static bool screens_should_close(int64_t idle_ms, bool open, bool busy, bool dragging)
{
    return open && !busy && !dragging && idle_ms > CHAT_IDLE_MS;
}
static void screens_idle_tick(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    bool open = screens_open();
    if (!open || screens_busy()) s_screens_busy_at = now;   // the minute starts once it's open and quiet
    int64_t idle = LV_MIN((int64_t)lv_display_get_inactive_time(NULL), now - s_screens_busy_at);
    bool dragging = s_drag != DRAG_NONE || gp_spring_running(&s_v[SHEET_TRAY]);
    if (!screens_should_close(idle, open, false, dragging)) return;
    ESP_LOGI("nav", "screen idle %d s: back to the pal", CHAT_IDLE_MS / 1000);
    s_screens_busy_at = now;
    if (watch_active() && !watch_alerts_open()) watch_idle_close("idle minute");   // Watching: swipes itself up
    if (music_up_home()) music_to_now();          // Sonos playing: Music stays, on Now playing
    else if (s_panel) go(s_home, LV_SCR_LOAD_ANIM_NONE);   // the app leaves upward, as a swipe would
    if (s_v[SHEET_TRAY] > 0) settle(SHEET_TRAY, false);
}

void nav_tick(void)
{
    bsp_display_lock(-1);
    if (s_notes && s_panel == s_notes) notes_tick(audio_note_active());
    if (s_panel == s_apps || s_v[SHEET_TRAY] > 0) { status_bar_tick(); rec_tile_refresh(); }
    if (s_panel == s_settings) settings_tick();
    live_tick();
    chat_idle_tick();
    screens_idle_tick();
    music_panel_tick();
    // a sheet never stays half open: no finger on it and no spring running
    // means a lost release (owner's drawer stuck half way, 9 Dec)
    // Never Messages while the shared pull holds it (pull_down_tick, mode 2): its finger is on it, s_drag stays NONE.
    // It used to be taken back up mid-pull, every pull that lasted past this tick (owner 20 Dec 3:24-3:30 PM: "still
    // really struggling to get messages down"; battery.log 15:30: four springs back open, no let-go logged)
    if (s_drag == DRAG_NONE)
        for (int w = 0; w < 2; w++) {
            int which = w ? SHEET_CHAT : SHEET_TRAY;
            if (s_pd.mode == 2) continue;   // any sheet: the shared pull holds a finger on one
            if (s_v[which] > 0.001f && s_v[which] < 0.999f && !gp_spring_running(&s_v[which])) {
                ESP_LOGW("nav", "sheet %d left at %.2f: settling it", which, s_v[which]);
                settle(which, s_v[which] > 0.5f);
            }
        }
    bsp_display_unlock();
}

void nav_close_extras(void)
{
    bsp_display_lock(-1);
    panel_close_now();
    stop_settle(SHEET_TRAY);
    apply_sheet(SHEET_TRAY, 0);
    bsp_display_unlock();
}

void nav_close_sheets(void)
{
    bsp_display_lock(-1);
    stop_settle(SHEET_TRAY);
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_TRAY, 0);
    apply_sheet(SHEET_CHAT, 0);
    sprites_hold(HOLD_SHEET | HOLD_DRAG | HOLD_CHAT, false);
    bsp_display_unlock();
}

void nav_show_notetaker(void)
{
    bsp_display_lock(-1);
    stop_settle(SHEET_TRAY);
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_TRAY, 0);
    apply_sheet(SHEET_CHAT, 0);
    if (s_notes) go(s_notes, LV_SCR_LOAD_ANIM_NONE);
    bsp_display_unlock();
}

void nav_home(void)
{
    bsp_display_lock(-1);
    panel_close_now();
    stop_settle(SHEET_TRAY);
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_TRAY, 0);
    apply_sheet(SHEET_CHAT, 0);
    sprites_hold(HOLD_SHEET | HOLD_PANEL | HOLD_DRAG | HOLD_COVER | HOLD_CHAT, false);
    lv_obj_invalidate(lv_screen_active());   // redraw everything: no half-drawn tray left behind
    bsp_display_unlock();
}

bool nav_on_home(void)
{
    bsp_display_lock(-1);
    bool home = !s_panel && s_v[SHEET_TRAY] <= 0 && s_v[SHEET_CHAT] <= 0;
    bsp_display_unlock();
    return home;
}

// ------------------------------------------------------------------ toast

static lv_obj_t *s_toast, *s_toast_label;

static void toast_fade(void *obj, int32_t v) { lv_obj_set_style_opa(obj, (lv_opa_t)v, 0); }

void nav_toast(const char *text)
{
    bsp_display_lock(-1);
    if (!s_toast) {
        s_toast = box(lv_layer_top(), LV_SIZE_CONTENT, LV_SIZE_CONTENT, LV_RADIUS_CIRCLE, 0x6E6862);
        lv_obj_set_style_pad_hor(s_toast, 20, 0);
        lv_obj_set_style_pad_ver(s_toast, 10, 0);
        s_toast_label = label(s_toast, &inter_regular_26, 0xFFFFFF, "");
        lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -46);
    }
    lv_label_set_text(s_toast_label, text);
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -46);
    lv_anim_delete(s_toast, toast_fade);
    lv_obj_set_style_opa(s_toast, LV_OPA_COVER, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_toast);
    lv_anim_set_exec_cb(&a, toast_fade);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_delay(&a, 2200);           // stays up ~2.2 s, then fades for 0.4 s
    lv_anim_set_duration(&a, 400);
    lv_anim_start(&a);
    bsp_display_unlock();
}

bool nav_tray_open(void) { return s_v[SHEET_TRAY] > 0; }
bool nav_panel_open(void) { return s_panel != NULL || s_v[SHEET_TRAY] > 0 || s_v[SHEET_CHAT] > 0; }
