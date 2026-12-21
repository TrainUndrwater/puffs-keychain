// Camera alerts, full screen: see cam_alert.h.
#include "cam_alert.h"
#include "ui_drag.h"
#include "ui_sheet_pull.h"
#include "voicechat_logic.h"
#include "voicechat.h"
#include "gesture_physics.h"
#include "camplay.h"
#include "cam_alert_logic.h"
#include "ui_press.h"
#include "ui_micro.h"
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
#include "use_log.h"

LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_regular_17);

static const char *TAG = "camalert";
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// the offer, handed over from the watch worker
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static struct { char id[24], where[164], line[164]; uint16_t *px; int side; int64_t at; bool set, force, update, opened; } s_offer;

// what's on screen
// The still (owner, 18 Dec 5:21 PM "Sharp still + Live on tap", camera-still-live.png): Google's
// words in ~2 s over a shimmering square, then the Mac's one sharp picture at its exact size
#define CAM_FULL_PX CAM_STILL_PX   // drawn 1:1, never stretched
static lv_obj_t *s_root, *s_img, *s_shade, *s_wait_txt, *s_wait_sub, *s_where, *s_line, *s_hint, *s_ring, *s_words;
static int64_t s_clip_retry_at;
static int s_clip_tries;   // clip starts refused (no room): a few more, a second apart
static bool s_clip_wait;   // the still is up; the clip starts once it's on the SD card (smooth, no Wi-Fi per frame)
static int64_t s_still_at;
static uint16_t *s_px;     // the CAM_STILL_PX still, ours (NULL when it came at full size)
// The still came decoded at full size (owner's 17:35 alert, 20 Dec: 10.6 fps; the small still took the room the
// slide's buffer needed): it lives in the clip's first buffer (camplay_adopt), and camplay frees it
static bool s_px_full;
static bool have_still(void) { return s_px || s_px_full; }
static const char *s_still_how = "none";   // for the open line
static lv_image_dsc_t s_dsc;
static char s_id[24];
static int64_t s_shown_at;
static bool s_leaving;
static bool s_over_app;   // a replay from the Cameras app: the pal stays covered (the app is over it)
static bool s_drag;       // a finger is pushing it up (ui_sheet_pull)
static bool s_opened;     // the player, opened from the stack or Messages: closes back to it
static bool s_opening;    // growing in from the top (the reverse of leave): no taps, no drags, no clip yet
// an alert waiting for the screen: plugged in, it wakes it; on battery, until you wake it (5 min)
static struct { char id[24], where[164], line[164]; uint16_t *px; int side; int64_t at, try_at; bool set, force, wake_asked, opened; } s_wait;

static void take_offer(char *id, char *where, char *line, uint16_t **px, int *side, int64_t *at, bool *set, bool *force, bool *update, bool *opened)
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
        *side = s_offer.side;
        *at = s_offer.at;
        s_offer.set = false;
        s_offer.px = NULL;
    }
    taskEXIT_CRITICAL(&s_lock);
}

static void offer(const char *id, const char *where, const char *line, uint16_t *px, int side, bool force, bool update, bool opened)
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
    s_offer.side = side;
    s_offer.at = now_ms();
    s_offer.set = true;
    s_offer.force = force;
    s_offer.update = update;
    s_offer.opened = opened;
    taskEXIT_CRITICAL(&s_lock);
    if (old) heap_caps_free(old);
}
void cam_alert_offer(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, CAM_STILL_PX, false, false, false); }
void cam_alert_replay(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, CAM_STILL_PX, true, false, false); }
void cam_alert_update(const char *id, const char *where, const char *line, uint16_t *px, int side) { offer(id, where, line, px, side, false, true, false); }
void cam_alert_play(const char *id, const char *where, const char *line, uint16_t *px, int side) { offer(id, where, line, px, side, true, false, true); }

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

