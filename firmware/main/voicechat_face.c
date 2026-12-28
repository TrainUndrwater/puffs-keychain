// Voice chat (beta), v2: the home face. See voicechat_face.h.
//
// Speed: the pal on the face is the home player's own frames shown through a mirror image
// (sprites_set_mirror), scaled down: no second decoder, and only its box redraws. The home pal's
// full-size picture is hidden under the face, so its frames invalidate nothing. The clock changes
// once a minute (its own timer, aimed at the minute).
//
// The clock behind the pal (owner, 19 Dec 12:43 PM, "not see-through ... a slightly lighter gray"): its
// grey gradient digits are written once a minute straight from the font's digits into one buffer made
// at build (vc_clock_render: no snapshot, nothing allocated after build, so nothing to fail). It
// draws after the pal, straight onto the strip, but only above the pal's outline: per
// column, the pal's first lit pixel from the top in the frame on screen. The pal's frame is an opaque
// square, so this is how its head covers the digits' feet with no alpha in the frame. Only the rows
// where the two meet do any work on a pal frame (~40 px of the clock's height).
#include "voicechat_face.h"
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "voicechat_logic.h"
#include "avatar.h"
#include "sprites.h"
#include "wallclock.h"
#include "home_watch_logic.h"
#include "nav.h"
#include "camplay.h"
#include "cam_alert.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "src/core/lv_obj_private.h"
#include "use_log.h"
#include "font/lv_font_fmt_txt.h"
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(oswald_180_clock);   // Oswald Regular 180 px, digits and colon only
LV_FONT_DECLARE(inter_semibold_16);
#define CLOCK_FONT oswald_180_clock

static const char *TAG = "vchat";

#define CLOCK_LS  -2         // letter spacing, as the label had
#define CLOCK_FONT_BITMAP (((const lv_font_fmt_txt_dsc_t *)CLOCK_FONT.dsc)->glyph_bitmap)
#define CLOCK_TOP_COL 0xD6D6DC   // the digits' grey, top to bottom (12:43 PM mockup, face-depth.png)
#define CLOCK_BOT_COL 0x9E9EA8

static lv_obj_t *s_face, *s_clock, *s_pal;
// the clock's picture: RGB565A8, s_cw x s_ch, rewritten once a minute in s_cmem (made once, at build,
// for the widest time); s_cbuf is set while there is a picture to draw
static uint8_t *s_cbuf, *s_cmem, *s_ca;
static int s_cw, s_ch, s_cmax, s_pmax, s_lh;   // s_ch: the picture's height (the line at VCF_CLOCK_PCT); s_lh: the font's line
static char s_ctext[8];
static vc_glyph_t s_glyphs[11];
static lv_timer_t *s_clock_t;
static int s_shown_min = -1;

// where the pal sits in its frame (centre line, top), and the scale that makes it VCF_PAL_W wide
static int s_cx = -1, s_y0, s_scale = 256, s_frame_w, s_frame_h;
// a scene face (wider than a pal: a tree with Santa and a reindeer) sits higher, so its characters stand
// in front of the clock's lower half the way Monster's head does (owner, 23 Dec 10:28 AM: "the animation
// sits on top of the clock ... a depth layer you're forgetting"); a pal keeps VCF_PAL_TOP
static int s_pal_top = VCF_PAL_TOP;
static int s_dx;   // px right of VCF_PAL_CX (a face profile's dx)
static char s_placed[40];   // the face these numbers belong to

// the gradient's stops: the greys with a touch of the pal's colour (vc_clock_tint), set by vcface_bake
static uint32_t s_top = CLOCK_TOP_COL, s_bot = CLOCK_BOT_COL;

