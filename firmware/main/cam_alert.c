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
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR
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
#include "home_watch.h"
#include "perf.h"
#include "sprites.h"

LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_regular_17);

static const char *TAG = "camalert";
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// the offer, handed over from the watch worker
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static struct { char id[24], where[164], line[164]; uint16_t *px; int64_t at; bool set, force, update, opened; } s_offer;

// what's on screen
// The still (owner, 18 Dec 5:21 PM "Sharp still + Live on tap", camera-still-live.png): Google's
// words in ~2 s over a shimmering square, then the Mac's one sharp picture at its exact size
#define CAM_FULL_PX CAM_STILL_PX   // drawn 1:1, never stretched
static lv_obj_t *s_root, *s_img, *s_shade, *s_wait_txt, *s_wait_sub, *s_where, *s_line, *s_hint, *s_ring, *s_words, *s_grab;
static int64_t s_clip_retry_at;
static int s_clip_tries;   // clip starts refused (no room): a few more, a second apart
static bool s_clip_wait;   // the still is up; the clip starts once it's on the SD card (smooth, no Wi-Fi per frame)
static int64_t s_still_at;
static uint16_t *s_px;
static lv_image_dsc_t s_dsc;
static char s_id[24];
static int64_t s_shown_at;
static bool s_leaving;
static bool s_over_app;   // a replay from the Cameras app: the pal stays covered (the app is over it)
static bool s_drag;       // a grabber drag in progress
static int32_t s_drag_dy;
static bool s_opened;     // the player, opened from the stack or Messages: closes back to it
static bool s_opening;    // growing in from the top (the reverse of leave): no taps, no drags, no clip yet
// an alert waiting for the screen: plugged in, it wakes it; on battery, until you wake it (5 min)
static struct { char id[24], where[164], line[164]; uint16_t *px; int64_t at, try_at; bool set, force, wake_asked, opened; } s_wait;

static void take_offer(char *id, char *where, char *line, uint16_t **px, int64_t *at, bool *set, bool *force, bool *update, bool *opened)
{
    taskENTER_CRITICAL(&s_lock);
    *set = s_offer.set;
    *opened = s_offer.opened;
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

static void offer(const char *id, const char *where, const char *line, uint16_t *px, bool force, bool update, bool opened)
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
    s_offer.opened = opened;
    taskEXIT_CRITICAL(&s_lock);
    if (old) heap_caps_free(old);
}
void cam_alert_offer(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, false, false, false); }
void cam_alert_replay(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, true, false, false); }
void cam_alert_update(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, false, true, false); }
void cam_alert_play(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, true, false, true); }

bool cam_alert_showing(void) { return s_root != NULL; }

// a finger on the screen (a drawer pull, a slider drag, a scroll): a live takeover waits for it to
// lift instead of landing mid-gesture; past CAM_ALERT_WAIT_MS it's the card (display lock held)
static bool finger_down(void)
{
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return true;
    return false;
}

bool cam_quiet_now(void)
{
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    return cam_quiet_hours(t > 1700000000, lt.tm_hour, lt.tm_min);
}

