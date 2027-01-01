// Camera alerts, full screen: see cam_alert.h.
#include "bigbuf.h"   // the clip's ~430 KB buffers are the pool's (handed on to the face, not freed); bigbuf_put frees any other
#include "cam_alert.h"
#include "sdkconfig.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include "house_notes.h"
#endif
#include "ui_drag.h"
#include "ui_sheet_pull.h"
#include "voicechat_logic.h"
#include "voicechat.h"
#include "gesture_physics.h"
#include "camplay.h"
#include "calm_call_logic.h"
#include "live.h"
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
#include "pwrsleep.h"
#include "avatar.h"
#include "music.h"
#include "nav.h"
#include "talk.h"
#include "watch.h"
#include "perf.h"
#include "sprites.h"
#include "arena.h"   // arena_lend: the face's frame blocks lent while an app covers home (logged)
#include "use_log.h"
#include "ui_meas.h"   // the tear meter's player line (27 Dec)
#include "place_card.h"
#include "place_logic.h"
#include "place_qr.h"

LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_regular_17);
LV_FONT_DECLARE(inter_regular_15);

static const char *TAG = "camalert";
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// the offer, handed over from the watch worker
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static struct { char id[24], where[164], line[164]; uint16_t *px; int side; int64_t at; bool set, force, update, opened, still; } s_offer;

// what's on screen
// The still (18 Dec the sharp still first, live on a tap, camera-still-live.png): Google's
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
// An animated drawing (draw.c): its picture first, then its clip ("g" + gallery number, camplay_gallery_clip) looping
// over it. Set for that drawing's id just before its offer (s_lock); taken when its player is made
static char s_anim_for[24], s_anim_clip[12];
static char s_late_for[24], s_late_clip[12];   // cam_alert_anim_late: frames for the drawing already showing
static char s_clip_id[12];   // the player's clip when it isn't s_id: an animated drawing's, else ""
static int64_t s_shown_at;
static bool s_leaving;
static bool s_over_app;   // a replay from the Cameras app: the pal stays covered (the app is over it)
static bool s_drag;       // a finger is pushing it up (ui_sheet_pull)
static bool s_opened;     // the player, opened from the stack or Messages: closes back to it
static bool s_opening;    // growing in from the top (the reverse of leave): no taps, no drags, no clip yet
static bool s_still_only; // a drawing (draw.c): its picture only, no clip, no Add context; an x closes it
static bool s_still_words; // a place's map (place_card.c, ids "p..."): a still too, with its name and address in the pill
// an alert waiting for the screen: plugged in, it wakes it; on battery, until you wake it (5 min)
static struct { char id[24], where[164], line[164]; uint16_t *px; int side; int64_t at, try_at; bool set, force, wake_asked, opened, still; } s_wait;

static void take_offer(char *id, char *where, char *line, uint16_t **px, int *side, int64_t *at, bool *set, bool *force, bool *update, bool *opened, bool *still)
{
    taskENTER_CRITICAL(&s_lock);
    *set = s_offer.set;
    *still = s_offer.still;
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

static void offer_as(const char *id, const char *where, const char *line, uint16_t *px, int side, bool force, bool update, bool opened, bool still)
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
    s_offer.still = still;
    s_offer.opened = opened;
    taskEXIT_CRITICAL(&s_lock);
    if (old) bigbuf_put(old);
    pwrsleep_light_poke();
}
static void offer(const char *id, const char *where, const char *line, uint16_t *px, int side, bool force, bool update, bool opened)
{
    offer_as(id, where, line, px, side, force, update, opened, false);
}
void cam_alert_offer(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, CAM_STILL_PX, false, false, false); }
void cam_alert_replay(const char *id, const char *where, const char *line, uint16_t *px) { offer(id, where, line, px, CAM_STILL_PX, true, false, false); }
void cam_alert_update(const char *id, const char *where, const char *line, uint16_t *px, int side) { offer(id, where, line, px, side, false, true, false); }
void cam_alert_play(const char *id, const char *where, const char *line, uint16_t *px, int side) { offer(id, where, line, px, side, true, false, true); }
void cam_alert_picture(const char *id, const char *title, uint16_t *px, int side) { offer_as(id, "", title, px, side, true, false, true, true); }
// A new drawing's reveal: its id, asked for when (s_lock), taken by show() if it's that drawing soon after
static char s_reveal_id[24];
static int64_t s_reveal_at;
static bool s_reveal;   // the drawing on screen is its own reveal: it stays till a tap or a swipe, then Messages at it
static bool s_by_hand;  // ...closed by a finger on it (never by sleep, a talk press or another picture)
void cam_alert_reveal(const char *id, const char *title, uint16_t *px, int side)
{
    int64_t now = now_ms();
    taskENTER_CRITICAL(&s_lock);
    strlcpy(s_reveal_id, id ? id : "", sizeof(s_reveal_id));
    s_reveal_at = now;
    taskEXIT_CRITICAL(&s_lock);
    cam_alert_picture(id, title, px, side);
}

