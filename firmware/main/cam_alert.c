// Camera alerts, full screen: see cam_alert.h.
#include "cam_alert.h"
#include "camplay.h"
#include "cam_alert_logic.h"
#include "ui_press.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "bsp/esp-bsp.h"
#include "lvgl.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "app.h"
#include "avatar.h"
#include "music.h"
#include "nav.h"
#include "talk.h"
#include "watch.h"

LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_regular_17);

static const char *TAG = "camalert";
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// the offer, handed over from the watch worker
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static struct { char id[24], where[164], line[164]; uint16_t *px; int64_t at; bool set, force, update; } s_offer;

// what's on screen
// The still (owner, 18 Dec 5:21 PM "Sharp still + Live on tap", camera-still-live.png): Google's
// words in ~2 s over a shimmering square, then the Mac's one sharp picture at its exact size
#define CAM_FULL_PX CAM_STILL_PX   // drawn 1:1, never stretched
#define CAM_FULL_Y  50    // its top: low enough that Tell Puffs clears the round edge
static lv_obj_t *s_root, *s_img, *s_shade, *s_wait_txt, *s_where, *s_line, *s_hint;
static uint16_t *s_px;
static lv_image_dsc_t s_dsc;
static char s_id[24];
static int64_t s_shown_at;
static bool s_leaving;
static bool s_over_app;   // a replay from the Cameras app: the pal stays covered (the app is over it)
// an alert waiting for the screen: plugged in, it wakes it; on battery, until you wake it (5 min)
static struct { char id[24], where[164], line[164]; uint16_t *px; int64_t at, try_at; bool set, force, wake_asked; } s_wait;

static void take_offer(char *id, char *where, char *line, uint16_t **px, int64_t *at, bool *set, bool *force, bool *update)
{
    taskENTER_CRITICAL(&s_lock);
    *set = s_offer.set;
    *force = s_offer.force;
    *update = s_offer.update;
    if (*set) {
        memcpy(id, s_offer.id, sizeof(s_offer.id));
        memcpy(where, s_offer.where, sizeof(s_offer.where));
        memcpy(line, s_offer.line, sizeof(s_offer.line));
        *px = s_offer.px;
        *at = s_offer.at;
        s_offer.set = false;
        s_offer.px = NULL;
    }
    taskEXIT_CRITICAL(&s_lock);
}

static void offer(const char *id, const char *where, const char *line, uint16_t *px, bool force, bool update)
{
    uint16_t *old = NULL;
    taskENTER_CRITICAL(&s_lock);
    // the picture for an offer not yet taken is still that offer (it stays new)
    if (update && s_offer.set && !s_offer.update && !strcmp(s_offer.id, id ? id : "")) update = false, force = s_offer.force;
    old = s_offer.px;   // a newer event replaces one not yet shown
    snprintf(s_offer.id, sizeof(s_offer.id), "%s", id ? id : "");
    snprintf(s_offer.where, sizeof(s_offer.where), "%s", where && *where ? where : "Camera");
    snprintf(s_offer.line, sizeof(s_offer.line), "%s", line ? line : "");
    s_offer.px = px;
    s_offer.at = now_ms();
    s_offer.set = true;
    s_offer.force = force;
    s_offer.update = update;
    taskEXIT_CRITICAL(&s_lock);
    if (old) heap_caps_free(old);
}
void cam_alert_offer(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, false, false); }
void cam_alert_replay(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, true, false); }
void cam_alert_update(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, false, true); }

bool cam_alert_showing(void) { return s_root != NULL; }

bool cam_quiet_now(void)
{
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    return cam_quiet_hours(t > 1700000000, lt.tm_hour, lt.tm_min);
}

static void free_all(void)   // display lock held
{
    if (s_root) lv_obj_delete(s_root);
    s_root = s_img = s_shade = s_wait_txt = s_where = s_line = s_hint = NULL;
    if (s_px) {
        lv_image_cache_drop(&s_dsc);
        heap_caps_free(s_px);
        s_px = NULL;
    }
    s_leaving = false;
    if (!s_over_app) avatar_cover(false);
}