// Player mode (owner, 19 Dec 2:37 PM: "if we're playing a video, can't we dump everything else from
// memory"; memory audit 19 Dec #5): while the full-screen player covers everything, what's behind it
// goes back to PSRAM: the pal's frames, stage and quick-ask stills, the Watch face's backdrop and card
// pictures, the Messages card's still copy. Closing builds them again in the same order (the pal from
// the card, the backdrop in its task, the cards by their timer, Messages' still when it's opened).
// Not the chat's backdrop bands (kept on purpose), not Wi-Fi, not the display buffers.
static bool s_player_mode;   // the one owner: on once per player, off once
EXT_RAM_BSS_ATTR static struct { int step; int64_t at, on_at; unsigned free0, blk0, free1, blk1; } s_pm;   // the perf note
static unsigned psram_free_kb(void) { return (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024); }
static unsigned psram_blk_kb(void) { return (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024); }
static void player_mode(bool on)   // display lock held
{
    if (on == s_player_mode) return;
    s_player_mode = on;
    if (on) {
        s_pm = (typeof(s_pm)){ .step = 1, .at = now_ms(), .on_at = now_ms(), .free0 = psram_free_kb(), .blk0 = psram_blk_kb() };
        sprites_release_frames(true);   // the player task lets go (it may be waiting for this lock)
        home_watch_release(true);
        nav_chat_camera_drop_px();
        ESP_LOGI(TAG, "player mode on: PSRAM free %u KB (largest %u KB) before", s_pm.free0, s_pm.blk0);
    } else {
        sprites_release_frames(false);
        home_watch_release(false);
        s_pm.step = 3;
        s_pm.at = now_ms();
    }
}
// one perf note per player: PSRAM before, once released, once rebuilt (cam_alert_tick)
static void player_mode_note(void)
{
    if (s_pm.step == 1 && (sprites_frames_released() || now_ms() - s_pm.at > 1000)) {
        s_pm.free1 = psram_free_kb();
        s_pm.blk1 = psram_blk_kb();
        s_pm.step = 2;
        ESP_LOGI(TAG, "player mode: PSRAM free %u KB (largest %u KB) released", s_pm.free1, s_pm.blk1);
    } else if (s_pm.step == 3 && now_ms() - s_pm.at >= 300 && (!sprites_frames_released() || now_ms() - s_pm.at > 3000)) {
        bool back = !sprites_frames_released();
        perf_note("{\"k\":\"playermode\",\"on_ms\":%d,\"free_before_kb\":%u,\"largest_before_kb\":%u,"
                  "\"free_released_kb\":%u,\"largest_released_kb\":%u,\"free_rebuilt_kb\":%u,\"largest_rebuilt_kb\":%u,\"pal_back\":%s}",
                  (int)(s_pm.at - s_pm.on_at), s_pm.free0, s_pm.blk0, s_pm.free1, s_pm.blk1, psram_free_kb(), psram_blk_kb(),
                  back ? "true" : "false");
        s_pm.step = 0;
    }
}

static void free_all(void)   // display lock held
{
    if (s_root) lv_obj_delete(s_root);
    s_root = s_img = s_shade = s_wait_txt = s_wait_sub = s_where = s_line = s_hint = s_ring = s_words = s_grab = NULL;
    s_clip_wait = false;
    s_drag = false;
    if (s_px) {
        lv_image_cache_drop(&s_dsc);
        heap_caps_free(s_px);
        s_px = NULL;
    }
    s_leaving = false;
    s_opening = false;
    player_mode(false);   // rebuilt before the pal is uncovered, and before Messages opens (grab_gone_cb, tell_cb)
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
    if (s_opening) {   // still growing in: it turns round from where it is
        s_opening = false;
        lv_anim_delete(s_img, img_scale_cb);
        lv_anim_delete(s_img, y_cb);
        lv_anim_delete(s_root, bg_opa_cb);
    }
    lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_where, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    if (s_words) lv_obj_add_flag(s_words, LV_OBJ_FLAG_HIDDEN);
    if (s_ring) lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    s_clip_wait = false;
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    if (!slide) { free_all(); return; }
    player_mode(false);   // the pal's frames come back while the picture shrinks away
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
    lv_anim_set_values(&a, lv_obj_get_style_bg_opa(s_root, 0), LV_OPA_TRANSP);   // from where it is (an open cut short)
    lv_anim_set_completed_cb(&a, gone_cb);
    lv_anim_start(&a);
}