void cam_alert_set_anim(const char *id, const char *clip)
{
    taskENTER_CRITICAL(&s_lock);
    strlcpy(s_anim_for, id && clip ? id : "", sizeof(s_anim_for));
    strlcpy(s_anim_clip, clip ? clip : "", sizeof(s_anim_clip));
    taskEXIT_CRITICAL(&s_lock);
}

void cam_alert_anim_late(const char *id, const char *clip)
{
    taskENTER_CRITICAL(&s_lock);
    strlcpy(s_late_for, id && clip ? id : "", sizeof(s_late_for));
    strlcpy(s_late_clip, clip ? clip : "", sizeof(s_late_clip));
    taskEXIT_CRITICAL(&s_lock);
}

bool cam_alert_showing(void) { return s_root != NULL; }
bool cam_alert_waiting(void) { return s_offer.set || s_wait.set; }

// a finger on the screen (a drawer pull, a slider drag, a scroll): a live takeover waits for it to
// lift instead of landing mid-gesture; past CAM_ALERT_WAIT_MS it's the card (display lock held)

bool cam_quiet_now(void)
{
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    return cam_quiet_hours(t > 1700000000, lt.tm_hour, lt.tm_min);
}

// Player mode (memory audit 19 Dec #5): while the full-screen player covers everything, what's behind it
// goes back to PSRAM: the pal's frames, stage and quick-ask stills, the Messages card's still copy. Closing builds them again in the same order (the pal from
// the card, Messages' still when it's opened).
// Not the chat's backdrop bands (kept on purpose), not Wi-Fi, not the display buffers.
static bool s_player_mode;   // the one owner: on once per player, off once
EXT_RAM_BSS_ATTR static struct { int step; int64_t at, on_at; unsigned free0, blk0, free1, blk1; } s_pm;   // the perf note
static unsigned psram_free_kb(void) { return (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024); }
static unsigned psram_blk_kb(void) { return (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024); }
static bool s_room_one;   // the room made ahead is one face frame block (cam_alert_make_room_still), not player mode
static void room_one_end(void) { if (s_room_one) { s_room_one = false; arena_lend_one(false, 0); } }
static void player_mode(bool on)   // display lock held
{
    if (!on) room_one_end();   // the face takes its block back and moves again
    if (on == s_player_mode) return;
    s_player_mode = on;
    if (on) {
        s_pm = (typeof(s_pm)){ .step = 1, .at = now_ms(), .on_at = now_ms(), .free0 = psram_free_kb(), .blk0 = psram_blk_kb() };
        arena_lend(SPR_LEND_CAMERA, true);   // the player task lets go (it may be waiting for this lock)
        room_one_end();   // (after: the whole release comes first, the one block with it)
        nav_chat_camera_drop_px();
        ESP_LOGI(TAG, "player mode on: PSRAM free %u KB (largest %u KB) before", s_pm.free0, s_pm.blk0);
    } else {
        arena_lend(SPR_LEND_CAMERA, false);
        camplay_cam_closed();   // the JPEG workspace too (28 Dec: internal at 11 KB mid-call)
        s_pm.step = 3;
        s_pm.at = now_ms();
    }
}
// A drawing's full screen is decoded before its player exists (draw.c full_show): what the player would let go once it
// lands goes now, held for it (show keeps it, the player's own close gives it back). Not shown within ROOM_HOLD_MS
// (asleep, a failed decode): given back
#define ROOM_HOLD_MS 5000
static bool s_room_held;
static int64_t s_room_at;
void cam_alert_make_room(bool on)   // any task but LVGL's
{
    bsp_display_lock(-1);
    if (on && !s_root) { s_room_held = true; s_room_at = now_ms(); player_mode(true); }
    else if (!on && s_room_held && !s_root) { s_room_held = false; player_mode(false); }
    bsp_display_unlock();
}
// 27 Dec: a camera still that only wants its picture's block: the face stops on the frame it shows and lends the other
// frame block (sprites_lend_one), so home isn't blank for the ~1 s before the player covers it. Held and given back as
// above (player_mode(false) or the player's own player_mode(true) ends it). false: it can't, the whole room was made
static bool room_one(size_t need)   // display lock held
{
    if (s_root || s_player_mode || !(s_room_one || arena_lend_one(true, need))) return false;
    s_room_one = s_room_held = true;
    s_room_at = now_ms();
    return true;
}
// its picture won't be shown: the face's block isn't waited for (ROOM_HOLD_MS), it moves again this tick
static void room_drop(void) { if (s_room_one) s_room_at = now_ms() - ROOM_HOLD_MS - 1; }   // display lock held
bool cam_alert_borrow_still(size_t need)   // any task but LVGL's
{
    bsp_display_lock(-1);
    bool one = room_one(need);
    bsp_display_unlock();
    return one;
}
bool cam_alert_make_room_still(size_t need)   // any task but LVGL's
{
    bsp_display_lock(-1);
    bool one = room_one(need);
    if (one) ;
    else if (!s_root) { room_one_end(); s_room_held = true; s_room_at = now_ms(); player_mode(true); }
    bsp_display_unlock();
    return one;
}
// 27 Dec: Puffs' own Google picture (nest.c) with the Mac down: the room is held while the live view and its decoder run
// (past ROOM_HOLD_MS); off, the ROOM_HOLD_MS wait for the alert's player starts then
static bool s_room_long;
void cam_alert_make_room_long(bool on)   // any task but LVGL's
{
    bsp_display_lock(-1);
    s_room_long = on;
    if (on && !s_root) { room_one_end(); s_room_held = true; player_mode(true); }
    s_room_at = now_ms();
    bsp_display_unlock();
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
static int64_t s_fold_at;   // Add context's move (or a talk press's) into Messages is on (below)
static float s_y;   // the player's offset while a finger (or its let-go) moves it
// Closed with its clip still to come: say why (20 Dec: one never moved in 2.7 s and the log had nothing)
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
    const bool revealed = s_reveal && s_by_hand && s_root;   // (asked before the player goes)
    s_reveal = s_by_hand = false;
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
        // in a talk Messages wants the room at once (30 Dec: 424 KB kept here, 122 free, largest 28, as it asked for the two
        // drawings in view); else kept 3 s for the next picture opened
        if (calm_call_live(live_mem_state())) bigbuf_drop(s_px); else bigbuf_put(s_px);
        s_px = NULL;
    }
    s_px_full = false;
    s_still_how = "none";
    s_leaving = false;
    s_opening = false;
    if (!s_room_held) player_mode(false);   // rebuilt before the pal is uncovered, and before Messages opens (grab_gone_cb, cam_alert_tell)
    sprites_hold(SPRITES_HOLD_CAM, false);
    if (!s_over_app) avatar_cover(false);
    if (revealed) nav_chat_drawing_closed(s_id);   // a drawing's reveal closed: Messages at it, the newest (22 Dec)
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
// The player slides as one still picture (20 Dec: slow from Cameras > Today). It used to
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
    bigbuf_put(s_slide_own);
    s_slide_own = NULL;
}
static int64_t s_slide_t0;
static bool s_slide_open;
static void slide_y_cb(void *o, int32_t v) { s_slide_steps++; lv_obj_set_y(o, v); }
static void slide_log(void)
{
    int ms = (int)(now_ms() - s_slide_t0);
    ui_meas_end("camera player");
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
    ui_meas_begin("camera player");   // to slide_log (tear meter, 27 Dec)
    ui_meas_tag(open ? "open" : "close", NULL);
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
    bigbuf_put(f);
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
    // ...the pal's frames come back while the picture slides up, unless that picture is a 464 px frame of the clip:
    // then its 420 KB goes first (free_all), and the pal after
    if (!s_slide_own) player_mode(false);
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
void cam_alert_close(void) { if (s_root && !s_leaving) leave(false); }   // display lock held (the screen test)

// Opens like it closes (19 Dec): the exact reverse of leave(). The still grows down from the
// stack's place at the top while the black fades in, 300 ms; the pill, Add context, the rim and the
// grabber come once it has landed, and only then is the pal covered and player mode on.
static void open_done_cb(lv_anim_t *a)
{
    (void)a;
    if (!s_opening) return;
    slide_log();
    s_opening = false;
    if (!s_root || s_leaving) return;
    if (!s_still_only) {   // a drawing is its picture alone (21 Dec): no words, no x, no ring, no bar
        if (s_words) lv_obj_remove_flag(s_words, LV_OBJ_FLAG_HIDDEN);
        if (s_ring) lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
        if (s_hint) lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_HIDDEN);   // Add context, or "Tap to close" over the Cameras app
        ui_sheet_grabber(s_root, UI_SHEET_GRAB_BOTTOM);   // the shared bar, mirrored: a top sheet goes up
    } else if (s_still_words && s_words) lv_obj_remove_flag(s_words, LV_OBJ_FLAG_HIDDEN);   // a map: where it is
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
// earlier swipe: Tell Puffs then ignored the tap (18 Dec).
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
// flicked, it goes on up and you're back where you were (20 Dec), else it springs back.
static lv_obj_t *s_qr_page;   // the directions QR over a place's map (its own tap and swipe up go back to the map)
static bool push_can(lv_point_t p0) { (void)p0; return s_root && !s_leaving && !s_opening && !s_qr_page; }
static void root_y(void *o, int32_t v) { (void)o; s_y = v; if (s_root) lv_obj_set_y(s_root, v); }
static void push_begin(void) { gp_spring_stop(&s_y); s_drag = true; }
static void push_move(int32_t y) { if (s_drag) root_y(NULL, y); }   // it went meanwhile (free_all): left alone
static void push_gone(void *o) { (void)o; free_all(); }
static void push_end(bool gone, float v)
{
    bool ours = s_drag && s_root && !s_leaving;
    s_drag = false;
    if (!ours) return;
    s_by_hand = gone;
    if (gone) leave_begin();   // the frame you saw goes up; home (or the app) is under it
    gp_spring(&s_y, root_y, gone ? push_gone : NULL, s_y, gone ? -466 : 0, v, UI_SHEET_RESPONSE, UI_SHEET_DAMPING);
}
static const ui_sheet_pull_t PLAYER_PULL = { UI_SHEET_UP, 3, push_can, push_begin, push_move, push_end };

static void tap_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || s_opening || s_drag || !was_tap()) return;
    ui_micro_tap();   // the whole screen is the button: the tap hook skips it (20 Dec)
    s_by_hand = true;
    leave(false);   // the player is the one view (19 Dec): a tap closes it, back where you were
}