static uint16_t grey_at(int y, int y0, int y1)   // the gradient, RGB565, at ink row y of y0..y1
{
    int t = y1 > y0 ? (y - y0) * 256 / (y1 - y0) : 0;
    t = t < 0 ? 0 : t > 256 ? 256 : t;
    int r = (((s_top >> 16) & 255) * (256 - t) + ((s_bot >> 16) & 255) * t) >> 8;
    int g = (((s_top >> 8) & 255) * (256 - t) + ((s_bot >> 8) & 255) * t) >> 8;
    int b = ((s_top & 255) * (256 - t) + (s_bot & 255) * t) >> 8;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// The clock's picture, once a minute (rung 2): the hidden label pictured, its ink given the grey
// the font's digits as vc_clock_render wants them (its glyph ids 1..11 are '0'..'9', ':')
static void glyphs_load(void)
{
    const lv_font_fmt_txt_dsc_t *f = CLOCK_FONT.dsc;
    for (int i = 0; i < 11; i++) {
        const lv_font_fmt_txt_glyph_dsc_t *g = &f->glyph_dsc[i + 1];
        s_glyphs[i] = (vc_glyph_t){ .bitmap = g->bitmap_index, .adv = (uint16_t)((g->adv_w + 8) >> 4),
                                    .w = g->box_w, .h = g->box_h, .ox = g->ofs_x, .oy = g->ofs_y };
    }
}

// Once, at build: room for the widest time (h:mm or hh:mm, the widest digit everywhere), in PSRAM
static bool clock_mem(void)
{
    if (s_cmem) return true;
    int wide = 0;
    for (int i = 0; i < 10; i++) if (s_glyphs[i].adv > wide) wide = s_glyphs[i].adv;
    s_cmax = 4 * wide + s_glyphs[10].adv + 4 * CLOCK_LS + 4;
    s_lh = lv_font_get_line_height(&CLOCK_FONT);
    s_ch = s_lh * VCF_CLOCK_PCT / 100;
    // the picture at its size: RGB565A8, at most s_cmax * VCF_CLOCK_PCT % wide (memory audit 19 Dec:
    // 236 -> ~147 KB; the font is drawn straight at this size, no font-size copy)
    s_pmax = s_cmax * VCF_CLOCK_PCT / 100 + 1;
    s_cmem = heap_caps_malloc((size_t)s_pmax * s_ch * 3, MALLOC_CAP_SPIRAM);
    if (!s_cmem) {
        ESP_LOGW(TAG, "no room for the clock's picture (tried again in 5 s)");
        use_log("vface: no room for the clock's picture");
        return false;
    }
    s_ca = s_cmem;   // the digits' alpha as drawn (stride s_pmax), in the colour plane's room until packed
    return true;
}

// The clock's picture for s_ctext: the digits' alpha, then the grey gradient over their ink. False
// only if its memory was never made (tried again on the next tick).
static bool clock_bake(void)
{
    lv_obj_invalidate(s_clock);   // where it was
    s_cbuf = NULL;
    if (!*s_ctext) { s_cw = 0; lv_obj_set_size(s_clock, 1, 1); return true; }
    if (!clock_mem()) return false;
    int w = vc_clock_render_scaled(s_ctext, s_glyphs, CLOCK_FONT_BITMAP, CLOCK_LS, s_lh, CLOCK_FONT.base_line,
                                   VCF_CLOCK_PCT, s_ca, s_pmax);   // 180 px digits at VCF_CLOCK_PCT %
    if (w <= 0) return false;
    int h = s_ch;
    uint16_t *rgb = (uint16_t *)s_cmem;
    uint8_t *a = s_cmem + (size_t)w * h * 2;   // RGB565A8 at width w: the colour plane, then the alpha
    // packed to width w after the colour plane; every time is over half the widest, so w * h * 2 >=
    // s_pmax * h: what is read is never written over (test_clock_scaled_fits_in_place)
    if (w * 2 < s_pmax) return false;
    for (int y = 0; y < h; y++) memcpy(a + (size_t)y * w, s_ca + (size_t)y * s_pmax, (size_t)w);
    int y0 = h, y1 = -1;   // the ink's rows: the gradient runs over the digits, not the font's line
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (a[y * w + x]) { if (y < y0) y0 = y; y1 = y; break; }
    for (int y = 0; y < h; y++) {
        uint16_t c = grey_at(y, y0, y1);
        for (int x = 0; x < w; x++) rgb[y * w + x] = c;
    }
    s_cw = w;
    s_cbuf = s_cmem;
    lv_obj_set_size(s_clock, s_cw, s_ch);
    lv_obj_set_pos(s_clock, (466 - s_cw) / 2, VCF_CLOCK_BASE - (s_lh - CLOCK_FONT.base_line) * VCF_CLOCK_PCT / 100);
    lv_obj_invalidate(s_clock);
    return true;
}

static bool lit(uint16_t c);
// The pal's outline: for screen column x, the first screen row its frame is lit in (466: none), from
// the frame on screen now. Only rows up to y_max are looked at (the clock's foot).
static int pal_top_at(int x, int y_max)
{
    if (!s_pal || s_cx < 0 || lv_obj_has_flag(s_pal, LV_OBJ_FLAG_HIDDEN)) return 466;
    const void *src = lv_image_get_src(s_pal);
    if (!src || lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE) return 466;
    const lv_image_dsc_t *d = src;
    if (d->header.cf != LV_COLOR_FORMAT_RGB565 || !d->data) return 466;
    int w = d->header.w, h = d->header.h, st = d->header.stride ? d->header.stride / 2 : w;
    int sx = s_cx + (x - VCF_PAL_CX - s_dx) * 256 / s_scale;
    if (sx < 0 || sx >= w) return 466;
    int sy_end = s_y0 + (y_max - s_pal_top) * 256 / s_scale + 1;
    if (sy_end > h) sy_end = h;
    const uint16_t *px = (const uint16_t *)d->data;
    for (int sy = s_y0 > 8 ? s_y0 - 8 : 0; sy < sy_end; sy++)
        if (lit(px[(size_t)sy * st + sx])) return s_pal_top + (sy - s_y0) * s_scale / 256;
    return 466;
}

// The clock onto the screen's own strip, above the pal's outline only
static void clock_draw_cb(lv_event_t *e)
{
    lv_obj_t *box = lv_event_get_current_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!s_cbuf) return;
    lv_area_t c;
    if (!lv_area_intersect(&c, &box->coords, &layer->_clip_area)) return;
    if (!(layer->color_format == LV_COLOR_FORMAT_RGB565 && layer->draw_buf && layer->opa >= LV_OPA_MAX)) {
        // any other layer (a see-through or moving parent's): the picture as it is, no outline
        static lv_image_dsc_t d;
        d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = (uint32_t)s_cw,
                                          .h = (uint32_t)s_ch, .stride = (uint32_t)s_cw * 2 },
                              .data_size = (uint32_t)(s_cw * s_ch * 3), .data = s_cbuf };
        lv_draw_image_dsc_t id;
        lv_draw_image_dsc_init(&id);
        id.src = &d;
        lv_draw_image(layer, &id, &box->coords);
        return;
    }
    if (!ui_layer_drain(layer, "voice face")) return;   // what was asked for before (the pal) is drawn first
    if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
    uint32_t stride = layer->draw_buf->header.stride;
    const uint16_t *rgb = (const uint16_t *)s_cbuf;
    const uint8_t *al = s_cbuf + (size_t)s_cw * s_ch * 2;
    for (int32_t x = c.x1; x <= c.x2; x++) {
        int top = pal_top_at(x, c.y2);
        int y2 = c.y2 < top - 1 ? c.y2 : top - 1;
        for (int32_t y = c.y1; y <= y2; y++) {
            int i = (y - box->coords.y1) * s_cw + (x - box->coords.x1);
            int t = al[i];
            if (!t) continue;
            uint16_t *dp = (uint16_t *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride) + (x - layer->buf_area.x1);
            uint16_t s = rgb[i], dd = *dp;
            if (t >= 255) { *dp = s; continue; }
            int r = (((s >> 11) & 31) * t + ((dd >> 11) & 31) * (255 - t)) / 255;
            int g = (((s >> 5) & 63) * t + ((dd >> 5) & 63) * (255 - t)) / 255;
            int b = ((s & 31) * t + (dd & 31) * (255 - t)) / 255;
            *dp = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

static void clock_cb(lv_timer_t *t)
{
    if (!wallclock_valid()) {   // no time yet: nothing rather than a wrong clock
        if (*s_ctext) { s_ctext[0] = 0; clock_bake(); }
        lv_timer_set_period(t, 5000);
        return;
    }
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    int m = tm.tm_hour * 60 + tm.tm_min;
    if (m != s_shown_min || !s_cbuf) {   // (no picture: always tried again)
        hw_clock_text(tm.tm_hour, tm.tm_min, s_ctext, sizeof(s_ctext));
        if (!clock_bake()) { lv_timer_set_period(t, 5000); return; }
        s_shown_min = m;
    }
    lv_timer_set_period(t, (uint32_t)(60 - tm.tm_sec) * 1000 + 50);   // the next minute's turn, no sooner
}

static void pal_apply(void)
{
    if (!s_pal || s_cx < 0) return;
    // pivot on the pal's top middle, so it lands there whatever its size (256: its own frames, no scaling)
    lv_image_set_pivot(s_pal, s_cx, s_y0);
    lv_obj_set_pos(s_pal, VCF_PAL_CX + s_dx - s_cx, s_pal_top - s_y0);
    lv_image_set_scale(s_pal, s_scale);
}

// The tap on the pal (owner, 19 Dec 3:33 PM: on the UI v2 face the pal no longer reacted to taps): the
// home pal is hidden under the face, so its bounce (avatar_tap) went to nothing. The face's own pal does
// the same squash and stretch, around its feet, at its own scale.
static void bounce_cb(void *o, int32_t v)
{
    static const int16_t sx[] = { 256, 300, 230, 270, 248, 256 }, sy[] = { 256, 210, 290, 245, 262, 256 };
    int i = v / 200, f = v % 200;
    if (i >= 5) { i = 4; f = 200; }
    lv_image_set_scale_x(o, (sx[i] + (sx[i + 1] - sx[i]) * f / 200) * s_scale / 256);
    lv_image_set_scale_y(o, (sy[i] + (sy[i + 1] - sy[i]) * f / 200) * s_scale / 256);
}
static void bounce_done(lv_anim_t *a) { (void)a; pal_apply(); }   // back to its pivot and scale

bool vcface_bounce(void)
{
    if (!s_face || !s_pal || lv_obj_has_flag(s_face, LV_OBJ_FLAG_HIDDEN) || s_cx < 0) return false;
    lv_image_set_pivot(s_pal, s_cx, s_frame_h ? s_frame_h * 9 / 10 : s_y0);   // squash onto its feet
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_pal);
    lv_anim_set_exec_cb(&a, bounce_cb);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 420);
    lv_anim_set_completed_cb(&a, bounce_done);
    lv_anim_start(&a);
    return true;
}

