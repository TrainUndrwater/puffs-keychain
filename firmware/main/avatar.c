#include "avatar.h"
#include <math.h>
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "audio.h"
#include "sprites.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_16);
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
static lv_obj_t *s_talk_bubble, *s_talk_tail[2], *s_heard;   // quick ask on home
static void build_talk(void);
static lv_obj_t *s_cheek[2], *s_ring, *s_zz, *s_timer, *s_status;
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
static void anim_scale(void *obj, int32_t v) { lv_obj_set_style_transform_scale(obj, v, 0); }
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

static void fx_z(void *obj, int32_t v)          // v 0..1000 over one loop
{
    float u = v / 1000.0f;
    lv_obj_set_style_translate_x(obj, (int32_t)(40 * u), 0);
    lv_obj_set_style_translate_y(obj, (int32_t)(-60 * u), 0);
    lv_obj_set_style_transform_scale(obj, (int32_t)(256 * (0.5f + 0.29f * u)), 0);   // 14 -> 22 px, small and soft
    float fade = u < 0.2f ? u / 0.2f : (u > 0.7f ? (1 - u) / 0.3f : 1);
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
        s_sleep_z[i] = label(s_scr, &inter_bold_28, 0xF2F2F2);   // soft white
        lv_label_set_text(s_sleep_z[i], "z");
        lv_obj_set_pos(s_sleep_z[i], 296, 104);   // just above and right of the head, clear of the new busts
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

    s_note_hint = label(s_scr, &inter_semibold_22, 0xE8E4F4);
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

    s_status = label(s_scr, &inter_semibold_16, 0xB8B2CC);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(s_status, 260);
    lv_obj_align(s_status, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_add_flag(s_status, LV_OBJ_FLAG_HIDDEN);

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
        // a quick ask shows its "One sec..." bubble instead of the dots
        for (int i = 0; i < 3 && lv_obj_has_flag(s_talk_bubble, LV_OBJ_FLAG_HIDDEN); i++) {
            hide(s_bubble[i], false);
            start_anim(s_bubble[i], anim_translate_y, 0, -14, 450, 450, LV_ANIM_REPEAT_INFINITE, i * 180);
        }
        break;
    case MOOD_MUTED:   // Recording off is the everyday state now: the pal just idles,
        break;         // no "z Z" (it read as sleeping while awake, owner 9 Dec)
    case MOOD_SLEEP:   // dozing (the screen is dimmed too): z's drift up and right
        set_eyes_closed(true);
        for (int i = 0; i < 3; i++) {
            hide(s_sleep_z[i], false);
            lv_obj_set_style_opa(s_sleep_z[i], 0, 0);
            fx_anim(s_sleep_z[i], fx_z, 0, 1000, 2600, i * 867, LV_ANIM_REPEAT_INFINITE);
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

    {   // breathing
        lv_anim_delete(s_critter, anim_translate_y);
        lv_obj_set_style_translate_y(s_critter, 0, 0);
        lv_anim_delete(&s_face_bob, anim_face);
        start_anim(&s_face_bob, anim_face, 0, -4, 1400, 1400, LV_ANIM_REPEAT_INFINITE, 0);
    }
    bsp_display_unlock();
}

void avatar_set_status(const char *text)
{
    bsp_display_lock(-1);
    if (text) {
        lv_label_set_text(s_status, text);
        hide(s_status, false);
    } else {
        hide(s_status, true);
    }
    bsp_display_unlock();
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
// After you let go of BOOT on home: a cream "One sec..." bubble by the pal's
// head and the words the Mac heard at the bottom, on a black pill so they
// read over the pal. Small opaque boxes (no masks): cheap to draw over the
// frames.
LV_FONT_DECLARE(inter_black_24_rec);   // Inter Black, only the letters of "Recording"
LV_FONT_DECLARE(puffs_font_bold_22);
LV_FONT_DECLARE(inter_regular_22);
#define COL_YOU       0x0A84FF   // iMessage blue: your words
#define COL_CREAM     0xF3EDE4
#define COL_CREAM_INK 0x2A2724

static void build_talk(void)
{
    s_talk_bubble = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_talk_bubble);
    lv_obj_remove_flag(s_talk_bubble, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_talk_bubble, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(s_talk_bubble, lv_color_hex(COL_CREAM), 0);
    lv_obj_set_style_bg_opa(s_talk_bubble, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_talk_bubble, 26, 0);
    lv_obj_set_style_pad_hor(s_talk_bubble, 22, 0);
    lv_obj_set_style_pad_ver(s_talk_bubble, 12, 0);
    lv_obj_t *l = lv_label_create(s_talk_bubble);
    lv_obj_set_style_text_font(l, &inter_semibold_22, 0);   // one font for all talk text (owner, 9 Dec)
    lv_obj_set_style_text_color(l, lv_color_hex(COL_CREAM_INK), 0);
    lv_label_set_text(l, "One sec\xE2\x80\xA6");
    lv_obj_align(s_talk_bubble, LV_ALIGN_CENTER, 78, -150);
    lv_obj_add_flag(s_talk_bubble, LV_OBJ_FLAG_HIDDEN);
    // two small dots lead from the bubble down to the pal's head
    for (int i = 0; i < 2; i++) {
        s_talk_tail[i] = shape(s_scr, 14 - i * 5, 14 - i * 5, COL_CREAM);
        lv_obj_align(s_talk_tail[i], LV_ALIGN_CENTER, 34 - i * 16, -112 + i * 14);
        lv_obj_add_flag(s_talk_tail[i], LV_OBJ_FLAG_HIDDEN);
    }

    s_heard = lv_label_create(s_scr);
    lv_obj_remove_flag(s_heard, LV_OBJ_FLAG_CLICKABLE);
    // what you said, as your blue iMessage bubble (the chat's look)
    lv_obj_set_style_text_font(s_heard, &inter_semibold_22, 0);
    lv_obj_set_style_text_color(s_heard, lv_color_white(), 0);
    lv_obj_set_style_text_align(s_heard, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_bg_color(s_heard, lv_color_hex(COL_YOU), 0);
    lv_obj_set_style_bg_opa(s_heard, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_heard, 22, 0);
    lv_obj_set_style_pad_hor(s_heard, 16, 0);
    lv_obj_set_style_pad_ver(s_heard, 10, 0);
    lv_obj_set_width(s_heard, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(s_heard, 320, 0);
    lv_label_set_long_mode(s_heard, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_align(s_heard, LV_ALIGN_BOTTOM_MID, 0, -58);
    lv_obj_add_flag(s_heard, LV_OBJ_FLAG_HIDDEN);
}

void avatar_talk_wait(const char *heard)
{
    bsp_display_lock(-1);
    hide(s_talk_bubble, false);
    for (int i = 0; i < 2; i++) hide(s_talk_tail[i], false);
    for (int i = 0; i < 3; i++) {
        lv_anim_delete(s_bubble[i], anim_translate_y);
        hide(s_bubble[i], true);
    }
    bsp_display_unlock();
    avatar_talk_heard(heard);
}

// The pal's answer on home (Show replies in chat off), owner 9 Dec: a white
// bubble, the words appearing as they're spoken (each sentence's words spread
// over its audio), wrapping onto more lines and growing taller; past ~5 lines
// the oldest words scroll off the top.
#define SAY_MAX   480
#define SAY_WORDS 128
#define SAY_SHOW  130          // about five lines in the bubble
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
    const char *t = s_say;
    size_t n = s_say_shown;
    if (n > SAY_SHOW) {   // keep the newest words: start at a word boundary
        t = s_say + n - SAY_SHOW;
        while (*t && *t != ' ' && t < s_say + n) t++;
        while (*t == ' ') t++;
    }
    lv_label_set_text_fmt(s_heard, "%.*s", (int)(s_say + n - t), t);
    hide(s_heard, n == 0);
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
    if (!s_say_timer) s_say_timer = lv_timer_create(say_tick, 30, NULL);
    lv_timer_resume(s_say_timer);
    bsp_display_unlock();
}

bool avatar_reply_busy(void) { return s_say_on && s_say_i < s_say_n; }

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
    strlcpy(s_say, text, sizeof(s_say));
    s_say_len = s_say_shown = strlen(s_say);
    say_render();
    bsp_display_unlock();
}

// What you said appears a word at a time, as if being dictated (owner, 9 Dec),
// catching up with the words heard so far
static char s_heard_want[320];
static size_t s_heard_shown;
static lv_timer_t *s_heard_timer;

static void heard_render(void)   // display lock held
{
    char *w = s_heard_want;
    size_t n = s_heard_shown;
    // at most two lines: keep the end of what you said
    if (n > 56) {
        const char *t = w + n - 53;
        while (t < w + n && (*t & 0xC0) == 0x80) t++;   // not mid-character
        lv_label_set_text_fmt(s_heard, "\xE2\x80\xA6%.*s", (int)(w + n - t), t);
    } else {
        lv_label_set_text_fmt(s_heard, "%.*s", (int)n, w);
    }
    hide(s_heard, n == 0);
}

static void heard_tick(lv_timer_t *t)
{
    size_t len = strlen(s_heard_want), i = s_heard_shown;
    if (i >= len) { lv_timer_pause(t); return; }
    while (i < len && s_heard_want[i] == ' ') i++;   // the next word
    while (i < len && s_heard_want[i] != ' ') i++;
    s_heard_shown = i;
    heard_render();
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
    lv_obj_set_style_bg_color(s_heard, lv_color_hex(COL_YOU), 0);
    lv_obj_set_style_text_color(s_heard, lv_color_white(), 0);
    // a later transcript usually extends the last one: keep what's already shown
    if (s_heard_shown > strlen(heard) || strncmp(heard, s_heard_want, s_heard_shown)) s_heard_shown = 0;
    strlcpy(s_heard_want, heard, sizeof(s_heard_want));
    if (s_heard_shown > strlen(s_heard_want)) s_heard_shown = strlen(s_heard_want);
    if (!s_heard_timer) s_heard_timer = lv_timer_create(heard_tick, 75, NULL);   // ~13 words a second
    lv_timer_resume(s_heard_timer);
    if (!s_heard_shown) heard_tick(s_heard_timer);   // the first word at once
    bsp_display_unlock();
}

void avatar_talk_clear(void)
{
    bsp_display_lock(-1);
    heard_stop();
    hide(s_talk_bubble, true);
    for (int i = 0; i < 2; i++) hide(s_talk_tail[i], true);
    hide(s_heard, true);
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
static bool s_covered;   // an app is over home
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
void avatar_cover(bool covered)
{
    s_covered = covered;
    if (!s_sprite || !sprites_active()) return;
    if (covered) lv_obj_add_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_sprite, LV_OBJ_FLAG_HIDDEN);
}

// ------------------------------------------------------------ tap on the pal
// A squash-and-stretch bounce and a few hearts floating up (owner, 9 Dec).
#define HEART_N  12   // at most this many on screen; more taps reuse the oldest
#define HEART_PX 64
static lv_obj_t *s_heart[HEART_N];
static int s_heart_next;
static lv_image_dsc_t s_heart_dsc;
static uint8_t *s_heart_px;
typedef struct { int16_t x0, y0, rise, wob, s0, s1; float ph; } heart_fly_t;
static heart_fly_t s_fly[HEART_N];

static bool heart_in(float x, float y)   // our own implicit heart, x right, y up, about -1.3..1.3
{
    float a = x * x + y * y - 1;
    return a * a * a - x * x * y * y * y <= 0;
}

static void heart_make(void)
{
    // a soft, puffy heart (owner, 9 Dec): pale peach-pink, lit from the top left,
    // a little darker round the bottom, a soft highlight. Drawn here, once.
    enum { N = HEART_PX, SS = 4, R = 14 };
    static uint8_t cov[N * N];
    s_heart_px = heap_caps_malloc(N * N * 4, MALLOC_CAP_SPIRAM);
    float *dome = heap_caps_malloc(N * N * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!s_heart_px || !dome) { heap_caps_free(s_heart_px); heap_caps_free(dome); s_heart_px = NULL; return; }
    for (int py = 0; py < N; py++)
        for (int px = 0; px < N; px++) {
            int c = 0;
            for (int sy = 0; sy < SS; sy++)
                for (int sx = 0; sx < SS; sx++)
                    c += heart_in(((px + (sx + 0.5f) / SS) / N - 0.5f) * 2.7f, -((py + (sy + 0.5f) / SS) / N - 0.56f) * 2.7f);
            cov[py * N + px] = c * 255 / (SS * SS);
        }
    // height: how far inside the edge, rounded into a dome
    for (int py = 0; py < N; py++)
        for (int px = 0; px < N; px++) {
            float d = R;
            if (cov[py * N + px] < 128) d = 0;
            else
                for (int dy = -R; dy <= R; dy++)
                    for (int dx = -R; dx <= R; dx++) {
                        int qx = px + dx, qy = py + dy;
                        bool out = qx < 0 || qy < 0 || qx >= N || qy >= N || cov[qy * N + qx] < 128;
                        if (out) { float e = sqrtf(dx * dx + dy * dy); if (e < d) d = e; }
                    }
            float t = d / R;
            dome[py * N + px] = sqrtf(t * (2 - t));   // a round shoulder, flat top
        }
    const float L[3] = { -0.45f, -0.55f, 0.70f };   // light from the top left, toward you
    for (int py = 0; py < N; py++)
        for (int px = 0; px < N; px++) {
            float hx = (dome[py * N + (px < N - 1 ? px + 1 : px)] - dome[py * N + (px ? px - 1 : px)]) * 0.5f;
            float hy = (dome[(py < N - 1 ? py + 1 : py) * N + px] - dome[(py ? py - 1 : py) * N + px]) * 0.5f;
            float nx = -hx * 5, ny = -hy * 5, nz = 1, nl = sqrtf(nx * nx + ny * ny + nz * nz);
            nx /= nl; ny /= nl; nz /= nl;
            float dif = nx * L[0] + ny * L[1] + nz * L[2];
            if (dif < 0) dif = 0;
            float hz = nz + 1, hlen = sqrtf(nx * nx + ny * ny + hz * hz);   // half vector toward the viewer
            float spec = powf(fmaxf(0, (nx * L[0] + ny * L[1] + hz * L[2]) / hlen), 30) * 0.22f;   // a gentle highlight
            float k = 0.80f + 0.25f * dif - 0.06f * ((float)py / N);   // a slight 3D hint, low contrast (owner, 9 Dec)
            float r = 229 * k + 255 * spec, g = 48 * k + 255 * spec, b = 59 * k + 255 * spec;   // heart red #E5303B
            uint8_t *o = s_heart_px + (py * N + px) * 4;
            o[0] = (uint8_t)fminf(255, b); o[1] = (uint8_t)fminf(255, g); o[2] = (uint8_t)fminf(255, r);
            o[3] = cov[py * N + px];
        }
    heap_caps_free(dome);
    s_heart_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = N, .h = N, .stride = N * 4 },
        .data_size = N * N * 4, .data = s_heart_px,
    };
}

// one animation drives each heart: up, a little sway, a little bigger, fading at the end
static void heart_fly(void *o, int32_t v)   // v: 0..1000
{
    int i = (int)(intptr_t)lv_obj_get_user_data(o);
    const heart_fly_t *f = &s_fly[i];
    float t = v / 1000.0f, up = 1 - (1 - t) * (1 - t);   // ease out
    lv_obj_set_pos(o, f->x0 + (int)(f->wob * sinf(f->ph + t * 6.0f)), f->y0 - (int)(f->rise * up));
    lv_image_set_scale(o, f->s0 + (int)((f->s1 - f->s0) * t));
    int opa = t < 0.06f ? (int)(255 * t / 0.06f) : t > 0.67f ? (int)(255 * (1 - t) / 0.33f) : 255;   // fades in the last third
    lv_obj_set_style_opa(o, opa, 0);
}
static void heart_done(lv_anim_t *a) { lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN); }

static void hearts_burst(int tx, int ty)   // display lock held
{
    if (!s_heart_px) heart_make();
    if (!s_heart_px) return;
    int n = 6 + (int)(esp_random() % 4);   // 6 to 9
    for (int j = 0; j < n; j++) {
        int i = s_heart_next;
        s_heart_next = (s_heart_next + 1) % HEART_N;
        if (!s_heart[i]) {
            s_heart[i] = lv_image_create(s_scr);
            lv_image_set_src(s_heart[i], &s_heart_dsc);
            lv_obj_remove_flag(s_heart[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_user_data(s_heart[i], (void *)(intptr_t)i);
            lv_image_set_pivot(s_heart[i], HEART_PX / 2, HEART_PX / 2);
        }
        lv_obj_t *h = s_heart[i];
        lv_anim_delete(h, NULL);
        lv_obj_move_foreground(h);
        // scattered round where you tapped, out to 70-110 px (owner, 9 Dec)
        float ang = (esp_random() % 628) / 100.0f, rad = 70 + (int)(esp_random() % 41) * ((j % 3) ? 1.0f : 0.4f);
        int cx = tx + (int)(rad * cosf(ang)), cy = ty + (int)(rad * sinf(ang));
        int size = 14 + (int)(esp_random() % 47);   // 14..60 px
        heart_fly_t *f = &s_fly[i];
        f->x0 = cx - HEART_PX / 2;
        f->y0 = cy - HEART_PX / 2;
        f->rise = 60 + (int)(esp_random() % 61);
        f->wob = 4 + (int)(esp_random() % 9);
        f->ph = (esp_random() % 628) / 100.0f;
        f->s0 = size * 256 / HEART_PX;
        f->s1 = f->s0 * 118 / 100;
        lv_obj_set_style_opa(h, LV_OPA_TRANSP, 0);
        heart_fly(h, 0);
        lv_obj_remove_flag(h, LV_OBJ_FLAG_HIDDEN);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, h);
        lv_anim_set_exec_cb(&a, heart_fly);
        lv_anim_set_values(&a, 0, 1000);
        lv_anim_set_delay(&a, j * 70);
        lv_anim_set_duration(&a, 2500 + (int)(esp_random() % 500));   // longer on screen (owner, 9 Dec)
        lv_anim_set_completed_cb(&a, heart_done);
        lv_anim_start(&a);
    }
}

static void anim_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, v, 0); }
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
    hearts_burst(x, y);   // hearts for a tap anywhere on home (owner, 9 Dec)
    bsp_display_unlock();
}