// Add context (22 Dec: back over the video, renamed from Tell Puffs): the one button on the
// player. Messages opens with this alert in it and listens, like a talk press over the video; what you say
// about it ("that's the mail truck") the Mac remembers for the next camera alert.
static void tell_cb(lv_event_t *e)
{
    (void)e;
    if (s_leaving || s_opening || !was_tap()) return;
#if CONFIG_PUFFS_LIVE_VOICE
    // what's said in the call goes to the household's camera notes (house_notes.c), with this clip's camera and words
    if (s_where && s_line) house_notes_clip(lv_label_get_text(s_where), lv_label_get_text(s_line));
#endif
    cam_alert_tell();   // the frame folds into its card in Messages (cam_fold_*): no home between
}

// A talk press while the camera player is up (20 Dec: it only collapsed the video): as Add context,
// the player goes at once and Messages opens at this alert, listening (the voice strip and send arrow there).
// Any task: takes the display lock. false: no player, the press is an ordinary ask.
//
// The frame on screen goes into its card in Messages (20 Dec), the way the voice strip goes into your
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
    int x, y, h, w = cam_fold_at(v, s_fold_cx, s_fold_cy, &x, &y, &h);   // a square to the bubble's 4:3
    cam_fold_px(s_fold_out, still, w, h);
    lv_image_cache_drop(&s_slide_dsc);
    s_slide_dsc.header.w = w;   // (its stride stays the buffer's)
    s_slide_dsc.header.h = h;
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
    if (s_still_only) {   // a drawing: nothing to tell about it, so it closes and the press is an ordinary ask
        leave(false);
        bsp_display_unlock();
        return false;
    }
    bool up = s_root && !s_leaving;
    if (up) {
        if (s_opening) lv_anim_delete(s_root, slide_y_cb);
        gp_spring_stop(&s_y);
        lv_obj_set_y(s_root, 0);
        snprintf(s_fold_id, sizeof(s_fold_id), "%s", s_id);
        watch_close_now("a video to Messages");   // a video opened from Alerts: its sheet is over Messages, and would show through
        bool fold = fold_begin();
        use_log("camera player: Add context or a talk press, to Messages listening (%s)", fold ? "the frame into its card" : "at once");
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
    if (d == LV_DIR_BOTTOM) { s_by_hand = true; leave(false); }   // dismissed: the card stays in the stack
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
    if (!s_img) { if (px) bigbuf_put(px); return; }
    if (px) {
        camplay_stop(s_img);   // a clip playing over the old picture stops first (it points at it)
        lv_image_set_src(s_img, NULL);
        if (s_px) { lv_image_cache_drop(&s_dsc); bigbuf_put(s_px); s_px = NULL; }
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
        // (19 Dec: a still picture first, while the clip loads; frames read
        // from the card, never one Wi-Fi request per frame, which played at a crawl). A drawing has no clip
        s_clip_wait = !s_still_only || s_clip_id[0];   // (an animated drawing: its frames, looping)
        s_clip_tries = 0;
        s_still_at = now_ms();
    } else if (!have_still() && s_over_app) {   // opened with no still kept (an older event): its clip anyway
        // ...and says so at once, never a dark square breathing forever (19 Dec: the 3:42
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

// ---- Directions on your phone (22 Dec): a place's map has a blue button in its name pill; it opens a
// QR code of Apple Maps' directions TO the place (its address only: place_dir_url has no start point and never home).
// Made at tap time in PSRAM (place_qr.c), freed with the page. A tap or a swipe up on the page goes back to the map.
static char s_dest_next[PLACE_ADDR_MAX], s_dest[PLACE_ADDR_MAX];   // s_lock; the shown map's address ("": no button)
static uint8_t *s_qr_px;
static lv_image_dsc_t s_qr_dsc;
void cam_alert_place_dest(const char *addr)
{
    taskENTER_CRITICAL(&s_lock);
    snprintf(s_dest_next, sizeof(s_dest_next), "%s", addr ? addr : "");
    taskEXIT_CRITICAL(&s_lock);
}
static atomic_bool s_credit_next;
void cam_alert_place_credit(bool on) { atomic_store(&s_credit_next, on); }
static void *qr_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
static void qr_page_deleted(lv_event_t *e)
{
    (void)e;
    s_qr_page = NULL;
    if (s_qr_px) {
        lv_image_cache_drop(&s_qr_dsc);
        bigbuf_put(s_qr_px);
        s_qr_px = NULL;
    }
}
static void qr_page_back(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_GESTURE && lv_indev_get_gesture_dir(lv_indev_active()) != LV_DIR_TOP) return;
    if (s_qr_page) lv_obj_delete_async(s_qr_page);
}
static void qr_open_cb(lv_event_t *e)
{
    (void)e;
    if (s_qr_page || !s_root || s_leaving || !s_dest[0]) return;
    char url[PLACE_DIR_URL_MAX];
    int side = 0;
    int64_t t0 = now_ms();
    if (place_dir_url(url, sizeof(url), s_dest)) s_qr_px = place_qr_l8(url, PLACE_QR_PX, &side, qr_alloc, heap_caps_free);
    if (!s_qr_px) { use_log("directions: no code (no room)"); return; }
    s_qr_dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_L8, .w = side, .h = side, .stride = side },
                                 .data_size = (uint32_t)side * side, .data = s_qr_px };
    lv_obj_t *pg = s_qr_page = lv_obj_create(s_root);
    lv_obj_remove_style_all(pg);
    lv_obj_set_size(pg, 466, 466);
    lv_obj_set_style_bg_color(pg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(pg, LV_OPA_COVER, 0);
    lv_obj_add_flag(pg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_event_cb(pg, qr_page_back, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(pg, qr_page_back, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(pg, qr_page_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_t *card = lv_obj_create(pg);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, side + 24, side + 24);
    lv_obj_set_style_radius(card, 22, 0);
    lv_obj_set_style_bg_color(card, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 8);
    lv_obj_t *img = lv_image_create(card);
    lv_image_set_src(img, &s_qr_dsc);
    lv_obj_center(img);
    lv_obj_t *t = lv_label_create(pg);
    lv_obj_set_style_text_font(t, &inter_semibold_22, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_label_set_text(t, "Directions");
    lv_obj_align_to(t, card, LV_ALIGN_OUT_TOP_MID, 0, -12);
    lv_obj_t *u = lv_label_create(pg);
    lv_obj_set_style_text_font(u, &inter_regular_17, 0);
    lv_obj_set_style_text_color(u, lv_color_hex(0xD0D0D5), 0);
    lv_label_set_text(u, "Scan with your phone");
    lv_obj_align_to(u, card, LV_ALIGN_OUT_BOTTOM_MID, 0, 12);
    use_log("directions: code %d px, %d ms", side, (int)(now_ms() - t0));   // never the address
}
// Lucide's corner-up-right (24 grid: 15,14 20,9 15,4 and 4,20 v-7 a4 4 0 0 1 4-4 h12), drawn white, 26 px
static void dir_icon_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    const int32_t k = 26 * 256 / 24, ox = (a.x1 + a.x2) / 2 - 12 * k / 256, oy = (a.y1 + a.y2) / 2 - 12 * k / 256;
#define P(v) ((v) * k / 256)
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_white();
    l.width = 3;
    l.round_start = l.round_end = 1;
    const int32_t pts[][4] = { { 15, 14, 20, 9 }, { 20, 9, 15, 4 }, { 4, 20, 4, 13 }, { 8, 9, 20, 9 } };
    for (int i = 0; i < 4; i++) {
        l.p1.x = ox + P(pts[i][0]); l.p1.y = oy + P(pts[i][1]);
        l.p2.x = ox + P(pts[i][2]); l.p2.y = oy + P(pts[i][3]);
        lv_draw_line(layer, &l);
    }
    lv_draw_arc_dsc_t c;
    lv_draw_arc_dsc_init(&c);
    c.color = lv_color_white();
    c.width = 3;
    c.center.x = ox + P(8);
    c.center.y = oy + P(13);
    c.radius = (uint16_t)(P(4) + 2);
    c.start_angle = 180;
    c.end_angle = 270;
    lv_draw_arc(layer, &c);
#undef P
}
static void dir_button(lv_obj_t *pill)
{
    lv_obj_set_style_pad_left(pill, 12, 0);
    lv_obj_set_style_pad_right(pill, 12 + 52 + 8, 0);
    lv_obj_set_style_min_height(pill, 52 + 16, 0);
    if (s_line) lv_obj_set_width(s_line, 300 - 12 - 72);
    lv_obj_t *b = lv_obj_create(pill);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 52, 52);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x0A84FF), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 52 + 8, 0);   // into the right pad: 12 px in from the pill's edge
    lv_obj_set_ext_click_area(b, 8);
    ui_press_add(b);
    lv_obj_add_event_cb(b, down_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(b, dir_icon_cb, LV_EVENT_DRAW_POST, NULL);
    lv_obj_add_event_cb(b, qr_open_cb, LV_EVENT_CLICKED, NULL);
}

static void show(const char *id, const char *where, const char *line, uint16_t *px, int side, bool over_app, bool opened, bool still)   // display lock held
{
    s_reveal = false;   // one replaced by this player isn't closed by hand: Messages stays as it is
    // a player replacing one that's open keeps player mode on: the pal isn't called back between them
    if (s_root && s_player_mode) s_room_held = true;
    free_all();
    s_room_held = false;   // (the room made ahead is this player's now: its close gives it back)
    s_still_only = still;
    s_still_words = still && id && id[0] == 'p';   // a place's map: the pill says where it is
    s_over_app = over_app;
    s_opened = opened;
    snprintf(s_id, sizeof(s_id), "%s", id);
    int64_t now = now_ms();
    taskENTER_CRITICAL(&s_lock);
    s_clip_id[0] = 0;
    if (still && s_anim_for[0] && !strcmp(s_anim_for, s_id)) strlcpy(s_clip_id, s_anim_clip, sizeof(s_clip_id));
    s_anim_for[0] = 0;   // a drawing's reveal: only that drawing, only soon after it was asked for (never a later tap)
    s_reveal = still && !strcmp(s_reveal_id, s_id) && now - s_reveal_at < 10000;
    s_reveal_id[0] = 0;
    taskEXIT_CRITICAL(&s_lock);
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
    s_wait_txt = text(s_shade, &inter_semibold_20, 0x8A8A90, "");   // no words while it comes (19 Dec): the shimmer says it
    lv_obj_center(s_wait_txt);
    s_wait_sub = text(s_shade, &inter_regular_17, 0x8A8A90, "The camera didn't answer");   // under "No picture this time"
    lv_obj_align(s_wait_sub, LV_ALIGN_CENTER, 0, 16);
    lv_obj_add_flag(s_wait_sub, LV_OBJ_FLAG_HIDDEN);

    // Full screen again (19 Dec):
    // the picture fills the circle, the words sit on it in a dark pill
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
    lv_obj_align(s_words, LV_ALIGN_BOTTOM_MID, 0, CAM_WORDS_Y);   // corners ~12 px inside the round edge (19 Dec)
    s_line = text(s_words, &inter_semibold_22, 0xFFFFFF, line);   // Google's words
    lv_obj_set_width(s_line, 276);
    lv_label_set_long_mode(s_line, LV_LABEL_LONG_WRAP);   // Claude's whole line as the title: two lines when it needs them (40 chars max from the Mac)
    // the place, then Claude's line once it's ready: ONE line, dots before the round edge
    s_where = text(s_words, &inter_regular_17, 0xD0D0D5, where);
    lv_obj_set_width(s_where, CAM_LINE2_W);
    lv_label_set_long_mode(s_where, LV_LABEL_LONG_DOT);
    lv_obj_add_flag(s_where, LV_OBJ_FLAG_HIDDEN);   // the title alone says what happened (19 Dec: no duplicates)
    taskENTER_CRITICAL(&s_lock);   // a place's map: its address for the directions button (none: no button)
    snprintf(s_dest, sizeof(s_dest), "%s", s_still_words ? s_dest_next : "");
    s_dest_next[0] = 0;
    taskEXIT_CRITICAL(&s_lock);
    if (s_dest[0]) dir_button(s_words);
    if (atomic_exchange(&s_credit_next, false) && s_still_words) {
        lv_label_set_text(s_where, MAPS_CREDIT);
        lv_obj_set_style_text_font(s_where, &inter_regular_15, 0);   // 210 px: clear of the directions button beside it (238 at 17)
        lv_obj_remove_flag(s_where, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *l = lv_image_create(s_words);   // Mapbox's logo, over its makers' names
        lv_image_set_src(l, &place_mapbox_logo);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_to_index(l, lv_obj_get_index(s_where));
    }

    // the line round the rim (19 Dec): it fills with the clip as it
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

    // Add context (or "Tap to close" over the Cameras app) on the picture's top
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
    if (still) {   // a drawing: the picture alone (21 Dec):
        // a tap anywhere (tap_cb) or a swipe up (the player's pull, as a camera's) closes it
        lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_words, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);
    } else if (over_app && !opened) {
        text(s_hint, &inter_semibold_20, 0xFFFFFF, "Tap to close");
    } else {   // back over the video, renamed (22 Dec); the mic before it (19 Dec)
        mic_glyph(s_hint);
        text(s_hint, &inter_semibold_20, 0xFFFFFF, "Add context");
    }
    lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 40);   // top centre: inside the round edge
    if (still) {
        lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_CLICKABLE);   // (hidden: the whole picture is the button)
    } else if (over_app && !opened) {   // a replay over the Cameras app: a tap anywhere goes back to it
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
    ESP_LOGI(TAG, "%s %s full screen", still ? "drawing" : "camera alert", id);
}