static void build(void)
{
    if (s_face) return;
    lv_obj_t *spr = avatar_sprite_obj();
    lv_obj_t *scr = spr ? lv_obj_get_parent(spr) : lv_screen_active();
    s_face = lv_obj_create(scr);
    lv_obj_remove_style_all(s_face);
    lv_obj_set_size(s_face, 466, 466);
    lv_obj_set_pos(s_face, 0, 0);
    lv_obj_set_style_bg_color(s_face, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_face, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_face, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_HIDDEN);
    if (spr) lv_obj_move_to_index(s_face, lv_obj_get_index(spr) + 1);   // over the pal, under everything else

    // the pal first, then the clock over it, drawn only above the pal's outline (clock_draw_cb): the
    // pal's head covers the digits' feet (owner, 19 Dec 12:43 PM: "place the clock behind the PAL")
    s_pal = lv_image_create(s_face);
    lv_obj_remove_flag(s_pal, LV_OBJ_FLAG_CLICKABLE);

    // the clock: the font's whole line, baseline at VCF_CLOCK_BASE, its picture's memory made now
    glyphs_load();
    clock_mem();
    s_clock = lv_obj_create(s_face);
    lv_obj_remove_style_all(s_clock);
    lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_clock, clock_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_set_size(s_clock, 1, 1);
    lv_obj_set_pos(s_clock, 233, VCF_CLOCK_BASE - (lv_font_get_line_height(&CLOCK_FONT) - CLOCK_FONT.base_line));

    s_clock_t = lv_timer_create(clock_cb, 1000, NULL);
    lv_timer_pause(s_clock_t);
    pal_apply();
    ESP_LOGI(TAG, "home face built");
}

