// Voice chat (beta), v2: the home face. See voicechat_face.h.
//
// Speed: the pal on the face is the home player's own frames shown through a mirror image
// (sprites_set_mirror), scaled down: no second decoder, and only its box redraws. The home pal's
// full-size picture is hidden under the face, so its frames invalidate nothing. The clock changes
// once a minute (its own timer, aimed at the minute).
//
// The clock behind the pal (19 Dec): its
// grey gradient digits are written once a minute straight from the font's digits into one buffer made
// at build (vc_clock_render: no snapshot, nothing allocated after build, so nothing to fail). It
// draws after the pal, straight onto the strip, but only above the pal's outline: per
// column, the pal's first lit pixel from the top in the frame on screen. The pal's frame is an opaque
// square, so this is how its head covers the digits' feet with no alpha in the frame. Only the rows
// where the two meet do any work on a pal frame (~40 px of the clock's height).
#include "voicechat_face.h"
#include "esp_attr.h"
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "voicechat_logic.h"
#include "avatar.h"
#include "sprites.h"
#include "wallclock.h"
#include "rest_logic.h"
#include "rest_fade.h"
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
#define CLOCK_TOP_COL 0xD6D6DC   // the digits' grey, top to bottom (mockup, face-depth.png)
#define CLOCK_BOT_COL 0x9E9EA8

static lv_obj_t *s_face, *s_clock, *s_pal;
// the clock's picture: its alpha only, s_cw x s_ch, and one grey a row (31 Dec: a colour plane held the same grey all along
// each row, 101 KB), rewritten once a minute in s_cmem (made once, at build, for the widest time); s_cbuf is set while
// there is a picture to draw
static uint8_t *s_cbuf, *s_cmem;
static uint16_t *s_grey;       // s_ch of them, after the alpha
static lv_image_dsc_t s_cpic;  // the alpha for LVGL, which reads it after the draw callback: only clock_bake writes it
#define CLOCK_Y (VCF_CLOCK_BASE - (s_lh - CLOCK_FONT.base_line) * VCF_CLOCK_PCT / 100)   // its picture's top on home
static int s_ink0, s_ink1, s_cgen;   // the ink's rows in it; counts its makings
static int s_cw, s_ch, s_cmax, s_pmax, s_lh;   // s_ch: the picture's height (the line at VCF_CLOCK_PCT); s_lh: the font's line
static char s_ctext[8];
static vc_glyph_t s_glyphs[11];
static lv_timer_t *s_clock_t;
static int s_shown_min = -1;

// where the pal sits in its frame (centre line, top), and the scale that makes it VCF_PAL_W wide
static int s_cx = -1, s_y0, s_scale = 256, s_frame_w, s_frame_h;
// a scene face (wider than a pal: a tree with Santa and a reindeer) sits higher, so its characters stand
// in front of the clock's lower half the way Monster's head does (23 Dec);
// a pal keeps VCF_PAL_TOP
static int s_pal_top = VCF_PAL_TOP;
static int s_dx;   // px right of VCF_PAL_CX (a face profile's dx)
static char s_placed[40];   // the face these numbers belong to
// a drawing on home (29 Dec): it fills the glass and the clock stands on top, white, with a soft shadow round its digits
static bool s_over;
static EXT_RAM_BSS_ATTR uint8_t s_shade[HP_SHADE_W * HP_SHADE_H], s_shade_tmp[HP_SHADE_W * HP_SHADE_H];
static int s_shade_gen = -1;   // the clock's making it's from (s_cgen)
#define OVER_COL 0xFFFFFF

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
    // the picture at its size, at most s_cmax * VCF_CLOCK_PCT % wide (the font is drawn straight at this size, no
    // font-size copy), then its rows' greys
    s_pmax = s_cmax * VCF_CLOCK_PCT / 100 + 1;
    const size_t plane = ((size_t)s_pmax * s_ch + 1) & ~(size_t)1;
    s_cmem = heap_caps_malloc(plane + (size_t)s_ch * sizeof(*s_grey), MALLOC_CAP_SPIRAM);
    if (!s_cmem) {
        ESP_LOGW(TAG, "no room for the clock's picture (tried again in 5 s)");
        use_log("vface: no room for the clock's picture");
        return false;
    }
    s_grey = (uint16_t *)(void *)(s_cmem + plane);
    return true;
}