static void slide_pic_drop(void);
static int64_t s_fold_at;   // Tell Puffs' move into Messages is on (below)
static float s_y;   // the player's offset while a finger (or its let-go) moves it
// Closed with its clip still to come: say why (20 Dec 6:54 PM: one never moved in 2.7 s and the log had nothing)
static void clip_never(void)
{
    if (!s_clip_wait) return;
    int ms = 0;
    const char *doing = watch_worker_doing(&ms);
    use_log("camera clip: %d tries in %d ms, never started (card %s, worker: %s for %d ms, PSRAM largest %u KB)",   // the line is cut at ~120: what matters first
            s_clip_tries, (int)(now_ms() - s_still_at), camplay_cached(s_id) ? "yes" : "no", doing, ms,
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static void free_all(void)   // display lock held
{
    clip_never();
    gp_spring_stop(&s_y);
    s_y = 0;
    s_fold_at = 0;
    slide_pic_drop();   // before the image goes
    if (s_root) lv_obj_delete(s_root);
    camplay_unreserve();   // a clip never started: its buffers back
    s_root = s_img = s_shade = s_wait_txt = s_wait_sub = s_where = s_line = s_hint = s_ring = s_words = NULL;
    s_clip_wait = false;
    s_drag = false;
    if (s_px) {
        lv_image_cache_drop(&s_dsc);
        heap_caps_free(s_px);
        s_px = NULL;
    }
    s_px_full = false;
    s_still_how = "none";
    s_leaving = false;
    s_opening = false;
    player_mode(false);   // rebuilt before the pal is uncovered, and before Messages opens (grab_gone_cb, tell_cb)
    sprites_hold(SPRITES_HOLD_CAM, false);
    if (!s_over_app) avatar_cover(false);
}

static void slide_log(void);
static void gone_cb(lv_anim_t *a) { (void)a; slide_log(); free_all(); }
#define CAM_OPEN_MS 300

// 30 s are up (or a swipe up, an ask, a panel): the picture shrinks up into the stack's
// place at the top; the black behind it fades, and home is back
// The 352 px still, scaled once (bilinear) into one of the clip's own frame buffers, taken ahead
// (camplay_reserve): no picture of its own, so no extra PSRAM and nothing new to fragment it (GF, 20 Dec:
// a separate 464 px still per open took the largest block from 656 to 240 KB over 18 opens). The player
// slides that 1:1; the clip's first frame replaces it once it lands; closing, the frame on screen (in a clip
// buffer too) slides away and is freed.
// The player slides as one still picture (owner 20 Dec 12:33 PM: "very laggy" from Cameras > Today). It used to
// grow from the badge (the picture re-scaled every frame) while the black faded in over the pal, which kept
// drawing under it. Now: the still is scaled once into a clip buffer (still_into), the whole player slides down opaque on
// a held pal, and the clip starts only once it has landed; leaving, the clip's frame on screen is frozen into
// that picture and slid up. One "camera player open/close: N fps" line each.
static int s_slide_steps;
static lv_image_dsc_t s_slide_dsc;   // the sliding picture: the still in a reserved clip buffer, or the frozen frame
static uint16_t *s_slide_own;        // the frozen frame (camplay_take_frame): ours to free
static void slide_pic(const uint16_t *px)   // display lock held
{
    lv_image_cache_drop(&s_slide_dsc);
    s_slide_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                    .w = CAM_ALERT_PX, .h = CAM_ALERT_PX, .stride = CAM_ALERT_PX * 2 },
        .data_size = CAM_ALERT_PX * CAM_ALERT_PX * 2, .data = (const uint8_t *)px };
    lv_image_set_src(s_img, &s_slide_dsc);
    lv_image_set_scale(s_img, LV_SCALE_NONE);
}
static void slide_pic_drop(void)   // display lock held: back to the still (s_img may be gone)
{
    if (s_img && s_slide_dsc.data && lv_image_get_src(s_img) == &s_slide_dsc) lv_image_set_src(s_img, s_px ? &s_dsc : NULL);
    lv_image_cache_drop(&s_slide_dsc);
    s_slide_dsc.data = NULL;
    heap_caps_free(s_slide_own);
    s_slide_own = NULL;
}
static int64_t s_slide_t0;
static bool s_slide_open;
static void slide_y_cb(void *o, int32_t v) { s_slide_steps++; lv_obj_set_y(o, v); }
static void slide_log(void)
{
    int ms = (int)(now_ms() - s_slide_t0);
    if (ms > 0 && s_slide_steps > 1)
        use_log("camera player %s: %d.%d fps (%d frames in %d ms), still %d px (%s)", s_slide_open ? "open" : "close",
                s_slide_steps * 1000 / ms, s_slide_steps * 10000 / ms % 10, s_slide_steps, ms,
                s_slide_dsc.data ? CAM_ALERT_PX : s_px ? (int)s_dsc.header.w : 0, s_still_how);
}
static void slide(int32_t from, int32_t to, bool open, lv_anim_ready_cb_t done)
{
    sprites_hold(SPRITES_HOLD_CAM, true);   // the pal below holds its frame while the player moves
    s_slide_steps = 0;
    s_slide_t0 = now_ms();
    s_slide_open = open;
    gp_spring_stop(&s_y);   // never two slides on the same player
    lv_anim_delete(s_root, slide_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_root);
    lv_anim_set_exec_cb(&a, slide_y_cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, open ? CAM_OPEN_MS : 280);
    lv_anim_set_path_cb(&a, open ? lv_anim_path_ease_out : lv_anim_path_ease_in);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}