void cam_alert_tick(void)
{
    char id[24], where[164], line[164];
    uint16_t *px = NULL;
    int side = CAM_STILL_PX;
    int64_t at = 0;
    bool set, force, update, opened, still;
    take_offer(id, where, line, &px, &side, &at, &set, &force, &update, &opened, &still);

    bool talking = talk_busy();
    bsp_display_lock(-1);
    if (set && update) {   // the still and Claude's line for an alert already here
        if (s_root && !s_leaving && !strcmp(s_id, id)) {
            lv_label_set_text(s_line, line);
            lv_label_set_text(s_where, where);
            if (have_still() && px) bigbuf_put(px);   // the same still again (Claude's line came): the clip isn't restarted
            else set_picture(px, side);
            px = NULL;
            ESP_LOGI(TAG, "camera alert %s: picture %s", id, have_still() ? "in" : "still coming");
        } else if (s_wait.set && !strcmp(s_wait.id, id)) {
            memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
            if (px) {
                if (!s_wait.px) s_wait.at = now_ms();   // the picture's here: a live alert's clock starts now
                else bigbuf_put(s_wait.px);
                s_wait.px = px; s_wait.side = side; px = NULL;
            }
        }   // else gone already: the stack and Messages have their own picture
        set = false;
    }
    if (set) {   // a newer alert replaces one still waiting for the screen
        if (s_wait.px) bigbuf_put(s_wait.px);
        memcpy(s_wait.id, id, sizeof(id)); memcpy(s_wait.where, where, sizeof(where)); memcpy(s_wait.line, line, sizeof(line));
        s_wait.px = px; s_wait.side = side; s_wait.at = at; s_wait.force = force; s_wait.opened = opened; s_wait.still = still; s_wait.set = true; s_wait.wake_asked = false; s_wait.try_at = 0;
        px = NULL;
    }
    // A live alert opens only with its picture (19 Dec: ~10 s of black with the rim
    // already running). Google's words alone are the card in the stack; the takeover, its wake and
    // its 30 s rim wait for the still, and if none comes in CAM_STILL_WAIT_MS it stays the card.
    if (s_wait.set && !s_wait.force && !s_wait.px) {
        if (now_ms() - s_wait.at > CAM_STILL_WAIT_MS) {
            use_log("camera alert %s: card only (no picture in %d s)", s_wait.id, CAM_STILL_WAIT_MS / 1000);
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
            use_log("camera alert %s: waking the screen, %d ms after word of it", s_wait.id, (int)age);
        } else if (what == CAM_TRY) {
            if (!s_wait.try_at) s_wait.try_at = now_ms();
            // A live event takes over from ANY screen, the clip playing (19 Dec);
            // a missed one is the
            // card you tap. Only an ask in progress holds it, and past CAM_ALERT_WAIT_MS it's the card.
            // nor under a finger or while a sheet moves: it would take the touch, and the sheet stood half way (31 Dec)
            const bool still_here = nav_still();
            if (s_wait.force ? !nav_sheets_moving() : !talking && still_here) {
                show(s_wait.id, s_wait.where, s_wait.line, s_wait.px, s_wait.side, s_wait.force, s_wait.opened, s_wait.still);
                s_wait.px = NULL;
                s_wait.set = false;
            } else if (now_ms() - s_wait.try_at > CAM_ALERT_WAIT_MS) {
                ESP_LOGI(TAG, "camera alert %s: card only (%s)", s_wait.id, talking ? "an ask was on" : "a finger stayed down, or a screen moved");
                px = s_wait.px; s_wait.px = NULL; s_wait.set = false; room_drop();
            }
        } else if (what == CAM_DROP) {
            use_log("camera alert %s: card only (%s)", s_wait.id, quiet ? "quiet hours" : "screen stayed dark");
            px = s_wait.px; s_wait.px = NULL; s_wait.set = false; room_drop();
        }
    }
    if (s_root && !s_leaving && !s_opening && s_img) {   // growing in: its animation has the scale, the clip waits
        // whatever is shown fills the circle: the 352 px still scaled once, the 464 px clip 1:1
        const lv_image_dsc_t *src = lv_image_get_src(s_img);
        if (src && src->header.w) {
            int32_t want = src->header.w >= CAM_ALERT_PX ? LV_SCALE_NONE : 466 * 256 / src->header.w;
            if (lv_image_get_scale(s_img) != want) lv_image_set_scale(s_img, want);
        }
        taskENTER_CRITICAL(&s_lock);
        bool late = s_late_for[0] && !strcmp(s_late_for, s_id) && s_still_only && !s_clip_id[0];
        if (late) { strlcpy(s_clip_id, s_late_clip, sizeof(s_clip_id)); s_late_for[0] = 0; }
        taskEXIT_CRITICAL(&s_lock);
        if (late && !camplay_playing(s_img)) { s_clip_wait = true; s_clip_tries = 0; s_clip_retry_at = 0; s_still_at = now_ms(); }
        const char *clip = s_clip_id[0] ? s_clip_id : s_id;
        if (s_clip_wait && now_ms() >= s_clip_retry_at && (camplay_cached(clip) || now_ms() - s_still_at > 8000)   // on the card (or it never will be: from the Mac)
            && camplay_pal_ready(s_player_mode, sprites_active(), sprites_frames_released(), (long long)(now_ms() - s_pm.on_at))) {
            s_clip_wait = false;
            // round and round while it is on the glass, a live one's too: behind its download first, then smooth from the card.
            // (A live one stood on its last frame for 16 of its 30 s, 31 Dec: it looked stuck)
            camplay_start(s_img, clip, CAMPLAY_FULL, s_px ? &s_dsc : NULL);
            if (camplay_playing(s_img)) {
                if (!s_still_only) camplay_set_ring(s_ring);   // (an animated drawing: no ring, as its still had none)
                lv_obj_add_flag(s_shade, LV_OBJ_FLAG_HIDDEN);   // a clip after all: "No picture this time" goes (the square with it)
            }
            else if (s_clip_tries++ < 5) { s_clip_wait = true; s_clip_retry_at = now_ms() + 1000; }   // no room yet: again in 1 s
            else use_log("camera clip: gave up after %d tries, the still stays (PSRAM largest %u KB)", s_clip_tries, (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        }
    }
    // its spring was stopped: finished anyway. Never while it still moves (a 1.5 s limit counted the making-ready too,
    // and cut a slow one short: 20 Dec, no "tell puffs fold" line)
    if (s_fold_at && (!nav_chat_fold_moving() || now_ms() - s_fold_at > 4000)) { use_log("tell puffs fold: cut short after %d ms", (int)(now_ms() - s_fold_at)); nav_chat_open_over(); fold_done(); }
    if (s_root && !s_leaving && !s_drag) {   // not mid-drag: your finger has it
        int64_t on = now_ms() - s_shown_at;
        bool passed = true;
        long long since = 0;
        if (!s_opened && on >= CAM_ALERT_MS) camplay_progress(&passed, &since);
        if (!s_opened && cam_alert_close_due(on, passed, since)) {   // the player you opened stays until you close it
            if (on >= CAM_ALERT_MS + 1000) use_log("camera alert: closed %d s in (%s)", (int)(on / 1000),
                                                   passed ? "played through once" : since >= CAM_ALERT_STALL_MS ? "its frames stopped coming" : "the 60 s limit");
            leave(true);
        }
        // over any screen: only sleep or an ask ends it early. Never an ask for a drawing: it was asked for in one, and
        // the answer (or a call's talking) goes on under it (22 Dec); a talk press closes it (cam_alert_tell)
        else if (!app_screen_awake() || (talking && !s_still_only)) leave(false);

    }
    if (s_room_held && !s_room_long && !s_root && !s_wait.set && now_ms() - s_room_at > ROOM_HOLD_MS) { s_room_held = false; player_mode(false); }
    player_mode_note();
    bsp_display_unlock();
    if (px) bigbuf_put(px);
}