static void rest_place(void);
static void clock_box(void)   // where it's drawn: its own picture, or over a drawing home's top, with the shadow
{
    if (s_over) { lv_obj_set_size(s_clock, 466, HP_SHADE_H * 4); lv_obj_set_pos(s_clock, 0, 0); return; }
    lv_obj_set_size(s_clock, s_cw, s_ch);
    lv_obj_set_pos(s_clock, (466 - s_cw) / 2, CLOCK_Y);
}
// The clock's picture for s_ctext: the digits' alpha, then each row's grey, the gradient over their ink. False
// only if its memory was never made (tried again on the next tick).
static bool clock_bake(void)
{
    lv_obj_invalidate(s_clock);   // where it was
    s_cbuf = NULL;
    if (!*s_ctext) { s_cw = 0; lv_obj_set_size(s_clock, 1, 1); return true; }
    if (!clock_mem()) return false;
    int w = vc_clock_render_scaled(s_ctext, s_glyphs, CLOCK_FONT_BITMAP, CLOCK_LS, s_lh, CLOCK_FONT.base_line,
                                   VCF_CLOCK_PCT, s_cmem, s_pmax);   // 180 px digits at VCF_CLOCK_PCT %
    if (w <= 0) return false;
    int h = s_ch;
    uint8_t *a = s_cmem;   // drawn at stride s_pmax, packed to width w where it is: a row only ever moves towards the start
    for (int y = 1; y < h; y++) memmove(a + (size_t)y * w, a + (size_t)y * s_pmax, (size_t)w);
    int y0 = h, y1 = -1;   // the ink's rows: the gradient runs over the digits, not the font's line
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (a[y * w + x]) { if (y < y0) y0 = y; y1 = y; break; }
    for (int y = 0; y < h; y++) s_grey[y] = grey_at(y, y0, y1);
    s_cw = w;
    s_cpic = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = (uint32_t)w,
                                           .h = (uint32_t)h, .stride = (uint32_t)w },
                               .data_size = (uint32_t)(w * h), .data = a };
    s_ink0 = y0;
    s_ink1 = y1;
    s_cgen++;
    s_cbuf = s_cmem;
    clock_box();
    lv_obj_invalidate(s_clock);
    rest_place();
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

// The picture as it is: once for each grey, clipped to its rows (some 20 in all, a few in a strip). The grey is widened as
// LVGL widens an RGB565 picture's, so an ARGB layer gets the very same pixels
static void clock_plain(lv_layer_t *layer, const lv_area_t *at)
{
    lv_draw_image_dsc_t id;
    lv_draw_image_dsc_init(&id);
    id.src = &s_cpic;
    const lv_area_t clip = layer->_clip_area;
    for (int y = 0, end; y < s_ch; y = end) {
        const uint16_t c = s_grey[y];
        for (end = y + 1; end < s_ch && s_grey[end] == c;) end++;
        const lv_area_t rows = { at->x1, at->y1 + y, at->x2, at->y1 + end - 1 };
        if (!lv_area_intersect(&layer->_clip_area, &clip, &rows)) continue;
        id.recolor = lv_color_make((uint8_t)((c >> 11) * 2106 >> 8), (uint8_t)((c >> 5 & 63) * 1037 >> 8), (uint8_t)((c & 31) * 2106 >> 8));
        lv_draw_image(layer, &id, at);
    }
    layer->_clip_area = clip;
}