// the clip's frame on screen into the still, so what slides away is what you were watching
static void freeze_frame(void)   // display lock held
{
    int side = 0;
    uint16_t *f = camplay_take_frame(s_img, &side);   // the frame on screen is ours now; the clip's other buffer goes
    if (f && side == CAM_ALERT_PX) { slide_pic_drop(); s_slide_own = f; slide_pic(f); return; }
    heap_caps_free(f);
    if (!s_slide_dsc.data && s_px) lv_image_set_src(s_img, &s_dsc);   // no clip: the still (or its slide picture) stays
}
static void parts_hide(void)   // display lock held: only the picture is left, on its last frame
{
    s_leaving = true;
    if (s_opening) s_opening = false;   // still sliding in: it turns round from where it is (slide() takes over)
    lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_where, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    if (s_words) lv_obj_add_flag(s_words, LV_OBJ_FLAG_HIDDEN);
    if (s_ring) lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    clip_never();
    s_clip_wait = false;
    freeze_frame();       // the clip stops on the frame you saw; its two buffers go back first...
    ui_sheet_grabber(s_root, -1);
}
static void leave_begin(void)   // display lock held: what goes is one still picture, home under it
{
    parts_hide();
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    player_mode(false);   // ...so the pal's frames have room to come back while the picture slides up
    if (!s_over_app) avatar_cover(false);   // home (or the app) is under it as it goes
    sprites_hold(SPRITES_HOLD_CAM, true);   // the pal below holds its frame while the player moves
}
static void leave(bool slide_away)   // display lock held
{
    if (!s_root || s_leaving) return;
    if (!slide_away) { s_leaving = true; s_opening = false; free_all(); return; }
    leave_begin();
    slide(lv_obj_get_y(s_root), -466, false, gone_cb);
}

// Opens like it closes (owner, 19 Dec): the exact reverse of leave(). The still grows down from the
// stack's place at the top while the black fades in, 300 ms; the pill, Tell Puffs, the rim and the
// grabber come once it has landed, and only then is the pal covered and player mode on.
static void open_done_cb(lv_anim_t *a)
{
    (void)a;
    if (!s_opening) return;
    slide_log();
    s_opening = false;
    if (!s_root || s_leaving) return;
    if (s_words) lv_obj_remove_flag(s_words, LV_OBJ_FLAG_HIDDEN);
    if (s_ring) lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    if (s_hint) lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    ui_sheet_grabber(s_root, UI_SHEET_GRAB_BOTTOM);   // the shared bar, mirrored: a top sheet goes up
    if (!s_over_app) avatar_cover(true);   // the pal stops drawing under it
    sprites_hold(SPRITES_HOLD_CAM, false);   // the cover holds it now
    player_mode(true);
}
static void open_anim(void)   // display lock held, s_root built
{
    s_opening = true;
    if (s_words) lv_obj_add_flag(s_words, LV_OBJ_FLAG_HIDDEN);
    if (s_ring) lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    if (s_hint) lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    uint16_t *buf = s_px ? camplay_reserve() : NULL;   // the clip's buffers now: the still goes into one, scaled once
    if (buf) { cam_still_into(buf, s_px); slide_pic(buf); s_still_how = "352 enlarged"; }
    else if (s_px) {   // no room: the still, scaled
        lv_image_set_scale(s_img, 466 * 256 / (int32_t)s_dsc.header.w);
        s_still_how = "352 fallback";
    }   // s_px_full: already in the clip's buffer and on s_img (set_picture)
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);   // opaque all the way: nothing blends over the pal
    lv_obj_set_y(s_root, -466);
    slide(-466, 0, true, open_done_cb);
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