static void gone_cb(lv_anim_t *a) { (void)a; free_all(); }
static void img_scale_cb(void *o, int32_t v) { lv_image_set_scale(o, v); }
static void y_cb(void *o, int32_t v) { lv_obj_set_y(o, v); }
static void bg_opa_cb(void *o, int32_t v) { lv_obj_set_style_bg_opa(o, v, 0); }

// 30 s are up (or a swipe up, an ask, a panel): the picture shrinks up into the stack's
// place at the top; the black behind it fades, and home is back
static void leave(bool slide)   // display lock held
{
    if (!s_root || s_leaving) return;
    s_leaving = true;
    lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_where, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    if (!slide) { free_all(); return; }
    if (!s_over_app) avatar_cover(false);   // home shows through as the black fades
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_img);
    lv_anim_set_duration(&a, 380);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, img_scale_cb);
    lv_anim_set_values(&a, lv_image_get_scale(s_img), 40);
    lv_anim_start(&a);
    lv_anim_set_exec_cb(&a, y_cb);
    lv_anim_set_values(&a, lv_obj_get_y_aligned(s_img), lv_obj_get_y_aligned(s_img) - 190);   // toward the alerts badge at the top
    lv_anim_start(&a);
    lv_anim_set_var(&a, s_root);
    lv_anim_set_exec_cb(&a, bg_opa_cb);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_completed_cb(&a, gone_cb);
    lv_anim_start(&a);
}

// A tap is a touch that moved under 14 px. The full screen sits on the top layer, so home's
// drag flag (nav_last_was_drag) never sees its touches and could still say "drag" from an
// earlier swipe: Tell Puffs then ignored the tap (owner, 18 Dec 9:53 AM: "took a tap or two").
static lv_point_t s_down;
static void down_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &s_down);
}
static bool was_tap(void)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) return true;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    return LV_ABS(p.x - s_down.x) < 14 && LV_ABS(p.y - s_down.y) < 14;
}

static void tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || !was_tap()) return;
    char id[24];
    snprintf(id, sizeof(id), "%s", s_id);
    bool app = s_over_app;
    leave(false);
    if (!app) watch_open_alert_id(id);   // Messages, with Stop watching / Got it (a replay: back to the app)
}

// Tell Puffs (owner, 18 Dec 6:51 AM, mockup firmware/mockups/camera-teach.png A): the one
// button on the full screen. Messages opens with this alert in it and listens, like Ask; what
// you say about it ("that's the mail truck") the Mac remembers for the next camera alert.
static void tell_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || !was_tap()) return;
    char id[24];
    snprintf(id, sizeof(id), "%s", s_id);
    leave(false);
    watch_open_alert_listen(id);
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (d == LV_DIR_BOTTOM) leave(false);   // dismissed: the card stays in the stack
    else if (d == LV_DIR_TOP) leave(true);
}

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, t);
    return l;
}

#define CAM_LINE2_W 250   // the second line's width: inside the round edge at that height

static void shimmer_cb(void *o, int32_t v) { lv_obj_set_style_bg_color(o, lv_color_mix(lv_color_hex(0x2A2A2E), lv_color_hex(0x161618), v), 0); }