// The rest screen's clock (rest_logic.h): home's own picture, whole (no face in front of it), on the rest cover. Nothing
// is made for it; it's drawn again only when the minute changes, and a pixel or three off its place each time (burn-in)
static lv_obj_t *s_rest_clock;
static int s_rest_n;           // its minutes since it came (0: exactly home's place)
static bool s_rest_drawn;
static void rest_draw_cb(lv_event_t *e)
{
    if (!s_cbuf || s_shown_min < 0) return;   // the minute isn't made yet: nothing rather than an old time
    clock_plain(lv_event_get_layer(e), &((lv_obj_t *)lv_event_get_current_target(e))->coords);
    s_rest_drawn = true;
}
static void rest_place(void)   // the picture was made again
{
    if (!s_rest_clock) return;
    int dx, dy;
    if (s_rest_drawn) s_rest_n++;   // (its first one, seen: home's place exactly)
    rest_shift(s_rest_n, &dx, &dy);
    lv_obj_set_size(s_rest_clock, s_cw, s_ch);
    lv_obj_set_pos(s_rest_clock, (466 - s_cw) / 2 + dx, CLOCK_Y + dy);
    lv_obj_invalidate(s_rest_clock);
}
lv_obj_t *vcface_obj(void) { return s_face; }
void vcface_rest(lv_obj_t *cover)
{
    if (s_rest_clock) { lv_obj_delete(s_rest_clock); s_rest_clock = NULL; }
    if (s_clock_t && !lv_obj_has_flag(s_face, LV_OBJ_FLAG_HIDDEN)) lv_timer_ready(s_clock_t);   // the time as it is now (it stood still while off)
    if (!cover || !s_face) return;
    s_rest_drawn = false;
    s_rest_n = 0;
    s_rest_clock = lv_obj_create(cover);
    lv_obj_remove_style_all(s_rest_clock);
    lv_obj_remove_flag(s_rest_clock, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_rest_clock, rest_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    rest_place();
}
bool vcface_rest_drawn(void) { return s_rest_drawn; }
bool vcface_clock_ready(void) { return s_face && s_cbuf && wallclock_valid() && !lv_obj_has_flag(s_face, LV_OBJ_FLAG_HIDDEN); }

// The way to the rest screen (rest_fade.h, 31 Dec): the face goes to black by itself, multiplied as its frame is copied onto the
// strip. A new level counts from the face's next frame, which draws its whole box anyway (sprites.c sets the picture), so no part
// of it is ever drawn at another level than the rest; a face that stands still gets a step of its own
static int s_dim, s_dim_to;            // drawn now, asked for
static int64_t s_dim_at, s_frame_at;   // ms: that level's start, the face's last frame
void vcface_dim(int black)
{
    s_dim_to = black;
    if (!s_pal || black == s_dim) return;
    const int64_t now = esp_timer_get_time() / 1000;
    if (black && (now - s_frame_at < 150 || now - s_dim_at < REST_FADE_STEP_MS)) return;
    s_dim = black;
    s_dim_at = now;
    lv_obj_invalidate(s_pal);
}
void vcface_frame_in(void)
{
    s_frame_at = esp_timer_get_time() / 1000;
    s_dim = s_dim_to;
}
static void dim_draw_cb(lv_event_t *e)   // before the picture's own drawing, and after it
{
    if (!s_dim) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    if (layer->color_format != LV_COLOR_FORMAT_RGB565 || !layer->draw_buf) return;
    const lv_image_dsc_t *d = vcface_frame();
    const bool copy = d && layer->opa >= LV_OPA_MAX && lv_image_get_scale_x(s_pal) == LV_SCALE_NONE && lv_image_get_scale_y(s_pal) == LV_SCALE_NONE &&
                      lv_obj_get_width(s_pal) == d->header.w && lv_obj_get_height(s_pal) == d->header.h;
    if (copy != (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN)) return;   // a scaled one is drawn by LVGL, and darkened on the strip after
    lv_area_t c;
    const bool any = lv_area_intersect(&c, &layer->_clip_area, &layer->buf_area) && (!copy || lv_area_intersect(&c, &c, &s_pal->coords));
    if (any && !ui_layer_drain(layer, "sleep fade")) return;
    const int st = (int)layer->draw_buf->header.stride / 2, ss = copy ? (int)(d->header.stride ? d->header.stride / 2 : d->header.w) : 0;
    for (int y = c.y1; any && y <= c.y2; y++) {
        uint16_t *p = (uint16_t *)layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * st + (c.x1 - layer->buf_area.x1);
        const uint16_t *s = copy ? (const uint16_t *)d->data + (size_t)(y - s_pal->coords.y1) * ss + (c.x1 - s_pal->coords.x1) : p;
        rest_fade_copy(p, s, c.x2 - c.x1 + 1, s_dim);
    }
    if (copy) lv_event_stop_processing(e);   // drawn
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
        lv_area_t at = box->coords;
        if (s_over) { lv_area_set_pos(&at, at.x1 + (466 - s_cw) / 2, at.y1 + CLOCK_Y); lv_area_set_width(&at, s_cw); lv_area_set_height(&at, s_ch); }
        clock_plain(layer, &at);
        return;
    }
    if (!ui_layer_drain(layer, "voice face")) return;   // what was asked for before (the pal) is drawn first
    if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
    if (s_over) {   // (a slide moves the box: home's own rows are counted from it)
        vcf_look_t l = { .clock_top = OVER_COL, .clock_bot = OVER_COL, .over = true };
        hp_clock_t k;
        vcface_clock(&k, &l);
        int ox = box->coords.x1, oy = box->coords.y1;
        hp_over((uint16_t *)layer->draw_buf->data, (int)layer->draw_buf->header.stride / 2, layer->buf_area.x1 - ox, layer->buf_area.y1 - oy,
                (hp_rect_t){ c.x1 - ox, c.y1 - oy, c.x2 - ox, c.y2 - oy }, &k);
        return;
    }
    uint32_t stride = layer->draw_buf->header.stride;
    const uint8_t *al = s_cbuf;
    for (int32_t x = c.x1; x <= c.x2; x++) {
        int top = pal_top_at(x, c.y2);
        int y2 = c.y2 < top - 1 ? c.y2 : top - 1;
        for (int32_t y = c.y1; y <= y2; y++) {
            int i = (y - box->coords.y1) * s_cw + (x - box->coords.x1);
            int t = al[i];
            if (!t) continue;
            uint16_t *dp = (uint16_t *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride) + (x - layer->buf_area.x1);
            uint16_t s = s_grey[y - box->coords.y1], dd = *dp;
            if (t >= 255) { *dp = s; continue; }
            int r = (((s >> 11) & 31) * t + ((dd >> 11) & 31) * (255 - t)) / 255;
            int g = (((s >> 5) & 63) * t + ((dd >> 5) & 63) * (255 - t)) / 255;
            int b = ((s & 31) * t + (dd & 31) * (255 - t)) / 255;
            *dp = (uint16_t)((r << 11) | (g << 5) | b);
        }
        for (int32_t y = y2 < c.y1 ? c.y1 : y2 + 1; s_dim && y <= c.y2; y++) {   // on the way to rest: what the face hides comes through
            const int i = (y - box->coords.y1) * s_cw + (x - box->coords.x1);
            uint16_t *dp = (uint16_t *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride) + (x - layer->buf_area.x1);
            if (al[i]) *dp = rest_fade_through(*dp, s_grey[y - box->coords.y1], al[i], s_dim);
        }
    }
}