// The finger (ui_sheet_pull, shared with Alerts): pushed up from anywhere, the player follows it 1:1; past a third, or
// flicked, it goes on up and you're back where you were (owner 20 Dec 12:35 PM), else it springs back.
static bool push_can(lv_point_t p0) { (void)p0; return s_root && !s_leaving && !s_opening; }
static void root_y(void *o, int32_t v) { (void)o; s_y = v; if (s_root) lv_obj_set_y(s_root, v); }
static void push_begin(void) { gp_spring_stop(&s_y); s_drag = true; }
static void push_move(int32_t y) { if (s_drag) root_y(NULL, y); }   // it went meanwhile (free_all): left alone
static void push_gone(void *o) { (void)o; free_all(); }
static void push_end(bool gone, float v)
{
    bool ours = s_drag && s_root && !s_leaving;
    s_drag = false;
    if (!ours) return;
    if (gone) leave_begin();   // the frame you saw goes up; home (or the app) is under it
    gp_spring(&s_y, root_y, gone ? push_gone : NULL, s_y, gone ? -466 : 0, v, UI_SHEET_RESPONSE, UI_SHEET_DAMPING);
}
static const ui_sheet_pull_t PLAYER_PULL = { UI_SHEET_UP, 3, push_can, push_begin, push_move, push_end };

static void tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || s_opening || s_drag || !was_tap()) return;
    ui_micro_tap();   // the whole screen is the button: the tap hook skips it (20 Dec 7:01 PM)
    leave(false);   // the player is the one view (owner, 19 Dec 8:37 AM): a tap closes it, back where you were
}

// Tell Puffs (owner, 18 Dec 6:51 AM, mockup firmware/mockups/camera-teach.png A): the one
// button on the full screen. Messages opens with this alert in it and listens, like Ask; what
// you say about it ("that's the mail truck") the Mac remembers for the next camera alert.
static void tell_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || s_opening || !was_tap()) return;
    cam_alert_tell();   // Messages under the player before it goes: it used to close onto home first (20 Dec 3:25 PM)
}

