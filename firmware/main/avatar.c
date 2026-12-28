// avatar.c: The on-screen critter ("Puffs"), drawn with LVGL shapes.
// (the header, avatar.h, describes how it is used)
#include "ui_status.h"
#include "ui_micro.h"
#include "avatar.h"
#include "voicechat_face.h"
#include <math.h>
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "audio.h"
#include "sprites.h"
#include "nav.h"
#include "watch.h"   // watch_active: the z's hold under Alerts
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "psram_top.h"
#include "esp_log.h"
#include "voicechat.h"
#include "use_log.h"
#include "big_z_logic.h"
#include "icons_inflate.h"   // the z's pixels, inflated while they show (zzz_use)
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
LV_FONT_DECLARE(inter_regular_26);   // body text everywhere (owner, 11 Dec)
LV_FONT_DECLARE(inter_regular_28);   // home replies (owner, 11 Dec 8:00)
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_bold_28);

// ------------------------------------------------------------------ palette

typedef struct {
    const char *name;
    uint32_t body, belly, ear_inner, cheek;
} critter_t;

#if CONFIG_PUFFS_CRITTER_BRAMBLE
static const critter_t C = { "Bramble", 0x9A6A4A, 0xE8C9A6, 0x6E4A33, 0xF29A8E };
#elif CONFIG_PUFFS_CRITTER_SPROUT
static const critter_t C = { "Sprout", 0x8DB36B, 0xD7E8B8, 0x5E8A3E, 0xF4A6A0 };
#else
static const critter_t C = { "Mote", 0xB9A6F2, 0xE6DDFC, 0xF2B6D2, 0xF6A9C4 };
#endif

#define COL_REC      0xFF4D5E
#define COL_LISTEN   0x5ED6C4
#define COL_SYNC     0x7AB8FF
#define COL_OK       0x56D67A
#define COL_INK      0x1B1530
#define COL_ASK      0xC9A8FF

// -------------------------------------------------------------------- state

static lv_obj_t *s_scr, *s_critter, *s_body, *s_eye[2], *s_shine[2], *s_mouth, *s_omouth;
static lv_obj_t *s_talk_bubble, *s_talk_tail[2], *s_heard, *s_heard_tail;
static bool s_heard_you = true;   // whose words s_heard holds: yours (blue, tail right) or the pal's (white, tail left)   // quick ask on home
static void build_talk(void);
static lv_obj_t *s_cheek[2], *s_ring, *s_zz, *s_timer, *s_status, *s_status_icon, *s_status_title, *s_status_sub;
#define CAPSULE_H 60
#define CAPSULE_Y 362   // the capsule's top (mockup 18)
static lv_obj_t *s_bubble[3], *s_body_img, *s_sprite;
static lv_obj_t *s_sleep_z[3];
static lv_obj_t *s_veil, *s_rec_dot, *s_note_hint;
static lv_timer_t *s_blink_timer;
static mood_t s_mood = MOOD_IDLE;

// Plain shape: no scrolling, not clickable (taps fall through to the screen).
static lv_obj_t *shape(lv_obj_t *parent, int w, int h, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

static void anim_translate_x(void *o, int32_t v)
{
    lv_obj_set_style_translate_x((lv_obj_t *)o, v, 0);
}

static void anim_translate_y(void *obj, int32_t v) { lv_obj_set_style_translate_y(obj, v, 0); }
static void anim_height(void *obj, int32_t v) { lv_obj_set_height(obj, v); }
static void anim_mouth(void *obj, int32_t v) { lv_obj_set_size(obj, 14 + v / 2, v); }
static void anim_spin(void *obj, int32_t v) { lv_arc_set_rotation(obj, v); }
static void anim_rotate(void *obj, int32_t v) { lv_obj_set_style_transform_rotation(obj, v, 0); }

// Breathing moves only the face (eyes, cheeks, mouth), not the whole critter:
// a few small rectangles to redraw per frame instead of the 380x380 critter
// with its glow.
static int s_face_bob;
static void anim_face(void *unused, int32_t v)
{
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_translate_y(s_eye[i], v, 0);
        lv_obj_set_style_translate_y(s_cheek[i], v, 0);
    }
    lv_obj_set_style_translate_y(s_mouth, v, 0);
    lv_obj_set_style_translate_y(s_omouth, v, 0);
}

static void start_anim(void *var, lv_anim_exec_xcb_t cb, int32_t from, int32_t to,
                       uint32_t ms, uint32_t back_ms, int repeat, uint32_t delay)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, var);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_reverse_duration(&a, back_ms);
    lv_anim_set_repeat_count(&a, repeat);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

// ------------------------------------------------------------------ the face

#define EYE_W 30
#define EYE_H 42