// the still into the square (px: CAM_STILL_PX squared RGB565, taken), or the shimmer while it comes
static void set_picture(uint16_t *px)   // display lock held
{
    if (!s_img) { if (px) heap_caps_free(px); return; }
    if (px) {
        camplay_stop(s_img);   // a clip playing over the old picture stops first (it points at it)
        lv_image_set_src(s_img, NULL);
        if (s_px) { lv_image_cache_drop(&s_dsc); heap_caps_free(s_px); }
        s_px = px;
        s_dsc = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                        .w = CAM_STILL_PX, .h = CAM_STILL_PX, .stride = CAM_STILL_PX * 2 },
            .data_size = CAM_STILL_PX * CAM_STILL_PX * 2, .data = (const uint8_t *)px };
        lv_image_set_src(s_img, &s_dsc);
        lv_anim_delete(s_shade, shimmer_cb);
        lv_obj_add_flag(s_wait_txt, LV_OBJ_FLAG_HIDDEN);
        // then the event's clip plays once, smooth, from the SD card, and holds its last frame
        // (owner, 18 Dec 9:02 PM: "The event's clip, smooth"; the worker saves it to the card first)
        camplay_start(s_img, s_id, CAMPLAY_FULL, &s_dsc, 1);
    } else if (!s_px && s_over_app) {   // a replay with no picture kept
        lv_label_set_text(s_wait_txt, "No picture");
    } else if (!s_px) {   // words first: the square breathes until the picture lands
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_shade);
        lv_anim_set_exec_cb(&a, shimmer_cb);
        lv_anim_set_values(&a, 0, 255);
        lv_anim_set_duration(&a, 700);
        lv_anim_set_playback_duration(&a, 700);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    }
}

static void show(const char *id, const char *where, const char *line, uint16_t *px, bool over_app)   // display lock held
{
    free_all();
    s_over_app = over_app;
    snprintf(s_id, sizeof(s_id), "%s", id);
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, 466, 466);
    lv_obj_set_style_bg_color(s_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_root, down_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_root, tap_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(s_root, gesture_cb, LV_EVENT_GESTURE, NULL);

    // Laid out like the Messages card: the picture big near the top, what happened under it
    s_shade = lv_obj_create(s_root);   // the picture's square: it shimmers until the still lands
    lv_obj_remove_style_all(s_shade);
    lv_obj_set_size(s_shade, CAM_FULL_PX, CAM_FULL_PX);
    lv_obj_align(s_shade, LV_ALIGN_TOP_MID, 0, CAM_FULL_Y);
    lv_obj_set_style_radius(s_shade, 6, 0);
    lv_obj_set_style_bg_color(s_shade, lv_color_hex(0x161618), 0);
    lv_obj_set_style_bg_opa(s_shade, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_shade, LV_OBJ_FLAG_CLICKABLE);
    s_wait_txt = text(s_shade, &inter_semibold_20, 0x8A8A90, "Getting the picture\xe2\x80\xa6");
    lv_obj_center(s_wait_txt);

    s_img = lv_image_create(s_root);
    lv_obj_align(s_img, LV_ALIGN_TOP_MID, 0, CAM_FULL_Y);
    lv_obj_remove_flag(s_img, LV_OBJ_FLAG_CLICKABLE);
    set_picture(px);

    s_line = text(s_root, &inter_semibold_22, 0xFFFFFF, line);   // Google's words, under the picture
    lv_obj_set_width(s_line, 320);
    lv_label_set_long_mode(s_line, LV_LABEL_LONG_DOT);
    lv_obj_align(s_line, LV_ALIGN_TOP_MID, 0, CAM_FULL_Y + CAM_FULL_PX + 6);

    // the place, then Claude's line once it's ready: ONE line, dots before the round edge
    s_where = text(s_root, &inter_regular_17, 0xB4B4B9, where);
    lv_obj_set_width(s_where, CAM_LINE2_W);
    lv_label_set_long_mode(s_where, LV_LABEL_LONG_DOT);
    lv_obj_align(s_where, LV_ALIGN_TOP_MID, 0, CAM_FULL_Y + CAM_FULL_PX + 34);

    // Tell Puffs (or "Tap to close" over the Cameras app) on the picture's top left
    s_hint = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_hint);
    lv_obj_set_size(s_hint, LV_SIZE_CONTENT, 40);
    lv_obj_set_style_radius(s_hint, 20, 0);
    lv_obj_set_style_bg_color(s_hint, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_hint, 140, 0);
    lv_obj_set_style_pad_hor(s_hint, 16, 0);
    lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_center(text(s_hint, &inter_semibold_20, 0xFFFFFF, over_app ? "Tap to close" : "Tell Puffs"));
    lv_obj_align(s_hint, LV_ALIGN_TOP_LEFT, (466 - CAM_FULL_PX) / 2 + 16, CAM_FULL_Y + 16);
    if (over_app) {   // a replay over the Cameras app: a tap anywhere goes back to it
        lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_add_flag(s_hint, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s_hint, 16);
        ui_press_add(s_hint);   // the shared squish (and tap click): you can see the tap landed
        lv_obj_add_event_cb(s_hint, down_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(s_hint, tell_cb, LV_EVENT_CLICKED, NULL);
    }

    // no countdown ring round the rim: the bar along the clip is the one progress (owner, 18 Dec 1:20 PM)

    if (!over_app) avatar_cover(true);   // the pal stops drawing under it
    s_shown_at = now_ms();
    s_leaving = false;
    ESP_LOGI(TAG, "camera alert %s full screen: %s", id, where);
}