// A talk press while the camera player is up (owner 20 Dec 3:25 PM: it only collapsed the video): as Tell Puffs,
// the player goes at once and Messages opens at this alert, listening (the voice strip and send arrow there).
// Any task: takes the display lock. false: no player, the press is an ordinary ask.
//
// The frame on screen goes into its card in Messages (owner 20 Dec 6:19 PM), the way the voice strip goes into your
// bubble (voicechat.c): one picture we paint ourselves, moved over Messages; nothing scaled by LVGL, no clip decoding.
// Messages rises with it on the sheets' own spring (nav_chat_fold_in), one progress for both. No room for the two
// pictures (or no frame yet): Messages in place at once, as before.
static char s_fold_id[24];
static uint16_t *s_fold_out;         // the frozen frame's own buffer: each step's picture is painted into it
static int s_fold_cx, s_fold_cy;
static bool s_fold_rose;
static void fold_step(float v, const uint16_t *still, bool drawn)   // display lock held; still: the card's own copy, CAM_STILL_PX square
{
    if (!s_root || !s_fold_at) return;
    if (v > 0.98f && !s_fold_rose) { s_fold_rose = true; voicechat_rise(); }   // ~300 ms in: the strip comes up as it lands
    if (drawn) {   // nav draws the video with Messages, in one pass
        if (!lv_obj_has_flag(s_img, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(s_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!still) return;
    int x, y, side = cam_fold_at(v, s_fold_cx, s_fold_cy, &x, &y);
    cam_fold_px(s_fold_out, still, side);
    lv_image_cache_drop(&s_slide_dsc);
    s_slide_dsc.header.w = s_slide_dsc.header.h = side;   // (its stride stays the buffer's)
    lv_image_set_src(s_img, &s_slide_dsc);
    lv_obj_set_pos(s_img, x, y);
    lv_obj_invalidate(s_img);
}
static void fold_done(void)   // display lock held: the real card is under it, the same picture in the same place
{
    if (!s_fold_at) return;
    s_fold_at = 0;
    free_all();
    nav_chat_fold_landed();
    watch_open_alert_listen(s_fold_id);
}
static bool fold_begin(void)   // display lock held, the player up
{
    parts_hide();
    s_fold_out = (uint16_t *)s_slide_dsc.data;   // the clip's frame, or the still in a clip buffer: ours either way
    if (!s_fold_out) return false;
    uint16_t *still = heap_caps_aligned_alloc(16, CAM_STILL_PX * CAM_STILL_PX * 2 + 16, MALLOC_CAP_SPIRAM);
    if (!still) return false;
    vc_downscale565(s_fold_out, CAM_ALERT_PX, CAM_ALERT_PX, CAM_ALERT_PX, still, CAM_STILL_PX, CAM_STILL_PX);
    s_fold_at = now_ms();   // (the first step comes from inside nav_chat_fold_in)
    s_fold_rose = false;
    lv_obj_set_align(s_img, LV_ALIGN_TOP_LEFT);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_TRANSP, 0);
    if (nav_chat_fold_in(s_fold_id, lv_label_get_text(s_line), lv_label_get_text(s_where), still, &s_fold_cx, &s_fold_cy, fold_step, fold_done)) return true;
    s_fold_at = 0;   // (still is nav's: kept or freed)
    return false;
}

bool cam_alert_tell(void)
{
    if (!cam_alert_showing()) return false;
    bsp_display_lock(-1);
    bool up = s_root && !s_leaving;
    if (up) {
        if (s_opening) lv_anim_delete(s_root, slide_y_cb);
        gp_spring_stop(&s_y);
        lv_obj_set_y(s_root, 0);
        snprintf(s_fold_id, sizeof(s_fold_id), "%s", s_id);
        watch_close_now("a video to Messages");   // a video opened from Alerts: its sheet is over Messages, and would show through
        bool fold = fold_begin();
        use_log("camera player: Tell Puffs or a talk press, to Messages listening (%s)", fold ? "the frame into its card" : "at once");
        if (!fold) {
            nav_chat_open_over();   // Messages in place under the player first: no home between them
            free_all();
            nav_chat_fold_landed();
            watch_open_alert_listen(s_fold_id);
        }
    }
    bsp_display_unlock();
    return up;
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (s_drag) return;   // pushed up: ui_sheet_pull has it
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_active());
    if (d == LV_DIR_BOTTOM) leave(false);   // dismissed: the card stays in the stack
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

// the still into the square (px: side squared RGB565, taken), or the shimmer while it comes
static void set_picture(uint16_t *px, int side)   // display lock held
{
    if (!s_img) { if (px) heap_caps_free(px); return; }
    if (px) {
        camplay_stop(s_img);   // a clip playing over the old picture stops first (it points at it)
        lv_image_set_src(s_img, NULL);
        if (s_px) { lv_image_cache_drop(&s_dsc); heap_caps_free(s_px); s_px = NULL; }
        s_px_full = side > CAM_STILL_PX;
        if (s_px_full) {   // the clip's first buffer, holding the still: shown as it is
            camplay_adopt(px);
            slide_pic(px);
            s_still_how = "decoded at full size";
        } else {
            s_px = px;
            s_dsc = (lv_image_dsc_t){
                .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
                            .w = side, .h = side, .stride = side * 2 },
                .data_size = side * side * 2, .data = (const uint8_t *)px };
            lv_image_set_src(s_img, &s_dsc);
        }
        lv_anim_delete(s_shade, shimmer_cb);
        lv_obj_add_flag(s_wait_txt, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);
        // the still at once, filling the round screen; the clip plays once it's all on the SD card
        // (owner, 19 Dec 9:27 AM: "show a static image first while it's caching"; frames read
        // from the card, never one Wi-Fi request per frame, which played at a crawl)
        s_clip_wait = true;
        s_clip_tries = 0;
        s_still_at = now_ms();
    } else if (!have_still() && s_over_app) {   // opened with no still kept (an older event): its clip anyway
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
    } else if (!have_still()) {   // words first: the square breathes until the picture lands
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

static void show(const char *id, const char *where, const char *line, uint16_t *px, int side, bool over_app, bool opened)   // display lock held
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
    ui_sheet_pull_add(&PLAYER_PULL);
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
    set_picture(px, side);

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

    s_shown_at = now_ms();
    s_leaving = false;
    open_anim();   // the pal is covered and player mode on once it has landed (open_done_cb)
    ESP_LOGI(TAG, "camera alert %s full screen: %s", id, where);
}

void cam_alert_tick(void)
{
    char id[24], where[164], line[164];
    uint16_t *px = NULL;
    int side = CAM_STILL_PX;
    int64_t at = 0;
    bool set, force, update, opened;
    take_offer(id, where, line, &px, &side, &at, &set, &force, &update, &opened);

    bool talking = talk_busy();
    bsp_display_lock(-1);
    if (set && update) {   // the still and Claude's line for an alert already here
        if (s_root && !s_leaving && !strcmp(s_id, id)) {
            lv_label_set_text(s_line, line);
            lv_label_set_text(s_where, where);
            if (have_still() && px) heap_caps_free(px);   // the same still again (Claude's line came): the clip isn't restarted
            else set_picture(px, side);
            px = NULL;
            ESP_LOGI(TAG, "camera alert %s: picture %s", id, have_still() ? "in" : "still coming");
        } else if (s_wait.set && !strcmp(s_wait.id, id)) {
            memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
            if (px) {
                if (!s_wait.px) s_wait.at = now_ms();   // the picture's here: a live alert's clock starts now
                else heap_caps_free(s_wait.px);
                s_wait.px = px; s_wait.side = side; px = NULL;
            }
        }   // else gone already: the stack and Messages have their own picture
        set = false;
    }
    if (set) {   // a newer alert replaces one still waiting for the screen
        if (s_wait.px) heap_caps_free(s_wait.px);
        memcpy(s_wait.id, id, sizeof(id)); memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
        s_wait.px = px; s_wait.side = side; s_wait.at = at; s_wait.force = force; s_wait.opened = opened; s_wait.set = true; s_wait.wake_asked = false; s_wait.try_at = 0;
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
                show(s_wait.id, s_wait.where, s_wait.line, s_wait.px, s_wait.side, s_wait.force, s_wait.opened);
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
    // its spring was stopped: finished anyway. Never while it still moves (a 1.5 s limit counted the making-ready too,
    // and cut a slow one short: 20 Dec 6:42 PM, no "tell puffs fold" line)
    if (s_fold_at && (!nav_chat_fold_moving() || now_ms() - s_fold_at > 4000)) { use_log("tell puffs fold: cut short after %d ms", (int)(now_ms() - s_fold_at)); nav_chat_open_over(); fold_done(); }
    if (s_root && !s_leaving && !s_drag) {   // not mid-drag: your finger has it
        int64_t on = now_ms() - s_shown_at;
        if (!s_opened && on >= CAM_ALERT_MS) leave(true);   // the player you opened stays until you close it
        else if (!app_screen_awake() || talking) leave(false);   // over any screen: only sleep or an ask ends it early

    }
    player_mode_note();
    bsp_display_unlock();
    if (px) heap_caps_free(px);
}