static void clock_cb(lv_timer_t *t)
{
    if (avatar_rest_stage() == 3) { s_shown_min = -1; lv_timer_set_period(t, 60000); return; }   // the panel is off: made as it comes back (vcface_rest)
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
        vc_clock_text(tm.tm_hour, tm.tm_min, s_ctext, sizeof(s_ctext));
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

// The tap on the pal (19 Dec: on the UI v2 face the pal no longer reacted to taps): the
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
    if (s_over) return true;   // (a drawing stays as it is)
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
    // pal's head covers the digits' feet (19 Dec)
    s_pal = lv_image_create(s_face);
    lv_obj_remove_flag(s_pal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_pal, dim_draw_cb, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), NULL);
    lv_obj_add_event_cb(s_pal, dim_draw_cb, LV_EVENT_DRAW_POST, NULL);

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

static void show(void)
{
    if (!lv_obj_has_flag(s_face, LV_OBJ_FLAG_HIDDEN)) return;
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_HIDDEN);
    sprites_set_mirror(s_pal);   // (once: the same slot comes back) the player's frames, here too
    s_shown_min = -1;
    lv_timer_resume(s_clock_t);
    lv_timer_ready(s_clock_t);
    avatar_vcface(true);   // the full-size pal under the face: hidden (its frames redraw nothing), still playing
    ESP_LOGI(TAG, "home face on");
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
    // self-heal (owner photos, 19 Dec: no clock after Messages, then the camera player)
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