// Opens like it closes (owner, 19 Dec): the exact reverse of leave(). The still grows down from the
// stack's place at the top while the black fades in, 300 ms; the pill, Tell Puffs, the rim and the
// grabber come once it has landed, and only then is the pal covered and player mode on.
#define CAM_OPEN_MS 300
static void open_done_cb(lv_anim_t *a)
{
    (void)a;
    if (!s_opening) return;
    s_opening = false;
    if (!s_root || s_leaving) return;
    if (s_words) lv_obj_remove_flag(s_words, LV_OBJ_FLAG_HIDDEN);
    if (s_ring) lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    if (s_hint) lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    if (s_grab) lv_obj_remove_flag(s_grab, LV_OBJ_FLAG_HIDDEN);
    if (!s_over_app) avatar_cover(true);   // the pal stops drawing under it
    player_mode(true);
}
static void open_anim(void)   // display lock held, s_root built
{
    s_opening = true;
    if (s_words) lv_obj_add_flag(s_words, LV_OBJ_FLAG_HIDDEN);
    if (s_ring) lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    if (s_hint) lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    if (s_grab) lv_obj_add_flag(s_grab, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_duration(&a, CAM_OPEN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (s_px) {   // a still: it grows in from the top (no still: only the black fades in)
        int32_t full = CAM_STILL_PX >= CAM_ALERT_PX ? LV_SCALE_NONE : 466 * 256 / CAM_STILL_PX;
        lv_image_set_scale(s_img, 40);
        lv_obj_set_y(s_img, -190);
        lv_anim_set_var(&a, s_img);
        lv_anim_set_exec_cb(&a, img_scale_cb);
        lv_anim_set_values(&a, 40, full);
        lv_anim_start(&a);
        lv_anim_set_exec_cb(&a, y_cb);
        lv_anim_set_values(&a, -190, 0);
        lv_anim_start(&a);
    }
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, 0);
    lv_anim_set_var(&a, s_root);
    lv_anim_set_exec_cb(&a, bg_opa_cb);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_completed_cb(&a, open_done_cb);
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

// The grabber (owner, 19 Dec 11:25 AM, mockup camera-player-close.png C): press at the bottom and
// drag up; the player follows the finger, and let go past CAM_GRAB_GO px it slides away into
// Messages at this alert. Short of that it springs back.
static void root_y_cb(void *o, int32_t v) { lv_obj_set_y(o, v); }
static char s_grab_id[24];
// Off the top: the player goes first, then Messages opens, the same order as Tell Puffs (19 Dec
// 2:26 PM: opening Messages while the sliding player still existed crashed the keychain)
static void grab_gone_cb(lv_anim_t *a)
{
    (void)a;
    free_all();
    if (*s_grab_id) watch_open_alert_messages(s_grab_id);
    s_grab_id[0] = 0;
}
static int64_t s_drag_at;   // the last finger move of a grabber drag
static void drag_end(void);
static void drag_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSING) {   // released, or the press lost: the drag ends either way
        // (19 Dec 2:26 PM: a lost press left the player stuck halfway up, and every tap ignored)
        if (s_drag) drag_end();
        return;
    }
    if (s_leaving || s_opening || !s_grab || s_down.y < 466 - CAM_GRAB_ZONE) return;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int32_t dy = p.y - s_down.y;
    if (!s_drag && dy > -8) return;
    s_drag = true;
    s_drag_at = now_ms();
    s_drag_dy = dy < 0 ? dy : 0;
    lv_obj_set_y(s_root, s_drag_dy);   // 1:1 with the finger
}
static void drag_end(void)   // display lock held
{
    s_drag = false;
    if (!s_root) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_root);
    lv_anim_set_exec_cb(&a, root_y_cb);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_delete(s_root, root_y_cb);   // never two slides on the same player
    if (s_drag_dy < -CAM_GRAB_GO) {
        snprintf(s_grab_id, sizeof(s_grab_id), "%s", s_id);
        s_leaving = true;
        camplay_stop(s_img);
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
        lv_anim_set_values(&a, s_drag_dy, -466);
        lv_anim_set_duration(&a, 220);
        lv_anim_set_completed_cb(&a, grab_gone_cb);
    } else {
        lv_anim_set_values(&a, s_drag_dy, 0);
        lv_anim_set_duration(&a, 240);
    }
    lv_anim_start(&a);
}

static void tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || s_opening || s_drag || !was_tap()) return;
    leave(false);   // the player is the one view (owner, 19 Dec 8:37 AM): a tap closes it, back where you were
}