// ------------------------------------------------------------------ the heads-up pill
// Awake on another screen (owner picked A, 18 Dec 8:38 AM, camera-replay-banner.png): a small
// pill with the pink camera and a few words drops in at the top, stays 3 s and goes back up.
// A tap opens the alert in Messages. Never over the app drawer (owner, 8:30), never during an
// ask (the voice arc is up there), no sound or buzz. The card waits in the stack as before.
#define PILL_MS   3000
#define PILL_Y    26
static lv_obj_t *s_pill;
static char s_pill_id[24];
static int64_t s_pill_at;
static bool s_pill_going;
static void pill_gone_cb(lv_anim_t *a) { (void)a; if (s_pill) lv_obj_delete(s_pill); s_pill = NULL; s_pill_going = false; }
static void pill_move(int32_t from, int32_t to, bool gone)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_pill);
    lv_anim_set_duration(&a, 260);
    lv_anim_set_path_cb(&a, gone ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, y_cb);
    lv_anim_set_values(&a, from, to);
    if (gone) lv_anim_set_completed_cb(&a, pill_gone_cb);
    lv_anim_start(&a);
}
static void pill_hide(void)   // display lock held
{
    if (!s_pill || s_pill_going) return;
    s_pill_going = true;
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_CLICKABLE);
    pill_move(lv_obj_get_y(s_pill), -60, true);
}
static void pill_tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_pill_going) return;
    char id[24];
    snprintf(id, sizeof(id), "%s", s_pill_id);
    pill_hide();
    watch_open_alert_id(id);   // the camera card in Messages, the clip playing
}
static void pill_show(const char *id, const char *where, const char *line)   // display lock held
{
    if (s_pill) { lv_anim_delete(s_pill, NULL); lv_obj_delete(s_pill); s_pill = NULL; }
    s_pill_going = false;
    snprintf(s_pill_id, sizeof(s_pill_id), "%s", id);
    s_pill = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_pill);
    lv_obj_set_size(s_pill, LV_SIZE_CONTENT, 44);
    lv_obj_set_style_radius(s_pill, 22, 0);
    lv_obj_set_style_bg_color(s_pill, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_bg_opa(s_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_pill, 18, 0);
    lv_obj_set_flex_flow(s_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_pill, 8, 0);
    lv_obj_add_flag(s_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_ext_click_area(s_pill, 10);
    lv_obj_t *ic = watch_camera_icon(s_pill);
    lv_obj_add_flag(ic, LV_OBJ_FLAG_EVENT_BUBBLE);
    char t[200];   // the label cuts it to fit (dots)
    snprintf(t, sizeof(t), "%.28s%s%.160s", where, *where && *line ? " \xc2\xb7 " : "", line);
    lv_obj_t *l = text(s_pill, &inter_semibold_20, 0xFFFFFF, t);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_max_width(l, 300, 0);
    lv_obj_add_event_cb(s_pill, pill_tap_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_align(s_pill, LV_ALIGN_TOP_MID, 0, -60);
    pill_move(-60, PILL_Y, false);
    s_pill_at = now_ms();
    ESP_LOGI(TAG, "camera alert %s: heads-up pill", id);
}

void cam_alert_tick(void)
{
    char id[24], where[164], line[164];
    uint16_t *px = NULL;
    int64_t at = 0;
    bool set, force, update;
    take_offer(id, where, line, &px, &at, &set, &force, &update);

    bool busy = talk_busy() || watch_active();
    bool music = nav_music_open();
    bool home = nav_on_home();
    bsp_display_lock(-1);
    if (set && update) {   // the still and Claude's line for an alert already here
        if (s_root && !s_leaving && !strcmp(s_id, id)) {
            lv_label_set_text(s_line, line);
            lv_label_set_text(s_where, where);
            set_picture(px);
            px = NULL;
            ESP_LOGI(TAG, "camera alert %s: picture %s", id, s_px ? "in" : "still coming");
        } else if (s_wait.set && !strcmp(s_wait.id, id)) {
            memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
            if (px) { if (s_wait.px) heap_caps_free(s_wait.px); s_wait.px = px; px = NULL; }
        }   // else gone already: the stack and Messages have their own picture
        set = false;
    }
    if (set) {   // a newer alert replaces one still waiting for the screen
        if (s_wait.px) heap_caps_free(s_wait.px);
        memcpy(s_wait.id, id, sizeof(id)); memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
        s_wait.px = px; s_wait.at = at; s_wait.force = force; s_wait.set = true; s_wait.wake_asked = false; s_wait.try_at = 0;
        px = NULL;
    }
    if (s_wait.set) {
        bool awake = app_screen_awake();
        int64_t age = now_ms() - s_wait.at;
        bool quiet = !s_wait.force && cam_quiet_now();   // night: the stack only (a replay you asked for still shows)
        cam_pending_t what = quiet ? CAM_DROP
                           : s_wait.force ? (awake && age <= CAM_ALERT_WAIT_MS ? CAM_TRY : CAM_DROP)
                                          : cam_alert_pending(awake, app_on_battery(), s_wait.wake_asked, age);
        if (what == CAM_WAKE) {
            s_wait.wake_asked = true;
            app_post(EV_CAMERA_WAKE, 0);
            ESP_LOGI(TAG, "camera alert %s: waking the screen (plugged in)", s_wait.id);
        } else if (what == CAM_TRY) {
            if (!s_wait.try_at) s_wait.try_at = now_ms();
            if (s_wait.force || cam_alert_may_show(true, home || s_root, busy, music, false)) {
                show(s_wait.id, s_wait.where, s_wait.line, s_wait.px, s_wait.force);
                s_wait.px = NULL;
                s_wait.set = false;
            } else if (now_ms() - s_wait.try_at > 1500) {   // awake, but not on a plain home: the pill, then the card
                if (!busy && !nav_tray_open() && !s_root) pill_show(s_wait.id, s_wait.where, s_wait.line);
                else ESP_LOGI(TAG, "camera alert %s: card only (screen busy)", s_wait.id);
                px = s_wait.px; s_wait.px = NULL; s_wait.set = false;
            }
        } else if (what == CAM_DROP) {
            ESP_LOGI(TAG, "camera alert %s: card only (%s)", s_wait.id, quiet ? "quiet hours" : "screen stayed dark");
            px = s_wait.px; s_wait.px = NULL; s_wait.set = false;
        }
    }
    if (s_pill && !s_pill_going && (now_ms() - s_pill_at >= PILL_MS || !app_screen_awake() || busy)) pill_hide();
    if (s_root && !s_leaving) {
        int64_t on = now_ms() - s_shown_at;
        if (on >= CAM_ALERT_MS) leave(true);
        else if (!app_screen_awake() || busy || music) leave(false);

    }
    bsp_display_unlock();
    if (px) heap_caps_free(px);
}