void vcface_tick(int64_t now, bool recording)
{
    build();
    if (!s_face) return;
    show();
    // once a second at most: when home shows again, log the route and make sure the clock is there
    static int64_t next;
    static const char *was;
    if (now < next) return;
    next = now + 1000;
    const char *c = cover_now(recording);
    if (!c) clock_check(true, was);
    was = c;
}

static bool lit(uint16_t c) { return (c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3; }

// the art's box in a still (every other pixel is enough) and its mean colour, for the clock's tint
static bool still_look(const uint16_t *px, int w, int h, int box[4], uint32_t *pal)
{
    int x0 = w, x1 = -1, y0 = h, y1 = -1;
    uint32_t sr = 0, sg = 0, sb = 0, n = 0;
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2) {
            uint16_t c = px[(size_t)y * w + x];
            if (!lit(c)) continue;
            sr += (c >> 11) << 3; sg += ((c >> 5) & 63) << 2; sb += (c & 31) << 3; n++;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    if (x1 < 0) return false;
    box[0] = x0; box[1] = y0; box[2] = x1; box[3] = y1;
    *pal = ((sr / n) << 16) | ((sg / n) << 8) | (sb / n);
    return true;
}
static void tint_set(uint32_t top, uint32_t bot, bool later)
{
    if (top == s_top && bot == s_bot && s_cbuf) return;   // the picker gave it already: the same picture
    s_top = top;
    s_bot = bot;
    s_shown_min = -1;
    if (s_clock_t && !later) lv_timer_ready(s_clock_t);
}
void vcface_clock_now(void) { if (s_clock_t && s_shown_min < 0) clock_cb(s_clock_t); }
static vc_place_t place_of(int w, int h, const int box[4], const char *profile)
{
    (void)w; (void)h;
    return vc_place(box[2] - box[0] + 1, box[3] - box[1] + 1, profile, VCF_PAL_W, VCF_PAL_TOP, VCF_SCENE_W, VCF_SCENE_BOTTOM);
}

void vcface_bake(const uint16_t *px, int w, int h)
{
    int box[4];
    uint32_t pal;
    if (!still_look(px, w, h, box, &pal)) return;
    if (s_cx < 0) vcface_place("", w, h, box, NULL);   // not placed from its rows (an unpacked set): from this still, automatic
    // the clock picks up the pal's colour, from its next picture on: made again now
    tint_set(vc_clock_tint(CLOCK_TOP_COL, pal), vc_clock_tint(CLOCK_BOT_COL, pal), false);
    ESP_LOGI(TAG, "home face: clock tint %06lx -> %06lx / %06lx", (unsigned long)pal, (unsigned long)s_top, (unsigned long)s_bot);
}

bool vcface_look(vcf_look_t *l, const char *face, int w, int h, const int box[4], const char *profile, uint32_t pal)
{
    vc_place_t p = place_of(w, h, box, profile);
    *l = (vcf_look_t){ .w = w, .h = h, .cx = (box[0] + box[2]) / 2, .y0 = box[1], .scale = p.scale, .top = p.top, .dx = p.dx,
                       .clock_top = vc_clock_tint(CLOCK_TOP_COL, pal), .clock_bot = vc_clock_tint(CLOCK_BOT_COL, pal) };
    strlcpy(l->face, face, sizeof(l->face));
    return true;
}
bool vcface_look_now(vcf_look_t *l)
{
    if (!s_face || s_cx < 0 || !s_placed[0]) return false;
    *l = (vcf_look_t){ .w = s_frame_w, .h = s_frame_h, .cx = s_cx, .y0 = s_y0, .scale = s_scale, .top = s_pal_top, .dx = s_dx,
                       .clock_top = s_top, .clock_bot = s_bot, .over = s_over };
    strlcpy(l->face, s_placed, sizeof(l->face));
    return true;
}
static void over_set(bool on)
{
    if (on == s_over) return;
    if (s_clock) lv_obj_invalidate(s_clock);
    s_over = on;
    if (s_clock && s_cbuf) { clock_box(); lv_obj_invalidate(s_clock); }
}
void vcface_drawing_look(vcf_look_t *l, const char *name)
{
    *l = (vcf_look_t){ .w = 464, .h = 464, .cx = 232, .y0 = 0, .scale = 256, .top = 1, .dx = 0,
                       .clock_top = OVER_COL, .clock_bot = OVER_COL, .over = true };
    strlcpy(l->face, name, sizeof(l->face));
}
static void look_set(const vcf_look_t *l, bool later)
{
    over_set(l->over);
    s_frame_w = l->w; s_frame_h = l->h;
    s_cx = l->cx; s_y0 = l->y0; s_scale = l->scale; s_pal_top = l->top; s_dx = l->dx;
    strlcpy(s_placed, l->face, sizeof(s_placed));
    pal_apply();
    tint_set(l->clock_top, l->clock_bot, later);
}
void vcface_set_look(const vcf_look_t *l) { look_set(l, false); }
void vcface_set_look_later(const vcf_look_t *l) { look_set(l, true); }
void vcface_clock(hp_clock_t *c, const vcf_look_t *l)
{
    *c = (hp_clock_t){ .a = s_cbuf, .w = s_cw, .h = s_ch, .x = (466 - s_cw) / 2,
                       .y = CLOCK_Y, .y0 = s_ink0, .y1 = s_ink1, .top = l->clock_top, .bot = l->clock_bot };
    if (!l->over || !c->a) return;
    if (s_shade_gen != s_cgen) { hp_shade_make(c, s_shade, s_shade_tmp); s_shade_gen = s_cgen; }   // once a minute
    c->shade = s_shade;
}
int vcface_clock_gen(void) { return s_cgen; }
const lv_image_dsc_t *vcface_frame(void)
{
    const void *src = s_pal ? lv_image_get_src(s_pal) : NULL;
    if (!src || lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE) return NULL;
    const lv_image_dsc_t *d = src;
    return d->header.cf == LV_COLOR_FORMAT_RGB565 && d->data ? d : NULL;
}
void vcface_blank(bool on)
{
    if (!s_pal || on == lv_obj_has_flag(s_pal, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_add_flag(s_pal, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_pal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(s_face);
}

const char *vcface_placed(void) { return s_placed; }
void vcface_forget(void) { s_placed[0] = 0; }   // placed again at the next bake (a new profile)

// The face's place, from its art's box in its frame and its profile line (NULL: automatic): the picture and the
// clock's cut-out (pal_top_at) both from these numbers, set again at every switch (23 Dec: a face drew in
// Reindeer's place when its still couldn't be read)
void vcface_place(const char *face, int w, int h, const int box[4], const char *profile)
{
    int pw = box[2] - box[0] + 1, ph = box[3] - box[1] + 1;
    vc_place_t p = place_of(w, h, box, profile);
    over_set(false);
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