// Tell Puffs (owner, 18 Dec 6:51 AM, mockup firmware/mockups/camera-teach.png A): the one
// button on the full screen. Messages opens with this alert in it and listens, like Ask; what
// you say about it ("that's the mail truck") the Mac remembers for the next camera alert.
static void tell_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || s_opening || !was_tap()) return;
    char id[24];
    snprintf(id, sizeof(id), "%s", s_id);
    leave(false);
    watch_open_alert_listen(id);
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (s_drag || (s_grab && s_down.y >= 466 - CAM_GRAB_ZONE)) return;   // the grabber's drag handles it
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
        lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);
        // the still at once, filling the round screen; the clip plays once it's all on the SD card
        // (owner, 19 Dec 9:27 AM: "show a static image first while it's caching"; frames read
        // from the card, never one Wi-Fi request per frame, which played at a crawl)
        s_clip_wait = true;
        s_clip_tries = 0;
        s_still_at = now_ms();
    } else if (!s_px && s_over_app) {   // opened with no still kept (an older event): its clip anyway
        // ...and says so at once, never a dark square breathing forever (owner, 19 Dec 3:54 PM: the 3:42
        // Front Yard alert had no picture: both live view tries failed). The clip still gets its try.
        lv_anim_delete(s_shade, shimmer_cb);
        lv_obj_set_style_bg_color(s_shade, lv_color_hex(0x161618), 0);
        lv_label_set_text(s_wait_txt, "No picture this time");
        lv_obj_align(s_wait_txt, LV_ALIGN_CENTER, 0, -12);
        lv_obj_remove_flag(s_wait_txt, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_wait_sub, LV_OBJ_FLAG_HIDDEN);
        s_clip_wait = true;
        s_clip_tries = 0;
        s_still_at = now_ms();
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

// A small mic drawn from LVGL parts (the fonts have no mic glyph): capsule, cradle, stem. 16 x 22 px.
static void mic_glyph(lv_obj_t *parent)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 16, 22);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *cap = lv_obj_create(box);
    lv_obj_remove_style_all(cap);
    lv_obj_set_size(cap, 8, 13);
    lv_obj_set_style_radius(cap, 4, 0);
    lv_obj_set_style_bg_color(cap, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
    lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_t *cradle = lv_arc_create(box);
    lv_obj_remove_style(cradle, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(cradle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(cradle, 14, 14);
    lv_obj_set_style_arc_width(cradle, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(cradle, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(cradle, 2, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(cradle, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(cradle, true, LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(cradle, 0, 0);
    lv_arc_set_bg_angles(cradle, 0, 180);
    lv_arc_set_angles(cradle, 0, 180);   // the U under the capsule
    lv_obj_align(cradle, LV_ALIGN_TOP_MID, 0, 3);
    lv_obj_t *stem = lv_obj_create(box);
    lv_obj_remove_style_all(stem);
    lv_obj_set_size(stem, 2, 5);
    lv_obj_set_style_bg_color(stem, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(stem, LV_OPA_COVER, 0);
    lv_obj_align(stem, LV_ALIGN_BOTTOM_MID, 0, 0);
}

static void show(const char *id, const char *where, const char *line, uint16_t *px, bool over_app, bool opened)   // display lock held
{
    free_all();
    s_over_app = over_app;
    s_opened = opened;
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
    lv_obj_add_event_cb(s_root, drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_root, drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_root, drag_cb, LV_EVENT_PRESS_LOST, NULL);   // a lost press ends the drag too (never stuck mid-way)
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_PRESS_LOCK);   // the press stays the player's while it moves under the finger
    s_drag = false;

    s_shade = lv_obj_create(s_root);   // the picture's square: it shimmers until the still lands
    lv_obj_remove_style_all(s_shade);
    lv_obj_set_size(s_shade, CAM_FULL_PX, CAM_FULL_PX);
    lv_obj_center(s_shade);
    lv_obj_set_style_radius(s_shade, 6, 0);
    lv_obj_set_style_bg_color(s_shade, lv_color_hex(0x161618), 0);
    lv_obj_set_style_bg_opa(s_shade, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_shade, LV_OBJ_FLAG_CLICKABLE);
    s_wait_txt = text(s_shade, &inter_semibold_20, 0x8A8A90, "");   // no words while it comes (19 Dec 9:27 AM): the shimmer says it
    lv_obj_center(s_wait_txt);
    s_wait_sub = text(s_shade, &inter_regular_17, 0x8A8A90, "The camera didn't answer");   // under "No picture this time"
    lv_obj_align(s_wait_sub, LV_ALIGN_CENTER, 0, 16);
    lv_obj_add_flag(s_wait_sub, LV_OBJ_FLAG_HIDDEN);

    // Full screen again (owner, 19 Dec 9:27 AM: "revert to the full screen where it fully took up
    // the round screen"): the picture fills the circle, the words sit on it in a dark pill
    s_img = lv_image_create(s_root);
    lv_obj_center(s_img);
    lv_obj_remove_flag(s_img, LV_OBJ_FLAG_CLICKABLE);
    set_picture(px);

    s_words = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_words);
    lv_obj_set_size(s_words, 300, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(s_words, 22, 0);
    lv_obj_set_style_bg_color(s_words, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_words, 160, 0);
    lv_obj_set_style_pad_ver(s_words, 8, 0);
    lv_obj_set_flex_flow(s_words, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_words, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(s_words, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(s_words, LV_ALIGN_BOTTOM_MID, 0, CAM_WORDS_Y);   // corners ~12 px inside the round edge (owner, 19 Dec 11:19 AM)
    s_line = text(s_words, &inter_semibold_22, 0xFFFFFF, line);   // Google's words
    lv_obj_set_width(s_line, 276);
    lv_label_set_long_mode(s_line, LV_LABEL_LONG_WRAP);   // Claude's whole line as the title: two lines when it needs them (40 chars max from the Mac)
    // the place, then Claude's line once it's ready: ONE line, dots before the round edge
    s_where = text(s_words, &inter_regular_17, 0xD0D0D5, where);
    lv_obj_set_width(s_where, CAM_LINE2_W);
    lv_label_set_long_mode(s_where, LV_LABEL_LONG_DOT);
    lv_obj_add_flag(s_where, LV_OBJ_FLAG_HIDDEN);   // the title alone says what happened (owner, 19 Dec 12:48 PM: no duplicates)

    // the line round the rim (owner, 19 Dec 9:27 AM, then 11:20 AM): it fills with the clip as it
    // plays, on every player; empty while only the still is up
    {
        s_ring = lv_arc_create(s_root);
        lv_obj_set_size(s_ring, 466, 466);
        lv_obj_center(s_ring);
        lv_obj_remove_style(s_ring, NULL, LV_PART_KNOB);
        lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_arc_opa(s_ring, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_arc_width(s_ring, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(s_ring, lv_color_white(), LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_INDICATOR);
        lv_arc_set_bg_angles(s_ring, 0, 360);
        lv_arc_set_rotation(s_ring, 270);   // from 12 o'clock
        lv_arc_set_angles(s_ring, 0, 0);
    }

    // Tell Puffs (or "Tap to close" over the Cameras app) on the picture's top left
    s_hint = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_hint);
    lv_obj_set_size(s_hint, LV_SIZE_CONTENT, 40);
    lv_obj_set_style_radius(s_hint, 20, 0);
    lv_obj_set_style_bg_color(s_hint, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_hint, 140, 0);
    lv_obj_set_style_pad_hor(s_hint, 16, 0);
    lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_flex_flow(s_hint, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_hint, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_hint, 8, 0);
    if (!(over_app && !opened)) mic_glyph(s_hint);   // a mic before Tell Puffs (owner, 19 Dec 11:19 AM)
    text(s_hint, &inter_semibold_20, 0xFFFFFF, over_app && !opened ? "Tap to close" : "Tell Puffs");
    lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 40);   // top centre: inside the round edge
    if (over_app && !opened) {   // a replay over the Cameras app: a tap anywhere goes back to it
        lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_add_flag(s_hint, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s_hint, 16);
        ui_press_add(s_hint);   // the shared squish (and tap click): you can see the tap landed
        lv_obj_add_event_cb(s_hint, down_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(s_hint, tell_cb, LV_EVENT_CLICKED, NULL);
    }


    if (!(over_app && !opened)) {   // the grabber: swipe up into Messages (not over the Cameras app)
        s_grab = lv_obj_create(s_root);
        lv_obj_remove_style_all(s_grab);
        lv_obj_set_size(s_grab, 72, 6);
        lv_obj_set_style_radius(s_grab, 3, 0);
        lv_obj_set_style_bg_color(s_grab, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_grab, 200, 0);
        lv_obj_remove_flag(s_grab, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(s_grab, LV_ALIGN_BOTTOM_MID, 0, -24);
    }

    s_shown_at = now_ms();
    s_leaving = false;
    open_anim();   // the pal is covered and player mode on once it has landed (open_done_cb)
    ESP_LOGI(TAG, "camera alert %s full screen: %s", id, where);
}

void cam_alert_tick(void)
{
    char id[24], where[164], line[164];
    uint16_t *px = NULL;
    int64_t at = 0;
    bool set, force, update, opened;
    take_offer(id, where, line, &px, &at, &set, &force, &update, &opened);

    bool talking = talk_busy();
    bsp_display_lock(-1);
    if (set && update) {   // the still and Claude's line for an alert already here
        if (s_root && !s_leaving && !strcmp(s_id, id)) {
            lv_label_set_text(s_line, line);
            lv_label_set_text(s_where, where);
            if (s_px && px) heap_caps_free(px);   // the same still again (Claude's line came): the clip isn't restarted
            else set_picture(px);
            px = NULL;
            ESP_LOGI(TAG, "camera alert %s: picture %s", id, s_px ? "in" : "still coming");
        } else if (s_wait.set && !strcmp(s_wait.id, id)) {
            memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
            if (px) {
                if (!s_wait.px) s_wait.at = now_ms();   // the picture's here: a live alert's clock starts now
                else heap_caps_free(s_wait.px);
                s_wait.px = px; px = NULL;
            }
        }   // else gone already: the stack and Messages have their own picture
        set = false;
    }
    if (set) {   // a newer alert replaces one still waiting for the screen
        if (s_wait.px) heap_caps_free(s_wait.px);
        memcpy(s_wait.id, id, sizeof(id)); memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
        s_wait.px = px; s_wait.at = at; s_wait.force = force; s_wait.opened = opened; s_wait.set = true; s_wait.wake_asked = false; s_wait.try_at = 0;
        px = NULL;
    }
    // A live alert opens only with its picture (owner, 19 Dec 10:08 AM: ~10 s of black with the rim
    // already running). Google's words alone are the card in the stack; the takeover, its wake and
    // its 30 s rim wait for the still, and if none comes in CAM_STILL_WAIT_MS it stays the card.
    if (s_wait.set && !s_wait.force && !s_wait.px) {
        if (now_ms() - s_wait.at > CAM_STILL_WAIT_MS) {
            ESP_LOGI(TAG, "camera alert %s: card only (no picture in %d s)", s_wait.id, CAM_STILL_WAIT_MS / 1000);
            s_wait.set = false;
        }
    } else if (s_wait.set) {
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
            // A live event takes over from ANY screen, the clip playing (owner, 19 Dec 8:50 AM: "if
            // puffs is next to me, I want puffs to show me what's happening"); a missed one is the
            // card you tap. Only an ask in progress holds it, and past CAM_ALERT_WAIT_MS it's the card.
            bool touching = finger_down();
            if (s_wait.force || (!talking && !touching)) {
                show(s_wait.id, s_wait.where, s_wait.line, s_wait.px, s_wait.force, s_wait.opened);
                s_wait.px = NULL;
                s_wait.set = false;
            } else if (now_ms() - s_wait.try_at > CAM_ALERT_WAIT_MS) {
                ESP_LOGI(TAG, "camera alert %s: card only (%s)", s_wait.id, talking ? "an ask was on" : "a finger stayed down");
                px = s_wait.px; s_wait.px = NULL; s_wait.set = false;
            }
        } else if (what == CAM_DROP) {
            ESP_LOGI(TAG, "camera alert %s: card only (%s)", s_wait.id, quiet ? "quiet hours" : "screen stayed dark");
            px = s_wait.px; s_wait.px = NULL; s_wait.set = false;
        }
    }
    if (s_root && !s_leaving && !s_opening && s_img) {   // growing in: its animation has the scale, the clip waits
        // whatever is shown fills the circle: the 352 px still scaled once, the 464 px clip 1:1
        const lv_image_dsc_t *src = lv_image_get_src(s_img);
        if (src && src->header.w) {
            int32_t want = src->header.w >= CAM_ALERT_PX ? LV_SCALE_NONE : 466 * 256 / src->header.w;
            if (lv_image_get_scale(s_img) != want) lv_image_set_scale(s_img, want);
        }
        if (s_clip_wait && now_ms() >= s_clip_retry_at && (camplay_cached(s_id) || now_ms() - s_still_at > 8000)) {   // on the card (or it never will be: from the Mac)
            s_clip_wait = false;
            // one you opened loops until you close it (owner, 19 Dec 11:20 AM); a live one plays once
            camplay_start(s_img, s_id, CAMPLAY_FULL, s_px ? &s_dsc : NULL, s_opened ? 0 : 1);
            if (camplay_playing(s_img)) {
                camplay_set_ring(s_ring);
                lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);   // a clip after all: "No picture this time" goes (the square with it)
            }
            else if (s_clip_tries++ < 5) { s_clip_wait = true; s_clip_retry_at = now_ms() + 1000; }   // no room yet: again in 1 s
        }
    }
    if (s_drag && s_root && now_ms() - s_drag_at > CAM_GRAB_STALE_MS) drag_end();   // no finger news: never stuck halfway
    if (s_root && !s_leaving && !s_drag) {   // not mid-drag: your finger has it
        int64_t on = now_ms() - s_shown_at;
        if (!s_opened && on >= CAM_ALERT_MS) leave(true);   // the player you opened stays until you close it
        else if (!app_screen_awake() || talking) leave(false);   // over any screen: only sleep or an ask ends it early

    }
    player_mode_note();
    bsp_display_unlock();
    if (px) heap_caps_free(px);
}