static void show(bool on)
{
    if (!s_face || on != lv_obj_has_flag(s_face, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) {
        lv_obj_remove_flag(s_face, LV_OBJ_FLAG_HIDDEN);
        sprites_set_mirror(s_pal);   // (once: the same slot comes back) the player's frames, here too
        s_shown_min = -1;
        lv_timer_resume(s_clock_t);
        lv_timer_ready(s_clock_t);
        avatar_vcface(true);   // the full-size pal under the face: hidden (its frames redraw nothing), still playing
        ESP_LOGI(TAG, "home face on");
    } else {
        lv_obj_add_flag(s_face, LV_OBJ_FLAG_HIDDEN);
        lv_timer_pause(s_clock_t);
        avatar_vcface(false);
        ESP_LOGI(TAG, "home face off");
    }
}

// What covers home right now (NULL: home itself is on screen), for the log of each return to home
static const char *cover_now(bool recording)
{
    if (recording) return "record";
    if (camplay_busy() || cam_alert_showing()) return "camera";
    if (nav_music_open()) return "music";
    if (nav_chat_open()) return "chat";
    if (nav_panel_open()) return "app";
    if (nav_tray_open()) return "drawer";
    if (!nav_on_home()) return "other";
    return NULL;
}

static void clock_check(bool visible, const char *why)
{
    char shown[8];
    strlcpy(shown, s_cbuf ? s_ctext : "-", sizeof(shown));
    bool hidden = lv_obj_has_flag(s_clock, LV_OBJ_FLAG_HIDDEN), paused = lv_timer_get_paused(s_clock_t);
    bool missing = wallclock_valid() && (!s_cbuf || hidden || paused);
    if (why) use_log("vface: home after %s: clock %s%s", why, missing ? "blank, " : "", shown);
    if (!missing || !visible) return;
    // self-heal (owner photos, 19 Dec 2:22 and 2:27 PM: no clock after Messages, then the camera player)
    static int64_t logged;
    int64_t t = esp_timer_get_time() / 1000;
    if (why || t - logged > 60000) {   // (a picture that can't be made yet: one line a minute, tried each second)
        use_log("vface: clock healed (%s%s%s)", s_cbuf ? "" : "no picture ", hidden ? "hidden " : "", paused ? "timer paused" : "");
        logged = t;
    }
    lv_obj_remove_flag(s_clock, LV_OBJ_FLAG_HIDDEN);
    lv_timer_resume(s_clock_t);
    s_shown_min = -1;
    lv_timer_ready(s_clock_t);
}

void vcface_tick(int64_t now, bool on, bool recording)
{
    if (on) build();
    show(on && s_face);
    if (!on || !s_face) return;
    // once a second at most: when home shows again, log the route and make sure the clock is there
    static int64_t next;
    static const char *was;
    if (now < next) return;
    next = now + 1000;
    const char *c = cover_now(recording);
    if (!c) clock_check(true, was);
    was = c;
}

// Classic (memory audit, 19 Dec: UI v2 held ~540 KB after going back): the face, its clock picture and
// timer go; vcface_tick builds them again when UI v2 comes back, and the next pal still bake places the pal.
void vcface_release(void)
{
    if (!s_face) return;
    show(false);
    sprites_clear_mirror(s_pal);
    lv_timer_delete(s_clock_t);
    lv_obj_delete(s_face);
    s_face = s_pal = s_clock = NULL;
    s_clock_t = NULL;
    heap_caps_free(s_cmem);
    s_cmem = s_cbuf = s_ca = NULL;
    s_shown_min = -1;
    s_cx = -1;
    s_placed[0] = 0;
    ESP_LOGI(TAG, "home face released");
}

static bool lit(uint16_t c) { return (c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3; }

void vcface_bake(const uint16_t *px, int w, int h)
{
    // the pal's box in its frame (every other pixel is enough)
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    uint32_t sr = 0, sg = 0, sb = 0, n = 0;   // and its mean colour, for the clock's tint
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2)
            if (lit(px[(size_t)y * w + x])) {
                uint16_t c = px[(size_t)y * w + x];
                sr += (c >> 11) << 3; sg += ((c >> 5) & 63) << 2; sb += (c & 31) << 3; n++;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (x1 < 0) return;
    if (s_cx < 0) {   // not placed from its rows (an unpacked set): from this still, automatic
        int box[4] = { x0, y0, x1, y1 };
        vcface_place("", w, h, box, NULL);
    }
    // the clock picks up the pal's colour (3:12 PM), from its next picture on: made again now
    uint32_t pal = ((sr / n) << 16) | ((sg / n) << 8) | (sb / n);
    s_top = vc_clock_tint(CLOCK_TOP_COL, pal);
    s_bot = vc_clock_tint(CLOCK_BOT_COL, pal);
    s_shown_min = -1;
    if (s_clock_t) lv_timer_ready(s_clock_t);
    ESP_LOGI(TAG, "home face: clock tint %06lx -> %06lx / %06lx", (unsigned long)pal, (unsigned long)s_top, (unsigned long)s_bot);
}

const char *vcface_placed(void) { return s_placed; }
void vcface_forget(void) { s_placed[0] = 0; }   // placed again at the next bake (a new profile)

// The face's place, from its art's box in its frame and its profile line (NULL: automatic): the picture and the
// clock's cut-out (pal_top_at) both from these numbers, set again at every switch (23 Dec 5:56 PM: a face drew in
// Reindeer's place when its still couldn't be read)
void vcface_place(const char *face, int w, int h, const int box[4], const char *profile)
{
    int pw = box[2] - box[0] + 1, ph = box[3] - box[1] + 1;
    vc_place_t p = vc_place(pw, ph, profile, VCF_PAL_W, VCF_PAL_TOP, VCF_SCENE_W, VCF_SCENE_BOTTOM);
    s_frame_w = w;
    s_frame_h = h;
    s_cx = (box[0] + box[2]) / 2;
    s_y0 = box[1];
    s_scale = p.scale;
    s_pal_top = p.top;
    s_dx = p.dx;
    strlcpy(s_placed, face ? face : "", sizeof(s_placed));
    pal_apply();
    if (s_clock) lv_obj_invalidate(s_clock);
    use_log("face %s: art %dx%d in its %dx%d frame, shown at %d%% from y %d%s%s", s_placed, pw, ph, w, h, s_scale * 100 / 256,
            s_pal_top, profile && *profile ? ", profile:" : " (automatic)", profile && *profile ? profile : "");
}