static void set_eyes_closed(bool closed)
{
    for (int i = 0; i < 2; i++) {
        lv_anim_delete(s_eye[i], anim_height);
        lv_obj_set_height(s_eye[i], closed ? 6 : EYE_H);
        if (closed) lv_obj_add_flag(s_shine[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_shine[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void blink_cb(lv_timer_t *t)
{
    if (s_mood != MOOD_MUTED) {
        for (int i = 0; i < 2; i++) start_anim(s_eye[i], anim_height, EYE_H, 4, 90, 110, 1, 0);
    }
    lv_timer_set_period(t, lv_rand(2500, 6000));
}

static void build_ears(lv_obj_t *parent)
{
#if CONFIG_PUFFS_CRITTER_BRAMBLE
    // spiky fringe: a crown of darker tufts behind the head
    for (int i = 0; i < 7; i++) {
        lv_obj_t *t = shape(parent, 54, 70, C.ear_inner);
        lv_obj_align(t, LV_ALIGN_CENTER, -96 + i * 32, -100 + (i == 0 || i == 6 ? 26 : (i == 1 || i == 5 ? 8 : 0)));
        lv_obj_set_style_transform_pivot_x(t, 27, 0);
        lv_obj_set_style_transform_pivot_y(t, 70, 0);
        lv_obj_set_style_transform_rotation(t, (i - 3) * 160, 0);
    }
#elif CONFIG_PUFFS_CRITTER_SPROUT
    lv_obj_t *stem = shape(parent, 8, 46, 0x5E8A3E);
    lv_obj_set_style_radius(stem, 4, 0);
    lv_obj_align(stem, LV_ALIGN_CENTER, 0, -128);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *leaf = shape(parent, 70, 34, 0x9BD46A);
        lv_obj_align(leaf, LV_ALIGN_CENTER, i ? 34 : -34, -150);
        lv_obj_set_style_transform_pivot_x(leaf, i ? 0 : 70, 0);
        lv_obj_set_style_transform_pivot_y(leaf, 17, 0);
        lv_obj_set_style_transform_rotation(leaf, i ? -250 : 250, 0);
    }
#else
    // long floppy ears
    for (int i = 0; i < 2; i++) {
        lv_obj_t *ear = shape(parent, 62, 150, C.body);
        lv_obj_align(ear, LV_ALIGN_CENTER, i ? 62 : -62, -118);
        lv_obj_set_style_transform_pivot_x(ear, 31, 0);
        lv_obj_set_style_transform_pivot_y(ear, 140, 0);
        lv_obj_set_style_transform_rotation(ear, i ? 140 : -140, 0);
        lv_obj_t *inner = shape(ear, 30, 104, C.ear_inner);
        lv_obj_align(inner, LV_ALIGN_TOP_MID, 0, 16);
    }
#endif
}

static void build_critter(lv_obj_t *parent)
{
    s_critter = lv_obj_create(parent);
    lv_obj_remove_style_all(s_critter);
    lv_obj_add_flag(s_critter, LV_OBJ_FLAG_HIDDEN);   // shown only if there are no sprites (avatar_init)
    lv_obj_remove_flag(s_critter, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_critter, 380, 380);
    lv_obj_align(s_critter, LV_ALIGN_CENTER, 0, 24);
    lv_obj_set_style_transform_pivot_x(s_critter, 190, 0);   // wobble and fall around the feet
    lv_obj_set_style_transform_pivot_y(s_critter, 340, 0);

    build_ears(s_critter);

    // body: soft gradient plus a same-colour glow so the edge looks fuzzy
    s_body = shape(s_critter, 250, 230, C.body);
    lv_obj_align(s_body, LV_ALIGN_CENTER, 0, 20);
    lv_obj_set_style_bg_grad_color(s_body, lv_color_darken(lv_color_hex(C.body), 40), 0);
    lv_obj_set_style_bg_grad_dir(s_body, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_shadow_color(s_body, lv_color_hex(C.body), 0);
    lv_obj_set_style_shadow_width(s_body, 36, 0);
    lv_obj_set_style_shadow_spread(s_body, 2, 0);
    lv_obj_set_style_shadow_opa(s_body, LV_OPA_50, 0);

    // hi-fi body sprite slot (hidden until a sprite is supplied)
    s_body_img = lv_image_create(s_critter);
    lv_obj_align(s_body_img, LV_ALIGN_CENTER, 0, 20);
    lv_obj_add_flag(s_body_img, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *belly = shape(s_body, 150, 100, C.belly);
    lv_obj_align(belly, LV_ALIGN_BOTTOM_MID, 0, -14);
    lv_obj_set_style_bg_opa(belly, LV_OPA_70, 0);

    for (int i = 0; i < 2; i++) {
        s_eye[i] = shape(s_body, EYE_W, EYE_H, COL_INK);
        lv_obj_align(s_eye[i], LV_ALIGN_CENTER, i ? 46 : -46, -24);
        s_shine[i] = shape(s_eye[i], 10, 10, 0xFFFFFF);
        lv_obj_align(s_shine[i], LV_ALIGN_TOP_RIGHT, -5, 6);

        s_cheek[i] = shape(s_body, 38, 22, C.cheek);
        lv_obj_set_style_bg_opa(s_cheek[i], LV_OPA_60, 0);
        lv_obj_align(s_cheek[i], LV_ALIGN_CENTER, i ? 82 : -82, 10);
    }

    // smile: an arc; "o" mouth for listening
    s_mouth = lv_arc_create(s_body);
    lv_obj_remove_flag(s_mouth, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(s_mouth, NULL, LV_PART_KNOB);
    lv_obj_set_size(s_mouth, 40, 40);
    lv_arc_set_bg_angles(s_mouth, 30, 150);
    lv_arc_set_angles(s_mouth, 30, 150);
    lv_obj_set_style_arc_opa(s_mouth, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_mouth, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_mouth, lv_color_hex(COL_INK), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_mouth, true, LV_PART_INDICATOR);
    lv_obj_align(s_mouth, LV_ALIGN_CENTER, 0, -6);

    s_omouth = shape(s_body, 18, 20, COL_INK);
    lv_obj_align(s_omouth, LV_ALIGN_CENTER, 0, 20);
    lv_obj_add_flag(s_omouth, LV_OBJ_FLAG_HIDDEN);

    // breathing
    start_anim(&s_face_bob, anim_face, 0, -4, 1400, 1400, LV_ANIM_REPEAT_INFINITE, 0);
}

// --------------------------------------------------------------- overlays

static lv_obj_t *s_batt, *s_batt_bolt, *s_batt_n, *s_batt_incog, *s_batt_low;
// the status group (iOS redesign 01): one centred row at the top of home, mid line y 64
#define STATUS_MID_Y     UI_HOME_ROW_MID   // 69 (was 64: the badge touched the status strip, 19 Dec)
#define STATUS_GAP       6          // between the bell, the bolt and the %
#define STATUS_BADGE_GAP 12         // between the % and the badge
#define STATUS_GREY      0x8E8E93
#define STATUS_LOW_PCT   12         // under this, on battery: red (the drawer's rule, iOS redesign 18)
#define STATUS_RED       0xFF453A
#define STATUS_GREEN     0x30D158
static lv_obj_t *s_status_badge;    // the Watching badge (watch.c), placed with the battery
static bool s_status_badge_on;
static void status_place(void);
extern const lv_image_dsc_t icon_bell_slash_20;   // Silent: the bell with a slash (16 Dec 6:17 PM)
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}


// --------------------------------------------------------- little effects
// Sleep z's, dizzy stars and landing dust: a few small objects, so cheap.

// Cartoon Z's (approved mockup, 9 Dec): three chunky Inter Black Z's, white
// with a purple outline and glow, pre-drawn and pre-tilted (zzz.c). Beside the
// head on the right, one at a time: each rises and drifts right while it
// grows in, then fades. v runs 0..1000 over the whole 3.6 s loop.
// Kept deflated in the image (icons_z.c) and inflated when they start (zzz_use; 27 Dec: 77 KB in PSRAM from boot before)
#define zzz0_w (iz_zzz_w[0])
#define zzz0_h (iz_zzz_h[0])
static lv_image_dsc_t s_zdsc[3];
static int16_t ZX[3] = { 388, 394, 394 }, ZY[3] = { 222, 175, 130 };   // centres on the screen
// From the top right of the pal's head: the first Z partly over it, the next
// two up and to the right (owner, 9 Dec); kept inside the round screen
static void z_place(void)
{
    int hx, hy;
    if (!sprites_head_corner(&hx, &hy)) return;
    static const int16_t DX[3] = { -14, 18, 46 }, DY[3] = { 8, -50, -104 };
    // the second and third z a little lower and to the left, after the rim's clamp (owner, 19 Dec 4:55 PM: "the last
    // z is kind of janky because there's not much space"; mockups/z-nudge.png)
    static const int8_t ZNUDGE_X[3] = { 0, -10, -12 }, ZNUDGE_Y[3] = { 0, 10, 12 };
    for (int i = 0; i < 3; i++) {
        int x = hx + DX[i], y = hy + DY[i];
        if (y < 70) y = 70;
        float dx = x - 233, dy = y - 233, r = sqrtf(dx * dx + dy * dy);
        if (r > 196) { x = 233 + (int)(dx * 196 / r); y = 233 + (int)(dy * 196 / r); }
        ZX[i] = x + ZNUDGE_X[i];
        ZY[i] = y + ZNUDGE_Y[i];
    }
}
// The z's loop: four beats 1.2 s apart (the three small z's, then the big one on the rest screen), each
// shown for 1.62 s: the small ones keep the timing they had in the 3.6 s loop (0.45 of it, a third apart)
#define ZZZ_LOOP_MS 4800
#define ZZZ_BEAT    0.25f
#define ZZZ_SLICE   0.3375f
#define ZZZ_STEP    7          // of 1000 a loop: 33.6 ms, ~30 steps a second
static void big_z_step(int32_t v);
// "zzz fps N" in battery.log: the steps the first z really took over a loop, every 10th loop (~48 s)
static void zzz_fps_note(int32_t v)
{
    static int32_t prev = -1;
    static int steps, loops;
    static int64_t t0;
    int64_t now = esp_timer_get_time();
    if (v < prev) {   // a new loop
        if (++loops % 10 == 1 && t0 && now > t0) use_log("zzz fps %d (%d steps in %d ms)", (int)(steps * 1000000LL / (now - t0)), steps, (int)((now - t0) / 1000));
        steps = 0;
        t0 = now;
    }
    prev = v;
    steps++;
}
static void fx_z(void *obj, int32_t v)
{
    int i = 0;
    while (i < 2 && obj != s_sleep_z[i]) i++;
    // ~30 steps a second (owner, 19 Dec 3:38 PM: "their frame rate is pretty rough"; it was 10, then ~7 on the
    // 4.8 s loop): each step redraws only the z's own boxes. (10 Dec: the anim ticks at 50 a second; every
    // tick redrew that corner, so the steps stay quantised.)
    static int32_t last[3] = { -1, -1, -1 };
    // covered: nothing to draw. Alerts too, from the first frame of its pull (the z's held where they are, as the
    // pal is): their ~30 steps a second each took a turn of the display between the pull's frames (19 Dec 4:19 PM, 22 fps)
    if (lv_obj_get_parent(obj) == s_scr && (nav_chat_open() || nav_panel_open() || watch_active())) return;
    v -= v % ZZZ_STEP;
    if (v == last[i]) return;
    last[i] = v;
    if (i == 0) { big_z_step(v); zzz_fps_note(v); }   // the big Z is the fourth beat, on the same clock (owner, 19 Dec 3:24 PM)
    // each Z has its own slice of the loop (1.62 s), starting a beat (1.2 s) apart: the three small ones, then the big one
    float u = (v / 1000.0f - i * ZZZ_BEAT) / ZZZ_SLICE;
    if (u < 0 || u > 1) { if (lv_obj_get_style_opa(obj, 0) != 0) lv_obj_set_style_opa(obj, 0, 0); return; }
    float fade = u < 0.3f ? u / 0.3f : (u > 0.7f ? (1 - u) / 0.3f : 1);
    float grow = u < 0.3f ? 0.7f + u : 1.0f;
    lv_image_set_scale(obj, (uint32_t)(256 * grow));
    int w = s_zdsc[i].header.w, h = s_zdsc[i].header.h;
    lv_obj_set_pos(obj, (ZX[i] - w / 2 + (int)(10 * u)) & ~1, (ZY[i] - h / 2 + 14 - (int)(28 * u)) & ~1);
    lv_obj_set_style_opa(obj, (lv_opa_t)(255 * fade), 0);
}

static void fx_anim(lv_obj_t *o, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, uint32_t ms, uint32_t delay, uint32_t repeat)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_repeat_count(&a, repeat);
    lv_anim_start(&a);
}

static void build_fx(void)
{
    for (int i = 0; i < 3; i++) {
        const int w = iz_zzz_w[i], h = iz_zzz_h[i];
        s_zdsc[i] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = w, .h = h, .stride = w * 4 },
            .data_size = (uint32_t)(w * h * 4),
            .data = NULL,   // zzz_on: the pixels while the z's play
        };
        s_sleep_z[i] = lv_image_create(s_scr);
        lv_obj_remove_flag(s_sleep_z[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(s_sleep_z[i], w, h);   // its box without a source too
        lv_image_set_pivot(s_sleep_z[i], w / 2, h / 2);
        lv_obj_add_flag(s_sleep_z[i], LV_OBJ_FLAG_HIDDEN);

    }
}

static void fx_reset(void)
{
    for (int i = 0; i < 3; i++) {
        lv_anim_delete(s_sleep_z[i], fx_z);
        lv_obj_add_flag(s_sleep_z[i], LV_OBJ_FLAG_HIDDEN);
    }
}
// The small z's pixels (icons_inflate.h): in as they start, out when they stop. false: no room, so the plain "z Z"
// shows instead (never a blank doze)
static bool zzz_on(bool on)
{
    const uint8_t *px = zzz_use(ZU_FX, on);
    for (int i = 0; i < 3; i++) {
        if (!s_sleep_z[i]) continue;
        lv_image_cache_drop(&s_zdsc[i]);
        s_zdsc[i].data = px ? zzz_px(i) : NULL;
        lv_image_set_src(s_sleep_z[i], px ? (const void *)&s_zdsc[i] : NULL);
    }
    return px != NULL;
}

// Resting on battery (owner, 17 Dec 4:00 PM): after 60 s idle everything goes black but the
// sleeping z's; 3 minutes later the z's stop too and only a green dot the size of the orange
// alerts badge (48 px) is lit, so you can see it's on. A black cover on the top layer (over the
// status strip and the badge) carries the z's and the dot; the fox is hidden and its card reads
// held meanwhile, so nothing under the cover is decoded or redrawn. 0 = normal, 1 = z's, 2 = dot.
#define REST_DOT_D 48
static bool s_covered;   // an app is over home
static lv_obj_t *s_rest, *s_rest_dot;
static int s_rest_stage;
static bool s_face;   // the Watch face is up (avatar_face)
static bool s_vcface;   // Voice chat (beta)'s home face is over the pal: hidden, but still playing (its mirror)
static lv_obj_t *s_face_obj;   // the Watch face (avatar_put_above_pal)
// Under the Watch face nothing draws (perf, 19 Dec: the face sat idle at ~41 redraws a second): an
// animation under an opaque face still asks for every frame to be drawn. While the face is up, every
// home object beneath it is hidden; one that wanted to be seen is marked and comes back after.
#define FACE_HID LV_OBJ_FLAG_USER_2
static bool under_face(lv_obj_t *o)
{
    return s_face && s_face_obj && o && lv_obj_get_parent(o) == s_scr && lv_obj_get_index(o) < lv_obj_get_index(s_face_obj);
}
// one place decides whether the pal plays: hidden and held under a panel, the rest cover or the Watch face
static void pal_cover_apply(void)
{
    bool off = s_covered || s_rest_stage || s_face;
    sprites_hold(128, off);
    if (!s_sprite || !sprites_active()) return;
    if (off || s_vcface) lv_obj_add_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);
}
// The big Z (owner, 19 Dec 2:33 PM; 3:14 PM "a larger one and more in the middle"; 3:24 PM "in line with the
// others"; 3:38 PM "decrease the size by about 25%"): the small z's own picture (the first Z), scaled up once
// to 1.8x (big_z_logic.c, premultiplied: the same white, purple outline and glow) into ARGB8888 like theirs
// (~142 KB PSRAM, only while resting),
// shown as the fourth beat of the z's loop with their fade, grow and drift, at the centre and, loop by loop,
// just off it. Given back as soon as the rest screen goes or the green dot takes over.
#define BIG_Z_W (102 * 18 / 10)
#define BIG_Z_H (110 * 18 / 10)
static lv_obj_t *s_big_z;
static uint8_t *s_big_z_px;
static lv_image_dsc_t s_big_z_dsc;
// Where the big Z sits (owner, 19 Dec 3:55 PM: "a little lower and a little more to the left", it overlapped
// the first small z): 25 px left of centre and 30 px down, its nudges kept clear of the small z's column
// (tests/host/test_big_z.py: BigZNeverOverlapsSmallZ, a 10 px gap at every step)
#define BIG_Z_CX (233 - 25)
#define BIG_Z_CY (233 + 30)
static void big_z_step(int32_t v)   // from the first small z's step: the same clock, the same steps
{
    static const int8_t DX[4] = { 0, 6, -20, 4 }, DY[4] = { 0, -16, 14, 20 };   // its spot, then just off it
    static bool hidden = true;
    static int spot;
    if (!s_big_z) return;
    float t = v / 1000.0f - 3 * ZZZ_BEAT;
    if (t < 0) t += 1;   // its slice runs over the loop's end
    float u = t / ZZZ_SLICE;
    if (u > 1 || (hidden && u > 0.1f)) {   // unseen; never pops in mid-slice (the rest screen's first loop)
        hidden = true;
        if (lv_obj_get_style_opa(s_big_z, 0) != 0) lv_obj_set_style_opa(s_big_z, 0, 0);
        return;
    }
    // the next spot only while it's unseen (3:55 PM: "it drops down for a split second": the spot moved at the
    // loop's end, in the middle of its slice, with the Z still showing)
    if (hidden) { spot = (spot + 1) & 3; hidden = false; }
    float fade = u < 0.3f ? u / 0.3f : (u > 0.7f ? (1 - u) / 0.3f : 1);   // the small z's own curve
    float grow = u < 0.3f ? 0.7f + u : 1.0f;
    lv_image_set_scale(s_big_z, (uint32_t)(256 * grow));
    lv_obj_set_pos(s_big_z, (BIG_Z_CX + DX[spot] - BIG_Z_W / 2 + (int)(18 * u)) & ~1,
                   (BIG_Z_CY + DY[spot] - BIG_Z_H / 2 + 25 - (int)(50 * u)) & ~1);   // their drift, 1.8x
    lv_obj_set_style_opa(s_big_z, (lv_opa_t)(255 * fade), 0);
}
static void big_z(bool on)   // display lock held
{
    if (!on) {
        if (s_big_z) { lv_obj_delete(s_big_z); s_big_z = NULL; }
        if (s_big_z_px) { lv_image_cache_drop(&s_big_z_dsc); heap_caps_free(s_big_z_px); s_big_z_px = NULL; }
        return;
    }
    if (s_big_z || !s_rest) return;
    size_t bytes = (size_t)BIG_Z_W * BIG_Z_H * 4;
    s_big_z_px = psram_top_alloc(bytes);   // from PSRAM's top (27 Dec 3:39 PM: largest 180 KB on the Z's, 544 at the dot)
    if (!s_big_z_px) {
        use_log("zzz big: skipped, no room for its picture (%u KB; PSRAM largest %u KB)", (unsigned)(bytes / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return;
    }
    int64_t t0 = esp_timer_get_time();
    const uint8_t *z0 = zzz_use(ZU_BIG, true);   // the small z's pixels (inflated for this if they aren't in)
    if (!z0) {
        heap_caps_free(s_big_z_px);
        s_big_z_px = NULL;
        use_log("zzz big: skipped, no room to inflate the z's");
        return;
    }
    big_z_scale(z0, zzz0_w, zzz0_h, s_big_z_px, BIG_Z_W, BIG_Z_H);
    zzz_use(ZU_BIG, false);   // (its own copy now)
    s_big_z_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = BIG_Z_W, .h = BIG_Z_H, .stride = BIG_Z_W * 4 },
        .data_size = (uint32_t)bytes,
        .data = s_big_z_px,
    };
    s_big_z = lv_image_create(s_rest);
    lv_obj_remove_flag(s_big_z, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(s_big_z, &s_big_z_dsc);
    lv_image_set_pivot(s_big_z, BIG_Z_W / 2, BIG_Z_H / 2);
    lv_obj_set_style_opa(s_big_z, 0, 0);
    use_log("zzz big: shown, %dx%d, made in %d ms", BIG_Z_W, BIG_Z_H, (int)((esp_timer_get_time() - t0) / 1000));
}

int avatar_rest_stage(void) { return s_rest_stage; }
void avatar_rest(int stage)   // display lock held
{
    if (stage == s_rest_stage) return;
    if (stage && !s_rest) {
        s_rest = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(s_rest);
        lv_obj_set_size(s_rest, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_bg_color(s_rest, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(s_rest, LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_rest, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(s_rest, LV_OBJ_FLAG_SCROLLABLE);
        s_rest_dot = lv_obj_create(s_rest);
        lv_obj_remove_style_all(s_rest_dot);
        lv_obj_set_size(s_rest_dot, REST_DOT_D, REST_DOT_D);
        lv_obj_set_style_radius(s_rest_dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(s_rest_dot, lv_color_hex(0x34C759), 0);
        lv_obj_set_style_bg_opa(s_rest_dot, LV_OPA_COVER, 0);
        lv_obj_center(s_rest_dot);
    }
    // the z's ride on the cover while it's up, and go back under the pal after
    for (int i = 0; i < 3; i++)
        if (s_sleep_z[i]) lv_obj_set_parent(s_sleep_z[i], stage ? s_rest : s_scr);
    if (s_zz) lv_obj_set_parent(s_zz, stage ? s_rest : s_scr);   // (the plain z's, when theirs had no room)
    if (stage >= 2) { fx_reset(); zzz_on(false); if (s_zz) lv_obj_add_flag(s_zz, LV_OBJ_FLAG_HIDDEN); }   // the dot alone, or black: the z's stop
    if (s_rest) {
        if (stage) { lv_obj_remove_flag(s_rest, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(s_rest); }
        else lv_obj_add_flag(s_rest, LV_OBJ_FLAG_HIDDEN);
        if (stage == 2) lv_obj_remove_flag(s_rest_dot, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_rest_dot, LV_OBJ_FLAG_HIDDEN);
    }
    s_rest_stage = stage;
    big_z(stage == 1);
    pal_cover_apply();
    lv_obj_invalidate(lv_layer_top());
    lv_obj_invalidate(s_scr);
}

// Note-taking look (dimmed character, REC dot and timer, hint).
static void build_notes(void)
{
    s_veil = lv_obj_create(s_scr);           // ~38% black over the character
    lv_obj_remove_style_all(s_veil);
    lv_obj_remove_flag(s_veil, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_veil, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_veil, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_veil, 97, 0);
    lv_obj_add_flag(s_veil, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(s_veil, lv_obj_get_index(s_sprite) + 1);

    s_rec_dot = shape(s_scr, 12, 12, COL_REC);
    lv_obj_align_to(s_rec_dot, s_timer, LV_ALIGN_OUT_LEFT_MID, -8, 0);
    lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);

    s_note_hint = label(s_scr, &inter_regular_26, 0xE8E4F4);
    lv_obj_set_style_text_align(s_note_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_note_hint, "Taking notes\n" "Press to stop");
    lv_obj_align(s_note_hint, LV_ALIGN_BOTTOM_MID, 0, -44);
    lv_obj_add_flag(s_note_hint, LV_OBJ_FLAG_HIDDEN);

}

void avatar_init(void)
{
    bsp_display_lock(-1);
    s_scr = lv_screen_active();
    lv_obj_clean(s_scr);
    lv_obj_set_style_bg_color(s_scr, lv_color_black(), 0);   // black = pixels off
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    // taps (EV_TOUCH) come from nav.c, which tells taps from drags

    // edge ring for listening / recording / syncing; sits 14 px in, so the
    // always-on ring stays visible outside it
    s_ring = lv_arc_create(s_scr);
    lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_style(s_ring, NULL, LV_PART_KNOB);
    lv_obj_set_size(s_ring, 438, 438);
    lv_obj_center(s_ring);
    lv_arc_set_bg_angles(s_ring, 0, 360);
    lv_arc_set_angles(s_ring, 0, 360);
    lv_obj_set_style_arc_opa(s_ring, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_ring, 10, LV_PART_INDICATOR);
    lv_obj_add_flag(s_ring, LV_OBJ_FLAG_HIDDEN);

    build_critter(s_scr);

    // hi-fi sprites from the microSD card, if present (drawn above the critter, below the effects)
    s_sprite = lv_image_create(s_scr);
    lv_obj_remove_flag(s_sprite, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(s_sprite);
    lv_obj_add_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);


    // thinking bubbles
    for (int i = 0; i < 3; i++) {
        s_bubble[i] = shape(s_scr, 18 + i * 8, 18 + i * 8, 0xFFFFFF);
        lv_obj_set_style_bg_opa(s_bubble[i], LV_OPA_80, 0);
        lv_obj_align(s_bubble[i], LV_ALIGN_CENTER, 70 + i * 34, -150 - i * 22);
        lv_obj_add_flag(s_bubble[i], LV_OBJ_FLAG_HIDDEN);
    }

    s_zz = label(s_scr, &inter_bold_28, 0x9C95B8);
    lv_label_set_text(s_zz, "z Z");
    lv_obj_align(s_zz, LV_ALIGN_CENTER, 96, -130);
    lv_obj_add_flag(s_zz, LV_OBJ_FLAG_HIDDEN);

    s_timer = label(s_scr, &inter_semibold_22, COL_REC);
    lv_obj_align(s_timer, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_add_flag(s_timer, LV_OBJ_FLAG_HIDDEN);

    build_notes();
    build_fx();
    build_talk();

    // problems (no Wi-Fi, the Mac, the card, low battery) as one dark capsule near the bottom
    // (iOS redesign 18, owner approved 12 Dec): an orange icon, a short title and one grey line,
    // sentence case, nothing blinking; was small grey text over the pal
    s_status = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_status);
    lv_obj_remove_flag(s_status, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_status, LV_SIZE_CONTENT, CAPSULE_H);
    lv_obj_set_style_max_width(s_status, 420, 0);
    lv_obj_set_style_radius(s_status, CAPSULE_H / 2, 0);
    lv_obj_set_style_bg_color(s_status, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(s_status, 240, 0);   // .94
    lv_obj_set_style_pad_left(s_status, 18, 0);
    lv_obj_set_style_pad_right(s_status, 24, 0);
    lv_obj_set_style_pad_column(s_status, 12, 0);
    lv_obj_set_flex_flow(s_status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_status, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(s_status, LV_ALIGN_TOP_MID, 0, CAPSULE_Y);
    s_status_icon = label(s_status, &lv_font_montserrat_28, 0xFF9F0A);
    lv_obj_t *col = lv_obj_create(s_status);
    lv_obj_remove_style_all(col);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    s_status_title = label(col, &inter_semibold_22, 0xFFFFFF);
    s_status_sub = label(col, &inter_semibold_16, 0x98989F);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = i ? s_status_sub : s_status_title;
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_max_width(l, 320, 0);
    }
    lv_obj_add_flag(s_status, LV_OBJ_FLAG_HIDDEN);

    // the status group at the top of home (iOS redesign 01, owner approved 12 Dec): the Silent
    // bell, the battery % in SemiBold 20 and the orange badge as one centred row, y 40..88, so the
    // listening arc can show above it without anything moving. A green bolt while it charges; under
    // 12% (the drawer's rule) the % turns red with a low-battery glyph (redesign 18).
    s_batt = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_batt);
    lv_obj_set_size(s_batt, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_batt, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_batt, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_batt, STATUS_GAP, 0);
    lv_obj_remove_flag(s_batt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_batt, LV_OBJ_FLAG_SCROLLABLE);
    s_batt_incog = lv_image_create(s_batt);   // Silent is on: the grey bell with a slash, 20 px (never animates)
    lv_image_set_src(s_batt_incog, &icon_bell_slash_20);
    lv_obj_set_size(s_batt_incog, 20, 20);
    lv_obj_set_style_image_recolor(s_batt_incog, lv_color_hex(STATUS_GREY), 0);
    lv_obj_set_style_image_recolor_opa(s_batt_incog, LV_OPA_COVER, 0);
    if (!audio_incognito()) lv_obj_add_flag(s_batt_incog, LV_OBJ_FLAG_HIDDEN);
    s_batt_bolt = label(s_batt, &lv_font_montserrat_20, STATUS_GREEN);
    lv_label_set_text(s_batt_bolt, LV_SYMBOL_CHARGE);
    s_batt_low = label(s_batt, &lv_font_montserrat_20, STATUS_RED);
    lv_label_set_text(s_batt_low, LV_SYMBOL_BATTERY_1);
    lv_obj_add_flag(s_batt_low, LV_OBJ_FLAG_HIDDEN);
    s_batt_n = label(s_batt, &inter_semibold_20, STATUS_GREY);
    lv_label_set_text(s_batt_n, "");
    lv_obj_add_flag(s_batt, LV_OBJ_FLAG_HIDDEN);
    status_place();

    s_blink_timer = lv_timer_create(blink_cb, 3000, NULL);
    bsp_display_unlock();

    // the sprite player has its own task, which takes the display lock itself
    if (sprites_start(s_sprite)) {
        bsp_display_lock(-1);
        lv_obj_add_flag(s_critter, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);
        bsp_display_unlock();
    } else {
        bsp_display_lock(-1);
        lv_obj_remove_flag(s_critter, LV_OBJ_FLAG_HIDDEN);   // no sprites: the drawn critter
        bsp_display_unlock();
    }
}

static void hide(lv_obj_t *o, bool h)
{
    if (under_face(o)) {   // under the Watch face: stays hidden, shown again when the face goes
        if (h) lv_obj_remove_flag(o, FACE_HID);
        else lv_obj_add_flag(o, FACE_HID);
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (h) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static sprite_state_t sprite_for(mood_t m)   // the six rows (owner, 9 Dec)
{
    switch (m) {
    case MOOD_LISTENING: case MOOD_ASKING: case MOOD_NOTE: return SPR_LISTENING;
    case MOOD_THINKING:  case MOOD_WORKING:                return SPR_THINKING;   // the laptop
    case MOOD_TALKING:   return SPR_TALKING;
    case MOOD_SLEEP:     return SPR_SLEEP;
    case MOOD_WAKE:      return SPR_WAKE;
    default:             return SPR_IDLE;
    }
}

void avatar_set_mood(mood_t mood)
{
    bsp_display_lock(-1);
    s_mood = mood;

    // reset everything mood-specific
    for (int i = 0; i < 3; i++) {
        lv_anim_delete(s_bubble[i], anim_translate_y);
        hide(s_bubble[i], true);
    }
    hide(s_zz, true);
    hide(s_timer, true);
    hide(s_veil, true);
    hide(s_rec_dot, true);
    hide(s_note_hint, true);
    hide(s_ring, true);
    lv_anim_delete(s_omouth, anim_mouth);
    lv_anim_delete(s_ring, anim_spin);
    lv_anim_delete(s_critter, anim_rotate);
    lv_anim_delete(s_critter, anim_translate_x);
    lv_obj_set_style_translate_x(s_critter, 0, 0);
    fx_reset();
    lv_obj_set_style_transform_rotation(s_critter, 0, 0);
    lv_arc_set_rotation(s_ring, 0);
    lv_arc_set_angles(s_ring, 0, 360);
    lv_obj_set_size(s_omouth, 18, 20);
    hide(s_omouth, true);
    hide(s_mouth, false);
    set_eyes_closed(false);
    lv_arc_set_bg_angles(s_mouth, 30, 150);
    lv_arc_set_angles(s_mouth, 30, 150);

    switch (mood) {
    case MOOD_IDLE:
        break;
    case MOOD_LISTENING:
        // no ring: an aqua ring here showed inside the green Recording ring
        // whenever the always-on mic heard speech (owner, 9 Dec)
        hide(s_mouth, true);
        hide(s_omouth, false);
        break;
    case MOOD_NOTE:
        // calm and dim: the character writes on a notepad, a REC dot and timer up top
        if (sprites_active()) {
            hide(s_veil, false);
            hide(s_rec_dot, false);
        } else {
            hide(s_ring, false);
            lv_obj_set_style_arc_color(s_ring, lv_color_hex(COL_REC), LV_PART_INDICATOR);
            lv_obj_set_style_arc_opa(s_ring, LV_OPA_COVER, LV_PART_INDICATOR);
        }
        hide(s_note_hint, false);
        hide(s_timer, false);
        hide(s_mouth, true);
        hide(s_omouth, false);
        break;
    case MOOD_THINKING:
        hide(s_ring, false);
        lv_obj_set_style_arc_color(s_ring, lv_color_hex(COL_SYNC), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(s_ring, LV_OPA_60, LV_PART_INDICATOR);
        // a quick ask shows its typing bubble instead of the dots
        for (int i = 0; i < 3 && lv_obj_has_flag(s_talk_bubble, LV_OBJ_FLAG_HIDDEN); i++) {
            hide(s_bubble[i], false);
            start_anim(s_bubble[i], anim_translate_y, 0, -14, 450, 450, LV_ANIM_REPEAT_INFINITE, i * 180);
        }
        break;
    case MOOD_MUTED:   // Recording off is the everyday state now: the pal just idles,
        break;         // no "z Z" (it read as sleeping while awake, owner 9 Dec)
    case MOOD_SLEEP:   // dozing (the screen is dimmed too): z's drift up and right
        set_eyes_closed(true);
        if (s_rest_stage >= 2) break;   // the green dot alone (PWR): no z's over it
        if (!zzz_on(true)) { hide(s_zz, false); break; }   // no room for their pixels: the plain z's
        z_place();
        for (int i = 0; i < 3; i++) {
            hide(s_sleep_z[i], false);
            lv_obj_set_style_opa(s_sleep_z[i], 0, 0);
            fx_anim(s_sleep_z[i], fx_z, 0, 1000, ZZZ_LOOP_MS, 0, LV_ANIM_REPEAT_INFINITE);
        }
        break;
    case MOOD_WAKE:    // drawn critter: a quick side-to-side shake (the sprite also waves)
        start_anim(s_critter, anim_translate_x, -10, 10, 110, 110, 3, 850);
        break;
    case MOOD_COUNT:
        break;
    case MOOD_ASKING:
        // listening to you, for Claude: bright lavender ring, little "o"
        hide(s_ring, false);
        lv_obj_set_style_arc_color(s_ring, lv_color_hex(COL_ASK), LV_PART_INDICATOR);
        hide(s_mouth, true);
        hide(s_omouth, false);
        break;
    case MOOD_TALKING:
        // Claude's answer is playing: the mouth opens and closes
        hide(s_ring, false);
        lv_obj_set_style_arc_color(s_ring, lv_color_hex(COL_ASK), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(s_ring, LV_OPA_50, LV_PART_INDICATOR);
        hide(s_mouth, true);
        hide(s_omouth, false);
        start_anim(s_omouth, anim_mouth, 6, 26, 140, 160, LV_ANIM_REPEAT_INFINITE, 0);
        break;
    case MOOD_WORKING:
        // a job is running on the Mac: a short blue arc circles the screen
        hide(s_ring, false);
        lv_obj_set_style_arc_color(s_ring, lv_color_hex(COL_SYNC), LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(s_ring, LV_OPA_80, LV_PART_INDICATOR);
        lv_arc_set_angles(s_ring, 0, 70);
        {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, s_ring);
            lv_anim_set_exec_cb(&a, anim_spin);
            lv_anim_set_values(&a, 0, 360);
            lv_anim_set_duration(&a, 1600);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&a);
        }
        break;
    case MOOD_ERROR:
        lv_arc_set_bg_angles(s_mouth, 210, 330);   // frown
        lv_arc_set_angles(s_mouth, 210, 330);
        break;
    }
    if (mood != MOOD_SLEEP || s_rest_stage >= 2) zzz_on(false);   // the z's stopped: their pixels go
    if (sprites_active()) {
        sprites_set_state(sprite_for(mood));
        // Over the full-screen pal, an LVGL arc was re-masked under every
        // frame (~85 ms renders). Home shows no back-end state (sync, Mac,
        // always-on): only talking, as the purple voice arc with level bars
        // and a mic badge, stamped into the frames by the sprite player.
        lv_anim_delete(s_ring, anim_spin);
        hide(s_ring, true);
        sprites_set_ring2(false, 0, 14, 10);
    }
    sprites_set_voice(mood == MOOD_ASKING);   // also drives the arc over the open chat (nav.c)
    voicechat_set_asking(mood == MOOD_ASKING);   // Voice chat (beta): its record screen instead of the arc
    // the status strip steps aside while the voice arc or the edge ring is at the top edge
    ui_status_hold(UI_STATUS_HOLD_VOICE, mood == MOOD_ASKING || !lv_obj_has_flag(s_ring, LV_OBJ_FLAG_HIDDEN));

    {   // breathing
        lv_anim_delete(s_critter, anim_translate_y);
        lv_obj_set_style_translate_y(s_critter, 0, 0);
        lv_anim_delete(&s_face_bob, anim_face);
        start_anim(&s_face_bob, anim_face, 0, -4, 1400, 1400, LV_ANIM_REPEAT_INFINITE, 0);
    }
    bsp_display_unlock();
}

// (the capsule's two lines: avatar_status_split, status_text.c)
static const char *status_icon(const char *t)
{
    if (strstr(t, "Wi-Fi")) return LV_SYMBOL_WIFI;
    if (strstr(t, "attery")) return LV_SYMBOL_BATTERY_1;
    if (strstr(t, "microSD") || strstr(t, "recording")) return LV_SYMBOL_SD_CARD;
    return LV_SYMBOL_WARNING;
}

static const char *s_status_last_quiet;   // the quiet message up now (avatar_set_status_quiet), else NULL
static bool s_status_quiet;               // this one without the click
void avatar_set_status(const char *text)
{
    bsp_display_lock(-1);
    s_status_last_quiet = NULL;
    if (text && *text) {
        char title[96], sub[128];
        avatar_status_split(text, title, sizeof(title), sub, sizeof(sub));
        // a new message (an error, a status): one click, not again while it stays (18 Dec 10:43 AM)
        if (!s_status_quiet && (lv_obj_has_flag(s_status, LV_OBJ_FLAG_HIDDEN) || strcmp(lv_label_get_text(s_status_title), title)))
            ui_micro_text_tick(false);
        lv_label_set_text(s_status_icon, status_icon(text));
        lv_label_set_text(s_status_title, title);
        lv_label_set_text(s_status_sub, sub);
        hide(s_status_sub, !*sub);
        hide(s_status, false);
    } else {
        hide(s_status, true);
    }
    bsp_display_unlock();
}
void avatar_set_status_quiet(const char *text)   // (main loop only, like avatar_set_status's callers)
{
    if (text && s_status && !lv_obj_has_flag(s_status, LV_OBJ_FLAG_HIDDEN) && s_status_last_quiet == text) return;   // up already: no redraw
    s_status_quiet = true;
    avatar_set_status(text);
    s_status_quiet = false;
    s_status_last_quiet = text;
}

void avatar_tick(void)
{
    bsp_display_lock(-1);
    if (s_mood == MOOD_NOTE) {
        uint32_t s = audio_session_ms() / 1000;
        lv_label_set_text_fmt(s_timer, sprites_active() ? "%02lu:%02lu" : LV_SYMBOL_STOP " %02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
    }
    if (s_mood == MOOD_LISTENING || s_mood == MOOD_NOTE || s_mood == MOOD_ASKING) {
        // ring brightness follows the voice level
        float db = audio_level_dbfs();
        int opa = (int)((db + 60.0f) * 255 / 45);
        if (opa < 60) opa = 60;
        if (opa > 255) opa = 255;
        lv_obj_set_style_arc_opa(s_ring, opa, LV_PART_INDICATOR);
    }
    if (s_mood == MOOD_ASKING) {
        // voice bars: speech here peaks around -45..-30 dBFS; ordinary
        // speech (-50..-38) should already swing the bars most of the way
        float db = audio_level_dbfs();
        sprites_voice_level((db + 60.0f) / 18.0f);
    }
    bsp_display_unlock();
}

// ---------------------------------------------------------- quick ask
//
// After you let go of BOOT on home (iOS redesign 22, owner approved 12 Dec): the chat's own
// look on the pal, in the chat's column (x 40..426): your words in the blue bubble on the
// right, and under them, in Puffs' place on the left, the white typing bubble with its three
// grey dots, so thinking turns into the answer in place. (Was a cream "One sec..." bubble by
// the pal's head and your words centred at the bottom.) Small opaque boxes (no masks): cheap
// to draw over the frames.
LV_FONT_DECLARE(inter_regular_22);
#define COL_YOU       0x0A84FF   // iMessage blue: your words
#define COL_PUFFS     0xFDFDFD   // Puffs' white bubble (the chat's)
#define COL_DOTS      0x8E8E93   // the typing dots (the chat's)
#define TALK_COL_L    40         // the chat's column
#define TALK_COL_R    426
#define TALK_BOTTOM   374        // the lowest bubble's bottom edge (mockup 22: 92 px up)
#define TALK_GAP      14         // between your bubble and Puffs'
#define TALK_DOT      11
#define TALK_DOT_GAP  7

static void dot_bob(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
// Apple's typing indicator, as in the chat: the dots bounce one after another, only while shown
static void talk_dots(bool on)
{
    for (int i = 0; i < 3; i++) {
        lv_obj_t *d = lv_obj_get_child(s_talk_bubble, i);
        lv_anim_delete(d, dot_bob);
        lv_obj_set_style_translate_y(d, 0, 0);
        if (!on) continue;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, d);
        lv_anim_set_exec_cb(&a, dot_bob);
        lv_anim_set_values(&a, 0, -5);
        lv_anim_set_duration(&a, 300);
        lv_anim_set_reverse_duration(&a, 300);
        lv_anim_set_repeat_delay(&a, 600);
        lv_anim_set_delay(&a, i * 150);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }
}

static void build_talk(void)
{
    s_talk_bubble = lv_obj_create(s_scr);   // the typing bubble
    lv_obj_remove_style_all(s_talk_bubble);
    lv_obj_remove_flag(s_talk_bubble, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_talk_bubble, 3 * TALK_DOT + 2 * TALK_DOT_GAP + 40, TALK_DOT + 38);   // 19 x 20 px around the dots
    lv_obj_set_style_bg_color(s_talk_bubble, lv_color_hex(COL_PUFFS), 0);
    lv_obj_set_style_bg_opa(s_talk_bubble, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_talk_bubble, 25, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *d = shape(s_talk_bubble, TALK_DOT, TALK_DOT, COL_DOTS);
        lv_obj_align(d, LV_ALIGN_LEFT_MID, 20 + i * (TALK_DOT + TALK_DOT_GAP), 0);
    }
    lv_obj_align(s_talk_bubble, LV_ALIGN_TOP_LEFT, TALK_COL_L, TALK_BOTTOM - (TALK_DOT + 38));
    lv_obj_add_flag(s_talk_bubble, LV_OBJ_FLAG_HIDDEN);
    // its tail, bottom left, toward the pal (the shared one)
    s_talk_tail[0] = lv_image_create(s_scr);
    lv_obj_remove_flag(s_talk_tail[0], LV_OBJ_FLAG_CLICKABLE);
    const lv_image_dsc_t *td = nav_tail(COL_PUFFS, 25, true);
    if (td) lv_image_set_src(s_talk_tail[0], td);
    // behind the bubble, never over it (9 Dec: drawn on top, the tail covered the first letter)
    lv_obj_move_to_index(s_talk_tail[0], lv_obj_get_index(s_talk_bubble));
    s_talk_tail[1] = lv_obj_create(s_scr);   // unused (was a second dot)
    lv_obj_remove_style_all(s_talk_tail[1]);
    lv_obj_set_size(s_talk_tail[1], 0, 0);
    for (int i = 0; i < 2; i++) lv_obj_add_flag(s_talk_tail[i], LV_OBJ_FLAG_HIDDEN);

    s_heard = lv_label_create(s_scr);
    lv_obj_remove_flag(s_heard, LV_OBJ_FLAG_CLICKABLE);
    // what you said, as your blue iMessage bubble (the chat's look)
    lv_obj_set_style_text_font(s_heard, &inter_regular_28, 0);   // home: Regular 28 (owner, 11 Dec 8:00)
    lv_obj_set_style_text_color(s_heard, lv_color_white(), 0);
    lv_obj_set_style_text_align(s_heard, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_bg_color(s_heard, lv_color_hex(COL_YOU), 0);
    lv_obj_set_style_bg_opa(s_heard, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_heard, 22, 0);
    lv_obj_set_style_pad_hor(s_heard, 18, 0);
    lv_obj_set_style_pad_ver(s_heard, 12, 0);
    lv_obj_set_width(s_heard, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(s_heard, 340, 0);
    lv_obj_set_style_max_height(s_heard, 300, 0);   // no line cap: past ~8 lines it scrolls, following the words
    lv_obj_set_scrollbar_mode(s_heard, LV_SCROLLBAR_MODE_OFF);
    lv_label_set_long_mode(s_heard, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_add_flag(s_heard, LV_OBJ_FLAG_HIDDEN);
    s_heard_tail = lv_image_create(s_scr);
    lv_obj_remove_flag(s_heard_tail, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(s_heard_tail, lv_obj_get_index(s_heard));   // behind the bubble (see the talk tail)
    lv_obj_add_flag(s_heard_tail, LV_OBJ_FLAG_HIDDEN);
}

// show or hide s_heard with its tail at the bottom corner (display lock held)
static void heard_vis(bool show)
{
    hide(s_heard, !show);
    if (show) {
        const lv_image_dsc_t *td = nav_tail(s_heard_you ? COL_YOU : 0xFFFFFF, 22, !s_heard_you);
        if (td) lv_image_set_src(s_heard_tail, td);
        // in the chat's column: yours on the right, above the typing bubble while it shows;
        // Puffs' answer on the left, where the typing bubble was
        bool typing = !lv_obj_has_flag(s_talk_bubble, LV_OBJ_FLAG_HIDDEN);
        int bottom = s_heard_you && typing ? TALK_BOTTOM - (TALK_DOT + 38) - TALK_GAP : TALK_BOTTOM;
        if (s_heard_you) lv_obj_align(s_heard, LV_ALIGN_BOTTOM_RIGHT, -(466 - TALK_COL_R), -(466 - bottom));
        else lv_obj_align(s_heard, LV_ALIGN_BOTTOM_LEFT, TALK_COL_L, -(466 - bottom));
        lv_obj_update_layout(s_heard);
        lv_obj_scroll_to_y(s_heard, LV_COORD_MAX, LV_ANIM_OFF);   // the newest words in view
        lv_obj_align_to(s_heard_tail, s_heard, s_heard_you ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_LEFT,
                        s_heard_you ? NAV_TAIL_OUT : -NAV_TAIL_OUT, 0);
    }
    hide(s_heard_tail, !show || !lv_image_get_src(s_heard_tail));
}

void avatar_talk_wait(const char *heard)
{
    bsp_display_lock(-1);
    hide(s_talk_bubble, false);
    talk_dots(true);
    lv_obj_update_layout(s_talk_bubble);
    lv_obj_invalidate(s_talk_bubble);
    ESP_LOGI("avatar", "thinking: the typing bubble in Puffs' place, your words above it");
    lv_obj_align_to(s_talk_tail[0], s_talk_bubble, LV_ALIGN_BOTTOM_LEFT, -NAV_TAIL_OUT, 0);
    for (int i = 0; i < 2; i++) hide(s_talk_tail[i], false);
    for (int i = 0; i < 3; i++) {
        lv_anim_delete(s_bubble[i], anim_translate_y);
        hide(s_bubble[i], true);
    }
    if (!lv_obj_has_flag(s_heard, LV_OBJ_FLAG_HIDDEN)) heard_vis(true);   // up above it
    bsp_display_unlock();
    avatar_talk_heard(heard);
}

// The pal's answer on home (Show replies in chat off), owner 9 Dec: a white
// bubble, the words appearing as they're spoken (each sentence's words spread
// over its audio), wrapping onto more lines and growing taller; past ~5 lines
// the oldest words scroll off the top.
#define SAY_MAX   1600
#define SAY_WORDS 320
#define SAY_LEAD_MS 250        // the audio starts a moment after its words arrive (jitter buffer)
static char s_say[SAY_MAX];
static size_t s_say_len, s_say_shown;
static uint16_t s_say_end[SAY_WORDS];   // where each queued word ends in s_say
static uint16_t s_say_gap[SAY_WORDS];   // ms before that word shows
static int s_say_n, s_say_i;
static int64_t s_say_due;
static lv_timer_t *s_say_timer;
static bool s_say_on;

static void heard_stop(void);
static void say_render(void)   // display lock held
{
    size_t n = s_say_shown;   // all of it: the bubble grows, then scrolls (owner, 9 Dec)
    lv_label_set_text_fmt(s_heard, "%.*s", (int)n, s_say);
    heard_vis(n != 0);
}

static void say_tick(lv_timer_t *tm)
{
    int64_t now = esp_timer_get_time() / 1000;
    bool changed = false;
    while (s_say_i < s_say_n && now >= s_say_due) {
        s_say_shown = s_say_end[s_say_i++];
        changed = true;
        if (s_say_i < s_say_n) s_say_due += s_say_gap[s_say_i];
    }
    if (changed && s_say_on) say_render();
    if (s_say_i >= s_say_n) lv_timer_pause(tm);
}

static void say_style(void)   // display lock held
{
    heard_stop();
    s_heard_you = false;
    lv_obj_set_style_bg_color(s_heard, lv_color_white(), 0);
    lv_obj_set_style_text_color(s_heard, lv_color_black(), 0);
}

void avatar_reply_reset(void)
{
    bsp_display_lock(-1);
    s_say_len = s_say_shown = 0;
    s_say[0] = 0;
    s_say_n = s_say_i = 0;
    s_say_on = false;
    if (s_say_timer) lv_timer_pause(s_say_timer);
    lv_obj_set_style_text_color(s_heard, lv_color_white(), 0);
    bsp_display_unlock();
}

void avatar_talk_say(const char *sentence, int ms)
{
    if (!sentence || !*sentence) return;
    // each sentence that appears: a click (owner, 17 Dec 5:51 PM), only when the chat isn't showing the
    // same words (18 Dec 9:53 AM: both firing for one sentence felt like a double tap)
    ui_micro_text_tick(false);
    bsp_display_lock(-1);
    if (!s_say_on) { say_style(); s_say_on = true; }
    int64_t now = esp_timer_get_time() / 1000;
    // its words: count them, then spread the sentence's audio time over them
    size_t start = s_say_len;
    if (start && start < SAY_MAX - 1) s_say[s_say_len++] = ' ';
    size_t room = SAY_MAX - 1 - s_say_len, k = strlen(sentence);
    if (k > room) k = room;
    memcpy(s_say + s_say_len, sentence, k);
    s_say_len += k;
    s_say[s_say_len] = 0;
    int words = 0;
    for (size_t i = start; i < s_say_len; i++)
        if (s_say[i] != ' ' && (i + 1 == s_say_len || s_say[i + 1] == ' ')) words++;
    int per = words ? (ms > 0 ? ms : 300 * words) / words : 0;
    bool idle = s_say_i >= s_say_n;
    int first = s_say_n;
    for (size_t i = start; i < s_say_len && s_say_n < SAY_WORDS; i++)
        if (s_say[i] != ' ' && (i + 1 == s_say_len || s_say[i + 1] == ' ')) {
            s_say_end[s_say_n] = (uint16_t)(i + 1);
            s_say_gap[s_say_n] = (uint16_t)(s_say_n == first ? 0 : per);
            s_say_n++;
        }
    if (s_say_n == SAY_WORDS && s_say_end[SAY_WORDS - 1] < s_say_len) s_say_end[SAY_WORDS - 1] = (uint16_t)s_say_len;
    // the first word of this sentence: when its audio starts (right after the
    // last sentence's words, or a moment from now if nothing is playing)
    if (idle) s_say_due = now + (s_say_shown ? per : SAY_LEAD_MS);
    else if (first < s_say_n) s_say_gap[first] = (uint16_t)per;
    if (ms < 0) {   // all at once (the voice was interrupted)
        s_say_i = s_say_n;
        s_say_shown = s_say_len;
        say_render();
    }
    if (!s_say_timer) s_say_timer = lv_timer_create(say_tick, 30, NULL);
    lv_timer_resume(s_say_timer);
    bsp_display_unlock();
}

bool avatar_reply_busy(void) { return s_say_on && s_say_i < s_say_n; }

void avatar_reply_flush(void)
{
    bsp_display_lock(-1);
    if (s_say_on && s_say_i < s_say_n) {
        s_say_i = s_say_n;
        s_say_shown = s_say_len;
        say_render();
    }
    bsp_display_unlock();
}

// No word timings (an answer with no audio): show it all at once, same bubble
void avatar_talk_reply(const char *text)
{
    if (!text || !*text) return;
    bsp_display_lock(-1);
    if (s_say_n) {   // the words are coming in time with the speech: let them
        if (s_say_on) say_render();
        bsp_display_unlock();
        return;
    }
    say_style();
    s_say_on = true;
    ui_micro_text_tick(false);   // the whole reply at once: one click (the chat clicks its own)
    strlcpy(s_say, text, sizeof(s_say));
    s_say_len = s_say_shown = strlen(s_say);
    say_render();
    bsp_display_unlock();
}

// What you said appears a word at a time, as if being dictated (owner, 9 Dec),
// catching up with the words heard so far
static char s_heard_want[640];
static size_t s_heard_shown;
static lv_timer_t *s_heard_timer;

static void heard_render(void)   // display lock held
{
    char *w = s_heard_want;
    size_t n = s_heard_shown;
    lv_label_set_text_fmt(s_heard, "%.*s", (int)n, w);   // all of it (owner, 9 Dec)
    heard_vis(n != 0);
}

static void heard_tick(lv_timer_t *t)
{
    size_t len = strlen(s_heard_want), i = s_heard_shown;
    if (i >= len) { lv_timer_pause(t); return; }
    while (i < len && s_heard_want[i] == ' ') i++;   // the next word
    while (i < len && s_heard_want[i] != ' ') i++;
    s_heard_shown = i;
    heard_render();
    ui_micro_text_tick(false);   // your words, a word at a time (owner, 18 Dec 10:43 AM)
}

static void heard_stop(void)   // display lock held
{
    if (s_heard_timer) lv_timer_pause(s_heard_timer);
    s_heard_want[0] = 0;
    s_heard_shown = 0;
}

void avatar_talk_heard(const char *heard)
{
    if (!heard || !*heard) return;
    bsp_display_lock(-1);
    s_heard_you = true;
    lv_obj_set_style_bg_color(s_heard, lv_color_hex(COL_YOU), 0);
    lv_obj_set_style_text_color(s_heard, lv_color_white(), 0);
    // a later transcript usually extends the last one: keep what's already shown
    if (s_heard_shown > strlen(heard) || strncmp(heard, s_heard_want, s_heard_shown)) s_heard_shown = 0;
    strlcpy(s_heard_want, heard, sizeof(s_heard_want));
    if (s_heard_shown > strlen(s_heard_want)) s_heard_shown = strlen(s_heard_want);
    if (!s_heard_timer) s_heard_timer = lv_timer_create(heard_tick, 107, NULL);   // ~9 words a second (30% slower, owner 9 Dec)
    lv_timer_resume(s_heard_timer);
    if (!s_heard_shown) heard_tick(s_heard_timer);   // the first word at once
    bsp_display_unlock();
}

void avatar_talk_clear(void)
{
    bsp_display_lock(-1);
    heard_stop();
    hide(s_talk_bubble, true);
    talk_dots(false);
    for (int i = 0; i < 2; i++) hide(s_talk_tail[i], true);
    heard_vis(false);
    bsp_display_unlock();
}

// Swipe up to end a conversation: the bubbles fly up off the top while the
// falling notes play, then they're gone (owner, 9 Dec)
static void fly_y(void *o, int32_t v) { lv_obj_set_style_translate_y((lv_obj_t *)o, v, 0); }
static void fly_done(lv_anim_t *a)
{
    lv_obj_t *o = (lv_obj_t *)a->var;
    hide(o, true);
    lv_obj_set_style_translate_y(o, 0, 0);
    if (o == s_talk_bubble) {   // once: the words are forgotten and nothing types back in
        talk_dots(false);
        s_say_len = s_say_shown = 0;
        s_say[0] = 0;
        s_say_n = s_say_i = 0;
        s_say_on = false;
        heard_vis(false);
    }
}
void avatar_talk_fly_away(void)
{
    bsp_display_lock(-1);
    heard_stop();
    s_say_n = s_say_i;   // the words stop typing where they are
    lv_obj_t *objs[] = { s_talk_bubble, s_talk_tail[0], s_talk_tail[1], s_heard, s_heard_tail };
    bool any = false;
    for (unsigned i = 0; i < sizeof(objs) / sizeof(objs[0]); i++) {
        lv_obj_t *o = objs[i];
        if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
        any = true;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, o);
        lv_anim_set_exec_cb(&a, fly_y);
        lv_anim_set_values(&a, 0, -(lv_obj_get_y2(o) + 20));   // all the way off the top
        lv_anim_set_duration(&a, 380);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
        lv_anim_set_completed_cb(&a, fly_done);
        lv_anim_start(&a);
    }
    if (!any || lv_obj_has_flag(s_talk_bubble, LV_OBJ_FLAG_HIDDEN)) {   // nothing (or no answer bubble) to fly: forget the words now
        s_say_len = s_say_shown = 0;
        s_say[0] = 0;
        s_say_n = s_say_i = 0;
        s_say_on = false;
    }
    bsp_display_unlock();
}

void avatar_set_body_image(const lv_image_dsc_t *img)
{
    bsp_display_lock(-1);
    if (img) {
        lv_image_set_src(s_body_img, img);
        hide(s_body_img, false);
        lv_obj_set_style_bg_opa(s_body, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_opa(s_body, LV_OPA_TRANSP, 0);
    }
    bsp_display_unlock();
}

// The old Recording ring and band on home are gone (owner, 9 Dec: "nuke
// it"); Recording still lives in Settings and the status line's dot.
void avatar_set_always_on(bool on) { (void)on; }

void avatar_set_low_color(bool on)
{
    // 8-color Idle mode: lavender z's would posterize, so draw them white
    for (int i = 0; i < 3; i++)
        if (s_sleep_z[i]) lv_obj_set_style_text_color(s_sleep_z[i], lv_color_hex(on ? 0xFFFFFF : 0xF2F2F2), 0);
    if (sprites_active()) sprites_set_low_color(on);
}

// A full-screen panel (Notetaker, Settings) covers home: hide the fox so its
// new frames don't make LVGL redraw underneath (the panel's own disc still gets them).
lv_obj_t *avatar_sprite_obj(void) { return s_sprite; }   // Voice chat (beta): its home face sits over it
// Voice chat (beta)'s home face is up (lock held): the full-size pal hides under it but keeps playing
// (the face shows its frames smaller); the cover rules still hold it under panels as before
void avatar_vcface(bool on)
{
    if (s_vcface == on) return;
    s_vcface = on;
    pal_cover_apply();
}

void avatar_cover(bool covered)
{
    s_covered = covered;
    // covered by a Watching page: stop reading frames from the card too, not
    // just hide them (they decoded at ~18 fps behind the draft, 9 Dec audit)
    pal_cover_apply();
}

// The Watch home screen is up (home_watch.c): the pal is behind it, so it is hidden and its frames held
// like under a panel. Its last frame stays readable for the chat's colours (avatar_pal_colours).
void avatar_face(bool on)
{
    if (on) {
        s_face = true;
        pal_cover_apply();   // the pal first: hidden and held (not marked: the cover rule brings it back)
        // everything else under the face (the ring, the drawn critter and its moods): hidden, marked
        for (int i = 0; s_face_obj && i < lv_obj_get_index(s_face_obj); i++) {
            lv_obj_t *o = lv_obj_get_child(s_scr, i);
            if (o == s_sprite || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
            lv_obj_add_flag(o, FACE_HID);
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        for (int i = 0; s_face_obj && i < lv_obj_get_index(s_face_obj); i++) {
            lv_obj_t *o = lv_obj_get_child(s_scr, i);
            if (!lv_obj_has_flag(o, FACE_HID)) continue;
            lv_obj_remove_flag(o, FACE_HID);
            if (o == s_critter && sprites_active()) continue;   // the pal came meanwhile: it stands in no more
            lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
        s_face = false;
        pal_cover_apply();
    }
}
void avatar_put_above_pal(lv_obj_t *o)
{
    s_face_obj = o;
    if (s_sprite) lv_obj_move_to_index(o, lv_obj_get_index(s_sprite) + 1);
}

// ------------------------------------------------------- chat backdrop
// One still of the pal behind the open chat (owner, 10 Dec): instead of a
// live pal under a dark veil, the frame on screen when the chat opens is
// averaged down to quarter size (4x4 blocks), box-blurred twice each way
// (close to a Gaussian), halved in brightness and scaled back up. Drawn once;
// the chat then shows it as a plain picture and the pal is paused.
#define BLUR_Q 4
#define BLUR_R 2
static void blur_line(const uint8_t *in, uint8_t *out, int n, int step)   // one row or column, 3 channels
{
    // a running sum of the 2R+1 window (edges repeat the end pixel): the same sums as adding
    // the window afresh for every pixel, in one pass (perf/30fps, 13 Dec)
    for (int k = 0; k < 3; k++) {
        int sum = 0;
        for (int d = -BLUR_R; d <= BLUR_R; d++) {
            int j = d < 0 ? 0 : d >= n ? n - 1 : d;
            sum += in[j * step + k];
        }
        for (int i = 0; i < n; i++) {
            out[i * step + k] = (uint8_t)(sum / (2 * BLUR_R + 1));
            int add = i + 1 + BLUR_R, drop = i - BLUR_R;
            add = add >= n ? n - 1 : add;
            drop = drop < 0 ? 0 : drop;
            sum += in[add * step + k] - in[drop * step + k];
        }
    }
}

bool avatar_pal_blur(uint16_t *dst, int S) { return avatar_pal_blur_keep(dst, S, 128); }   // the chat: 50%

// For the gradient backdrops (ui_backdrop; chat, alerts): three averages of the pal's own
// colours, every other pixel. The frame is mostly black around the pal, so near-black pixels
// are left out: an average over them all came out almost black (owner, 13 Dec 10:11: "no
// gradient visible"). A region with no colour in it takes the whole frame's colour.
#define PAL_DARK 24   // r + g + b (5/6/5 bits) under this is background, not pal
static bool frame_avg(const uint16_t *px, int stride, int x0, int x1, int y0, int y1, int pct, uint32_t *out)
{
    uint32_t r = 0, g = 0, b = 0, k = 0;
    for (int y = y0; y < y1; y += 2)
        for (int x = x0; x < x1; x += 2) {
            uint16_t p = px[y * stride + x];
            uint32_t pr = p >> 11, pg = (p >> 5) & 0x3F, pb = p & 0x1F;
            if (pr + pg + pb < PAL_DARK) continue;
            r += pr; g += pg; b += pb; k++;
        }
    if (k < 16) return false;
    r = r * 255 / (31 * k) * (uint32_t)pct / 100;
    g = g * 255 / (63 * k) * (uint32_t)pct / 100;
    b = b * 255 / (31 * k) * (uint32_t)pct / 100;
    *out = (r << 16) | (g << 8) | b;
    return true;
}
bool avatar_pal_colours(uint32_t *tl, uint32_t *tr, uint32_t *bot, int pct)
{
    if (!s_sprite || !sprites_active() || (lv_obj_has_flag(s_sprite, LV_OBJ_FLAG_HIDDEN) && !s_face && !s_vcface)) return false;   // under the Watch face: its last frame
    const void *src = lv_image_get_src(s_sprite);
    if (!src || lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE) return false;
    const lv_image_dsc_t *d = (const lv_image_dsc_t *)src;
    if (d->header.cf != LV_COLOR_FORMAT_RGB565 || !d->data) return false;
    const int w = d->header.w, h = d->header.h, stride = d->header.stride ? d->header.stride / 2 : w;
    const uint16_t *px = (const uint16_t *)d->data;
    uint32_t all;
    if (!frame_avg(px, stride, 0, w, 0, h, pct, &all)) return false;   // a black frame: no backdrop
    if (!frame_avg(px, stride, 0, w / 2, 0, h / 2, pct, tl)) *tl = all;
    if (!frame_avg(px, stride, w / 2, w, 0, h / 2, pct, tr)) *tr = all;
    if (!frame_avg(px, stride, 0, w, h / 2, h, pct, bot)) *bot = all;
    ESP_LOGI("avatar", "pal colours at %d%%: %06x %06x %06x", pct, (unsigned)*tl, (unsigned)*tr, (unsigned)*bot);
    return true;
}

// keep: how much light is left, of 256 (128 = half, the chat; the Alerts pane keeps more)
bool avatar_pal_blur_keep(uint16_t *dst, int S, int keep)
{
    if (!dst || !s_sprite || !sprites_active() || (lv_obj_has_flag(s_sprite, LV_OBJ_FLAG_HIDDEN) && !s_face && !s_vcface)) return false;
    const void *src = lv_image_get_src(s_sprite);
    if (!src || lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE) return false;
    const lv_image_dsc_t *d = (const lv_image_dsc_t *)src;
    if (d->header.cf != LV_COLOR_FORMAT_RGB565 || !d->data) return false;
    int64_t t0 = esp_timer_get_time();
    const int w = d->header.w, h = d->header.h, stride = d->header.stride ? d->header.stride / 2 : w;
    const int ox = (S - w) / 2, oy = (S - h) / 2;
    const uint16_t *px = (const uint16_t *)d->data;
    const int N = (S + BLUR_Q - 1) / BLUR_Q;
    uint8_t *a = heap_caps_malloc((size_t)N * N * 3 * 2, MALLOC_CAP_SPIRAM);
    if (!a) return false;
    uint8_t *b = a + N * N * 3;
    // 1. quarter size: the average of each 4x4 block (outside the frame is black)
    for (int cy = 0; cy < N; cy++)
        for (int cx = 0; cx < N; cx++) {
            int r = 0, g = 0, bl = 0;
            for (int j = 0; j < BLUR_Q; j++) {
                int fy = cy * BLUR_Q + j - oy;
                if (fy < 0 || fy >= h) continue;
                const uint16_t *row = px + fy * stride;
                for (int i = 0; i < BLUR_Q; i++) {
                    int fx = cx * BLUR_Q + i - ox;
                    if (fx < 0 || fx >= w) continue;
                    uint16_t p = row[fx];
                    r += (p >> 11) << 3; g += ((p >> 5) & 0x3F) << 2; bl += (p & 0x1F) << 3;
                }
            }
            uint8_t *o = a + (cy * N + cx) * 3;
            o[0] = r / (BLUR_Q * BLUR_Q); o[1] = g / (BLUR_Q * BLUR_Q); o[2] = bl / (BLUR_Q * BLUR_Q);
        }
    // 2. box blur, twice across and twice down
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < N; y++) blur_line(a + y * N * 3, b + y * N * 3, N, 3);
        for (int x = 0; x < N; x++) blur_line(b + x * 3, a + x * 3, N, N * 3);
    }
    int64_t t1 = esp_timer_get_time();
    // 3. back to full size (bilinear), at half brightness. Each output row:
    // the two source rows mixed once (vrow), then across with fixed per-column
    // weights; built in internal RAM and copied out (187 ms before, 10 Dec)
    static int16_t xs0[466], xs1[466];
    static uint16_t wxs[466];
    int32_t *vrow = heap_caps_malloc(N * 3 * sizeof(int32_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint16_t *line = heap_caps_malloc(S * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!vrow || !line || S > 466) { free(vrow); free(line); heap_caps_free(a); return false; }
    for (int x = 0; x < S; x++) {
        int fx = (x * 256 + 128) / BLUR_Q - 128;
        if (fx < 0) fx = 0;
        xs0[x] = (int16_t)((fx >> 8) * 3);
        xs1[x] = (int16_t)(((fx >> 8) + 1 < N ? (fx >> 8) + 1 : (fx >> 8)) * 3);
        wxs[x] = (uint16_t)(fx & 255);
    }
    for (int y = 0; y < S; y++) {
        int fy = (y * 256 + 128) / BLUR_Q - 128;
        if (fy < 0) fy = 0;
        int y0 = fy >> 8, wy = fy & 255, y1 = y0 + 1 < N ? y0 + 1 : y0;
        const uint8_t *r0 = a + y0 * N * 3, *r1 = a + y1 * N * 3;
        for (int i = 0; i < N * 3; i++) vrow[i] = r0[i] * (256 - wy) + r1[i] * wy;
        for (int x = 0; x < S; x++) {
            const int32_t *p0 = vrow + xs0[x], *p1 = vrow + xs1[x];
            int wx = wxs[x], ix = 256 - wx;
            // >> 16 back to 8 bits, x keep/256. 32 bits hold it: the mix is at most 255 * 256 * 256
            // and keep at most 256, 4,278,190,080 < 2^32 (was 64-bit maths, the same values)
            int r = (int)(((uint32_t)(p0[0] * ix + p1[0] * wx) * (uint32_t)keep) >> 24);
            int g = (int)(((uint32_t)(p0[1] * ix + p1[1] * wx) * (uint32_t)keep) >> 24);
            int bb = (int)(((uint32_t)(p0[2] * ix + p1[2] * wx) * (uint32_t)keep) >> 24);
            line[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (bb >> 3));
        }
        memcpy(dst + y * S, line, S * 2);
    }
    free(vrow);
    free(line);
    ESP_LOGI("avatar", "chat backdrop: shrink+blur %d ms, scale up %d ms", (int)((t1 - t0) / 1000), (int)((esp_timer_get_time() - t1) / 1000));
    heap_caps_free(a);
    ESP_LOGI("avatar", "chat backdrop: pal frame %dx%d blurred in %d ms", w, h, (int)((esp_timer_get_time() - t0) / 1000));
    return true;
}

// ------------------------------------------------------------ tap on the pal
// A squash-and-stretch bounce (owner, 9 Dec). The floating hearts are gone (owner, 10 Dec).

static void anim_zoom_xy(void *o, int32_t v)
{
    // v: 0..1000 through the bounce; squash, stretch, settle
    static const int16_t sx[] = { 256, 300, 230, 270, 248, 256 }, sy[] = { 256, 210, 290, 245, 262, 256 };
    int i = v / 200, f = v % 200;
    if (i >= 5) { i = 4; f = 200; }
    lv_image_set_scale_x(o, sx[i] + (sx[i + 1] - sx[i]) * f / 200);
    lv_image_set_scale_y(o, sy[i] + (sy[i + 1] - sy[i]) * f / 200);
}

void avatar_tap(int x, int y, bool on_pal)
{
    bsp_display_lock(-1);
    lv_obj_t *pal = lv_obj_has_flag(s_sprite, LV_OBJ_FLAG_HIDDEN) ? NULL : s_sprite;
    if (s_vcface && on_pal) {   // UI v2: the pal on screen is the face's (its own bounce)
        vcface_bounce();
        pal = NULL;
    }
    if (pal && on_pal) {   // the pal bounces too
        lv_image_set_pivot(pal, lv_obj_get_width(pal) / 2, lv_obj_get_height(pal) * 9 / 10);   // squash onto its feet
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, pal);
        lv_anim_set_exec_cb(&a, anim_zoom_xy);
        lv_anim_set_values(&a, 0, 1000);
        lv_anim_set_duration(&a, 420);
        lv_anim_start(&a);
    }
    bsp_display_unlock();
}

// Lay out the status group: [hat][bolt|low][%] then the badge, the whole row centred on the
// screen's middle line at y 64 (display lock held). Again whenever either changes width.
static void status_place(void)
{
    if (!s_batt) return;
    bool batt = !lv_obj_has_flag(s_batt, LV_OBJ_FLAG_HIDDEN);
    bool badge = s_status_badge && s_status_badge_on;
    lv_obj_update_layout(s_batt);
    int bw = batt ? lv_obj_get_width(s_batt) : 0, bh = lv_obj_get_height(s_batt);
    int gw = badge ? lv_obj_get_width(s_status_badge) : 0, gh = badge ? lv_obj_get_height(s_status_badge) : 0;
    int gap = bw && gw ? STATUS_BADGE_GAP : 0;
    int left = 233 - (bw + gap + gw) / 2;
    lv_obj_set_align(s_batt, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(s_batt, left, STATUS_MID_Y - bh / 2);
    if (badge) {
        lv_obj_set_align(s_status_badge, LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(s_status_badge, left + bw + gap, STATUS_MID_Y - gh / 2);
    }
}

// the battery number at the top of home (percent < 0: no battery, hidden)
void avatar_set_battery(int percent, bool charging)
{
    static int last_p = -2, last_c = -1;
    if (!s_batt || (percent == last_p && (int)charging == last_c)) return;
    // never an endless wait from the main loop: busy 2 s, the next pass (2 s later) tries again
    // (three freeze restarts on battery waited here, 13 Dec 1:20-1:33 PM)
    if (bsp_display_lock(2000) != ESP_OK) return;
    last_p = percent;
    last_c = charging;
    if (percent < 0) lv_obj_add_flag(s_batt, LV_OBJ_FLAG_HIDDEN);
    else {
        bool low = percent < STATUS_LOW_PCT && !charging;
        lv_label_set_text_fmt(s_batt_n, "%d%%", percent);
        lv_obj_set_style_text_color(s_batt_n, lv_color_hex(low ? STATUS_RED : STATUS_GREY), 0);
        if (low) lv_obj_remove_flag(s_batt_low, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_batt_low, LV_OBJ_FLAG_HIDDEN);
        if (charging) lv_obj_remove_flag(s_batt_bolt, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_batt_bolt, LV_OBJ_FLAG_HIDDEN);
        // the status strip shows the battery and Silent now (17 Dec 2:04 PM): this row stays hidden,
        // and the alerts badge sits alone, centred just below the strip (status_place)
    }
    status_place();
    bsp_display_unlock();
}

// USB just went in (person, 17 Dec, #4): the green bolt by the % pops in with one ring
void avatar_bolt_pop(void)
{
    if (!s_batt_bolt) return;
    if (bsp_display_lock(2000) != ESP_OK) return;   // never an endless wait from the main loop
    if (!lv_obj_has_flag(s_batt, LV_OBJ_FLAG_HIDDEN)) ui_micro_bolt_pop(s_batt_bolt, STATUS_GREEN);
    bsp_display_unlock();
}

// a failed ask's line on home shakes: nope (person, 17 Dec, #3; main.c buzzes)
void avatar_shake_status(void)
{
    if (!s_status) return;
    if (bsp_display_lock(2000) != ESP_OK) return;   // never an endless wait from the main loop
    if (!lv_obj_has_flag(s_status, LV_OBJ_FLAG_HIDDEN)) ui_micro_shake(s_status, false);
    bsp_display_unlock();
}

void avatar_badge_beside(lv_obj_t *badge, bool shown)
{
    if (!s_batt || (badge == s_status_badge && shown == s_status_badge_on)) return;
    bsp_display_lock(-1);
    s_status_badge = badge;
    s_status_badge_on = shown;
    status_place();
    bsp_display_unlock();
}

void avatar_set_incognito(bool on)
{
    if (!s_batt_incog) return;
    bsp_display_lock(-1);
    if (on) lv_obj_remove_flag(s_batt_incog, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_batt_incog, LV_OBJ_FLAG_HIDDEN);
    status_place();
    bsp_display_unlock();
    ui_status_silent(on);
}
