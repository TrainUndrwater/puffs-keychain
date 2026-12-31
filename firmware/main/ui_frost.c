// Clear glass: buttons and the talking bar (ui_frost.h)
#include "ui_frost.h"
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "ui_frost_logic.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sprites.h"
#include "src/core/lv_obj_private.h"
#include "src/draw/lv_draw_private.h"   // the glass reads the strip under it
#include "src/misc/lv_area_private.h"
#include "src/display/lv_display_private.h"   // a face frame puts the bar's glass refresh off (inv_areas)
#include <string.h>

static const char *TAG = "frost";

// RGB(120,120,130) at 40%, rim 16% and 38% along the top (27 Dec)
const ui_frost_look_t ui_frost_clear = { .tint = 0x787882, .tint_a = 102, .blur = 14, .rim_opa = 41, .rim_top_opa = 97 };

// the shared area: one bar and three buttons at their biggest, PSRAM, made at the first glass draw (27 Dec: ~64 KB;
// it was one 3 x 62 x 62 blur area, ~23 KB, the size Messages' mic had alone)
#define UI_FROST_AREA (UF_BYTES(UI_FROST_MAX_W, UI_FROST_MAX_H) + 3 * UF_BYTES(UI_FROST_MAX_H, UI_FROST_MAX_H))
#define UI_FROST_SLOTS 6   // shapes beyond the area's room are a flat tint (no memory)
#define UI_FROST_SETTLE_MS 70   // changed after its blur and not drawn since: drawn once more (a face frame comes in 66)
// a blur at most this often per shape: a face at 15 fps gets every frame's; Messages scrolling behind the bar at 30-60 fps
// shows the last one between (it's blurred: a frame behind doesn't show), and the settle redraw catches up at the end
#define UI_FROST_BLUR_MS 60
// Over a playing face (27 Dec: the glass took draw 25 -> 35 ms, transfer 24 -> 33, TE always too slow, the card read
// starved): a blur at most every 4th face frame, the last one between (it's blurred: the lag doesn't show), and the
// buttons' inside a row copy of their full-size glass (pic). No settle redraw while frames keep coming: it drew both
// whole circles between face frames. Set UI_FROST_FACE_TINT_ONLY 1 for a plain tint while a face plays (no blur at all).
#define UI_FROST_FACE_BLUR_MS 250
#define UI_FROST_FACE_SETTLE_MS 400
#define UI_FROST_FACE_TINT_ONLY 0
// the buttons' full-size glass, at the shared area's end (the same one allocation): three 84 px buttons, ~41 KB
#define UI_FROST_PICS 3
// The talking bar over a playing face (27 Dec, "talkbar 1": draw 24 -> 40-46 ms, the face's loop 7.6 -> 10-15 s): it
// stretched its 364x84 glass pixel by pixel in every strip of every frame. Now it has its full-size glass too (~60 KB
// more PSRAM), so its inside is a row copy, and over a playing face it blurs at most every 500 ms (it's frosted: a
// blur half a second old doesn't show behind the tint). Rungs if that isn't enough, one at a time:
// UI_FROST_FACE_BAR_BLUR_ONCE 1: no new blur at all while a face plays (the one from when it opened; the settle
// redraw catches up once the face stops). UI_FROST_FACE_BAR_TINT_ONLY 1: the bar a plain tint over a playing face.
#define UI_FROST_BAR_PIC 1
#define UI_FROST_FACE_BAR_BLUR_MS 500
#define UI_FROST_FACE_BAR_BLUR_ONCE 0
#define UI_FROST_FACE_BAR_TINT_ONLY 0
#define UI_FROST_PIC_ALL (UI_FROST_PICS * UF_PIC_BYTES(UI_FROST_MAX_H, UI_FROST_MAX_H))
// The bar's full-size glass (61 KB, with its rim rows) is its own block (27 Dec: PSRAM at 9 KB with Music
// and the Speakers sheet over home, then a 20 s freeze): taken when the bar is drawn, given back within
// UI_FROST_BAR_DROP_MS of it not being visible (the bar is down, or home is covered)
#define UI_FROST_BAR_BYTES (UF_PIC_BYTES(UI_FROST_MAX_W, UI_FROST_MAX_H) + UF_SPAN_BYTES(UI_FROST_MAX_H))
#define UI_FROST_BAR_DROP_MS 1000
// The bar over a playing face, part 2 (27 Dec, "talkbar 1" on 9d837454: the loops on time, but the panel's TE wait
// "too slow" on 100% of face frames, 55-60 -> 84-99 us a row; holding the waveform or the blur still changed nothing).
// Each face frame redrew the whole 364 x 84 bar: the face under it, its capture, a 60 KB copy out of PSRAM and ~2,500
// rim pixels in float, all for glass that only changes at a blur. Now (a) each pic's rim is baked in once per blur
// (uf_set_span: ~1.3 KB more PSRAM; the same pixels); (b) the face's frames leave the bar's middle out
// (ui_frost_face_hole: the glass there hides the face whole), so a face frame redraws only the bar's round ends and
// the waveform's band; (c) the bar's glass gets its own refresh every UI_FROST_FACE_GLASS_MS, captured and blurred
// there, never inside a face frame (put off by up to UI_FROST_GLASS_PUT_OFF face frames, then skipped till the next).
#define UI_FROST_FACE_GLASS_MS 250
#define UI_FROST_GLASS_PUT_OFF 3
#define UI_FROST_ALLOC (UI_FROST_AREA + UI_FROST_PIC_ALL + UI_FROST_PICS * UF_SPAN_BYTES(UI_FROST_MAX_H))

typedef struct {
    lv_obj_t *obj;
    const ui_frost_look_t *look;
    int max_w, max_h, show_w;   // show_w 0: all of it
    uf_glass_t g;
    bool have;                  // g has its memory
    bool kicked;                // drawn once more since it last changed
    uint32_t cap_frame;         // the render its last strip was captured in
    uint32_t blur_ms, drawn_ms;
    bool face;                  // last drawn in a home-face frame (or its own refresh while a face plays)
    bool opaque;                // last drawn as the whole shape from its baked pic: its middle hides what's under it
    uint8_t *bar_mem;           // the bar's own pic + span block (UI_FROST_BAR_BYTES), while it shows
    // One glass on screen (27 Dec, photo on de8f9f7: the waveform's band a hard-edged darker box in the lighter bar, a
    // dark square behind Stop): a blur in a refresh of part of a shape (the band, Stop's square) gave that part a new
    // glass and left the rest with the old one. Now a shape blurs only in a refresh that redraws all of it (whole, from
    // REFR_START's areas); a part due a blur asks for the whole shape at REFR_READY instead (want_whole).
    bool whole;                 // this refresh redraws all of it
    bool want_whole;            // drawn in part from a glass the rest doesn't show: the whole shape next refresh
    enum { ONCE_NO, ONCE_DUE, ONCE_KEPT } once;   // ui_frost_once
    uint32_t gen, shown_gen;    // blurs so far; the one last drawn over the whole shape (the band's cover needs them equal)
} slot_t;

static slot_t s_slot[UI_FROST_SLOTS];
static uint8_t *s_area;
static size_t s_used;
static uint16_t *s_pics;   // UI_FROST_PICS buttons' full-size glass, then the bar's
static int16_t *s_spans;   // their baked rows (uf_set_span), the buttons' then the bar's
static int s_pics_used;
static lv_timer_t *s_bar_drop;
static bool s_blur_frozen;   // nav_show "talkbar blur 0": every glass keeps its last blur (the screen pass splits the cost)
void ui_frost_freeze_blur(bool on) { s_blur_frozen = on; }
static uint32_t s_frame;   // LVGL's renders: a blur at most once in each
static lv_timer_t *s_kick;

static void bar_pic_drop(slot_t *s)
{
    if (!s->bar_mem) return;
    s->g.pic = NULL;
    s->g.span = NULL;
    s->g.baked = false;
    heap_caps_free(s->bar_mem);
    s->bar_mem = NULL;
    s->opaque = false;
}
static void bar_pic_take(slot_t *s)   // LVGL task, in its draw: no room, the bar's glass is stretched per strip as before
{
    if (s->bar_mem || !(s->bar_mem = heap_caps_malloc(UI_FROST_BAR_BYTES, MALLOC_CAP_SPIRAM))) return;
    uf_set_span(&s->g, (int16_t *)(s->bar_mem + UF_PIC_BYTES(UI_FROST_MAX_W, UI_FROST_MAX_H)));
    uf_set_pic(&s->g, (uint16_t *)s->bar_mem);
    // taken again (call-room gives it back while the bar is hidden): stretched from the last blur, the glass the rest of
    // the bar shows, not a new blur in whatever part is drawn first (27 Dec: the band's darker box); never blurred yet:
    // filled at the blur this draw makes (never shown unfilled)
    if (!uf_pic_refill(&s->g)) s->g.fresh = true;
}
static void bar_drop_cb(lv_timer_t *t)
{
    (void)t;
    for (int i = 0; i < UI_FROST_SLOTS; i++) {
        slot_t *s = &s_slot[i];
        if (s->bar_mem && (!s->obj || !lv_obj_is_visible(s->obj))) bar_pic_drop(s);
    }
}

void ui_frost_drop_copies(void)   // (taken again, from the last blur, at the bar's next draw)
{
    for (int i = 0; i < UI_FROST_SLOTS; i++) bar_pic_drop(&s_slot[i]);
}

static void render_start_cb(lv_event_t *e) { (void)e; s_frame++; }

// Messages moving (27 Dec evening, Messages quiet): the glass keeps its last blur and takes no capture while the sheet
// glides, closes or scrolls (a blur over moving rows changed every frame and asked for whole-shape redraws of glass that
// doesn't move); UI_FROST_MOTION_IDLE_MS after the last step it ends: every shown glass is drawn once more, captured,
// and blurred at its settle redraw. A shape never blurred yet still gets its first (no flat flash).
#define UI_FROST_MOTION_IDLE_MS 120
static bool s_motion;
static uint32_t s_motion_ms, s_blurs;
static lv_timer_t *s_motion_t;
uint32_t ui_frost_blurs(void) { return s_blurs; }
bool ui_frost_moving(void) { return s_motion; }
static void motion_cb(lv_timer_t *t)
{
    if (lv_tick_elaps(s_motion_ms) < UI_FROST_MOTION_IDLE_MS) return;
    s_motion = false;
    lv_timer_pause(t);
    for (int i = 0; i < UI_FROST_SLOTS; i++)
        if (s_slot[i].obj && s_slot[i].have) lv_obj_invalidate(s_slot[i].obj);   // (hidden: nothing; it blurs at its next draw)
}
void ui_frost_motion(void)
{
    s_motion_ms = lv_tick_get();
    s_motion = true;
    if (!s_motion_t) s_motion_t = lv_timer_create(motion_cb, 40, NULL);
    else lv_timer_resume(s_motion_t);
}

void ui_frost_once(lv_obj_t *o, bool on)
{
    for (int i = 0; i < UI_FROST_SLOTS; i++) {
        slot_t *s = &s_slot[i];
        if (s->obj != o || (!on && s->once == ONCE_NO)) continue;
        s->once = on ? ONCE_DUE : ONCE_NO;
        if (s->have) s->g.fresh = true;   // (what it holds is of something else: its first draw blurs at once, the settle redraw whole)
        lv_obj_invalidate(o);
    }
}

static void kick_cb(lv_timer_t *t)
{
    uint32_t now = lv_tick_get();
    bool waiting = false;
    for (int i = 0; i < UI_FROST_SLOTS; i++) {
        slot_t *s = &s_slot[i];
        if (!s->obj || !s->have || !s->g.stale || s->kicked) continue;
        if (now - s->drawn_ms < (s->face ? UI_FROST_FACE_SETTLE_MS : UI_FROST_SETTLE_MS)) { waiting = true; continue; }
        s->kicked = true;
        lv_obj_invalidate(s->obj);   // (hidden: nothing; it blurs at its next draw)
    }
    if (!waiting) lv_timer_pause(t);
}

static bool carve(slot_t *s)
{
    if (!s_area) {
        s_area = heap_caps_malloc(UI_FROST_ALLOC, MALLOC_CAP_SPIRAM);
        if (!s_area) {
            ESP_LOGW(TAG, "no PSRAM for the glass (%u KB): a flat tint", (unsigned)(UI_FROST_ALLOC / 1024));
            return false;
        }
        ESP_LOGI(TAG, "glass area made: %u KB of PSRAM", (unsigned)(UI_FROST_ALLOC / 1024));
        s_pics = (uint16_t *)(s_area + UI_FROST_AREA);   // (UI_FROST_AREA is a multiple of 4)
        s_spans = (int16_t *)(s_area + UI_FROST_AREA + UI_FROST_PIC_ALL);
    }
    size_t n = uf_bytes(s->max_w, s->max_h);
    if (s_used + n > UI_FROST_AREA) return false;
    uf_init(&s->g, s->max_w, s->max_h, s_area + s_used);
    s_used += n;
    if (s->max_w == s->max_h && s->max_w <= UI_FROST_MAX_H) {   // a button: its full-size glass too
        if (s_pics_used < UI_FROST_PICS) {
            uf_set_span(&s->g, s_spans + (size_t)s_pics_used * 2 * UI_FROST_MAX_H);
            uf_set_pic(&s->g, s_pics + (size_t)s_pics_used++ * UI_FROST_MAX_H * UI_FROST_MAX_H);
        }
    }   // (the bar: its own block, bar_pic_take)
    s->have = true;
    s->cap_frame = s_frame - 1;
    return true;
}

// ---- the bar over a playing face (27 Dec, part 2 above)
static lv_timer_t *s_glass;     // the bar's own glass refresh while face frames come
static bool s_glass_on, s_glass_want, s_glass_again;
static int s_glass_put_off;
static uint32_t s_face_ms;      // the last face frame's refresh (lv_tick)
// The waveform's own refreshes over a playing face (27 Dec evening, smooth again): a refresh whose every area is inside
// the bar (not the whole bar: that's its glass refresh) neither captures nor blurs; the bar is drawn from its stored
// copy, as in a face frame, and what's under its baked middle isn't drawn at all (ui_frost_covers)
static bool s_inner;
static uint32_t s_quiet_n;
uint32_t ui_frost_quiet_refreshes(void) { return s_quiet_n; }

static slot_t *bar_slot(void)
{
    for (int i = 0; i < UI_FROST_SLOTS; i++)
        if (s_slot[i].obj && s_slot[i].max_w > s_slot[i].max_h) return &s_slot[i];
    return NULL;
}

// its middle hides what's under it whole: drawn last as the whole shape from its baked pic, shown, not widening
static bool hole_ok(const slot_t *s)
{
    if (UI_FROST_FACE_TINT_ONLY || UI_FROST_FACE_BAR_TINT_ONLY) return false;   // (a tint shows the face through)
    if (lv_obj_get_style_opa(lv_layer_top(), 0) < LV_OPA_MAX) return false;   // the top layer isn't drawn (the way to the sleep clock)
    const uf_glass_t *g = &s->g;
    return s->have && s->opaque && s->shown_gen == s->gen && g->pic && g->span && g->baked && !g->fresh &&
           (!s->show_w || s->show_w >= g->w) &&
           lv_obj_get_width(s->obj) == g->w && lv_obj_get_height(s->obj) == g->h && lv_obj_is_visible(s->obj);
}

bool ui_frost_face_hole(lv_area_t *out)
{
    slot_t *s = bar_slot();
    if (!s || !hole_ok(s)) return false;
    int x0, x1;
    uf_hole(s->g.w, s->g.h, &x0, &x1);
    lv_area_t c;
    lv_obj_get_coords(s->obj, &c);
    *out = (lv_area_t){ c.x1 + x0, c.y1, c.x1 + x1, c.y2 };
    if (s_glass && !s_glass_on) {
        s_glass_on = true;
        lv_timer_resume(s_glass);
    }
    return true;
}

static void glass_cb(lv_timer_t *t)
{
    slot_t *s = bar_slot();
    if (!s || lv_tick_get() - s_face_ms > 2 * UI_FROST_FACE_GLASS_MS || !hole_ok(s)) {   // no face frames: as before
        s_glass_on = false;
        lv_timer_pause(t);
        return;
    }
    lv_area_t c;
    lv_obj_get_coords(s->obj, &c);
    lv_obj_invalidate_area(s->obj, &c);
    s_glass_want = true;
}

// A face frame's refresh never takes the glass refresh along (it would redraw the whole bar in that frame): its
// area becomes the two round ends (a face frame's pieces there may be inside it) and it comes after, put off at most
// UI_FROST_GLASS_PUT_OFF times in a row; then it waits for glass_cb's next turn.
static void glass_refr_cb(lv_event_t *e)
{
    lv_display_t *d = lv_event_get_target(e);
    slot_t *s = bar_slot();
    if (lv_event_get_code(e) == LV_EVENT_REFR_READY) {
        for (int i = 0; i < UI_FROST_SLOTS; i++) {   // drawn in part from another glass: all of it next refresh
            slot_t *q = &s_slot[i];
            if (q->obj && q->want_whole) lv_obj_invalidate(q->obj);
            q->want_whole = false;
            q->whole = false;
        }
        s_inner = false;
        if (s_glass_again && s) {
            lv_area_t c;
            lv_obj_get_coords(s->obj, &c);
            lv_obj_invalidate_area(s->obj, &c);
        }
        s_glass_again = false;
        return;
    }
    for (int i = 0; i < UI_FROST_SLOTS; i++) {   // which shapes this refresh redraws whole (a blur only there)
        slot_t *q = &s_slot[i];
        q->whole = false;
        if (!q->obj || d->inv_p >= LV_INV_BUF_SIZE) continue;
        lv_area_t c;
        lv_obj_get_coords(q->obj, &c);
        for (uint32_t j = 0; j < d->inv_p && !q->whole; j++) q->whole = !d->inv_area_joined[j] && lv_area_is_in(&c, &d->inv_areas[j], 0);
    }
    bool face = sprites_face_frame_waiting();
    if (face) s_face_ms = lv_tick_get();
    s_inner = false;
    if (!face && s && s_glass_on && !s_glass_want && hole_ok(s) && d->inv_p > 0 && d->inv_p < LV_INV_BUF_SIZE) {
        lv_area_t c;
        lv_obj_get_coords(s->obj, &c);
        bool in = true;
        for (uint32_t i = 0; i < d->inv_p && in; i++) {
            const lv_area_t *a = &d->inv_areas[i];
            in = lv_area_is_in(a, &c, 0) && !(a->x1 == c.x1 && a->y1 == c.y1 && a->x2 == c.x2 && a->y2 == c.y2);
        }
        s_inner = in;
        if (in) s_quiet_n++;
    }
    if (!s_glass_want) return;
    if (!s || !face) {   // its own refresh: drawn in this one
        s_glass_want = false;
        s_glass_put_off = 0;
        return;
    }
    lv_area_t c;
    lv_obj_get_coords(s->obj, &c);
    for (uint32_t i = 0; i < d->inv_p && d->inv_p < LV_INV_BUF_SIZE; i++) {
        lv_area_t *a = &d->inv_areas[i];
        if (a->x1 != c.x1 || a->y1 != c.y1 || a->x2 != c.x2 || a->y2 != c.y2) continue;
        int x0, x1;
        uf_hole(s->g.w, s->g.h, &x0, &x1);
        d->inv_areas[d->inv_p++] = (lv_area_t){ c.x1 + x1 + 1, c.y1, c.x2, c.y2 };
        a->x2 = c.x1 + x0 - 1;
        s->whole = false;   // (its middle isn't in this one)
        s_glass_again = ++s_glass_put_off < UI_FROST_GLASS_PUT_OFF;
        if (!s_glass_again) {
            s_glass_want = false;
            s_glass_put_off = 0;
        }
        return;
    }
    s_glass_want = false;   // (inside a bigger area, or no room: drawn in this one)
    s_glass_put_off = 0;
}

bool ui_frost_covers(const lv_area_t *a)
{
    slot_t *s = bar_slot();
    if (!s_inner || !s || !hole_ok(s)) return false;
    lv_area_t c;
    lv_obj_get_coords(s->obj, &c);
    if (!lv_area_is_in(a, &c, 0)) return false;
    for (int32_t y = a->y1; y <= a->y2; y++) {   // every row inside the baked run (a row copy of the stored glass)
        const int16_t *sp = s->g.span + 2 * (y - c.y1);
        if (sp[0] > a->x1 - c.x1 || sp[1] < a->x2 - c.x1) return false;
    }
    return true;
}

static void frost_cb(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_current_target(e);
    slot_t *s = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    if (layer->color_format != LV_COLOR_FORMAT_RGB565 || !layer->draw_buf || layer->opa < LV_OPA_MAX) { s->opaque = false; return; }
    lv_area_t c;
    if (!lv_area_intersect(&c, &o->coords, &layer->_clip_area)) return;
    if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
    if (!ui_layer_drain(layer, "glass")) { s->opaque = false; return; }   // what's under it first (LV_OS_NONE: at once)
    int w = lv_obj_get_width(o), h = lv_obj_get_height(o);
    uint32_t stride = layer->draw_buf->header.stride / 2;
    uint16_t *p = (uint16_t *)layer->draw_buf->data + (size_t)(c.y1 - layer->buf_area.y1) * stride + (c.x1 - layer->buf_area.x1);
    int x0 = c.x1 - o->coords.x1, y0 = c.y1 - o->coords.y1, x1 = c.x2 - o->coords.x1, y1 = c.y2 - o->coords.y1;
    const ui_frost_look_t *L = s->look;
    uf_look_t k = { .tint = lv_color_to_u16(lv_color_hex(L->tint)), .tint_a = L->tint_a, .blur = L->blur,
                    .rim_a = L->rim_opa, .rim_top_a = L->rim_top_opa };
    uf_glass_t *g = NULL;
    if (L->blur && w <= s->max_w && h <= s->max_h && (s->have || carve(s))) {
        g = &s->g;
        if (UI_FROST_BAR_PIC && s->max_w > s->max_h && !s->bar_mem && s->max_w <= UI_FROST_MAX_W) bar_pic_take(s);
        if (g->w != w || g->h != h) {
            uint16_t *pic = g->pic;
            int16_t *span = g->span;
            uf_init(g, w, h, (uint8_t *)g->cap);
            uf_set_pic(g, pic);   // (w, h at most the max_w x max_h it was made for)
            uf_set_span(g, span);
        }
        // 27 Dec, a seam across the buttons over a moving face: the blur ran after the first strip's capture, its
        // top half from this frame and the rest from an older one. Now it blurs only before this frame's first
        // capture, so from the last frames' whole picture (a frame behind: it's blurred, it doesn't show), and every
        // strip of a frame uses that one blur. The settle redraw brings the last frame in once it stops.
        uint32_t now = lv_tick_get();
        bool face = sprites_face_refresh();
        bool bar = s->max_w > s->max_h;
        // a face frame with the bar's middle left out: no blur, no capture (only its own refresh, glass_cb, has
        // the whole bar: a capture of the ends alone would mix two frames under one blur)
        bool holed = bar && (face || s_inner) && hole_ok(s);   // (s_inner: the waveform's own refresh, the same)
        s->face = face || (bar && s_glass_on);
        uint32_t every = face ? (bar ? UI_FROST_FACE_BAR_BLUR_MS : UI_FROST_FACE_BLUR_MS) : UI_FROST_BLUR_MS;
        bool first = s->cap_frame != s_frame;   // nothing of this frame captured yet
        bool tint = (UI_FROST_FACE_TINT_ONLY || (bar && UI_FROST_FACE_BAR_TINT_ONLY)) && face;
        // Messages moving (ui_frost_motion): the same as a holed frame, no capture and no blur (a shape never blurred still
        // gets its first); the motion's end draws every glass once more, captured, and blurred at its settle redraw
        if ((s_motion || s->once == ONCE_KEPT) && !g->fresh) holed = true;
        bool hold = s_blur_frozen || (bar && face && UI_FROST_FACE_BAR_BLUR_ONCE) || holed;   // the last blur stays
        if (!tint && !hold && first && g->stale && !g->fresh && now - s->blur_ms >= every) {
            if (uf_may_blur(s->whole)) {   // (only where all of the shape is drawn from it, 27 Dec)
                uf_blur(g, &k);
                s->blur_ms = now;
                s->gen++;
                s_blurs++;
                if (s->once == ONCE_DUE) { s->once = ONCE_KEPT; holed = true; }   // its one whole blur
            } else {
                s->want_whole = true;
            }
        }
        if (!holed && uf_capture(g, p, (int)stride, x0, y0, x1, y1)) s->kicked = false;
        s->cap_frame = s_frame;
        if (!tint && first && g->fresh) {   // first sight: no whole picture yet, the rows not drawn copy their
            uf_blur(g, &k);                 // nearest (no flat flash); the settle redraw replaces it
            s->blur_ms = now;
            s->gen++;
            s_blurs++;
        }
        if (s->whole) s->shown_gen = s->gen;
        else if (s->shown_gen != s->gen) s->want_whole = true;   // a part shows a glass the rest doesn't yet
        if (tint) g = NULL;   // a flat tint over the live face, no blur
        s->drawn_ms = now;
        if (s->g.stale && !s->kicked && s_kick) lv_timer_resume(s_kick);
    }
    const int op = layer->opa;
    if (op < LV_OPA_MAX && x1 - x0 < 466) {   // going (the way to sleep): the whole glass, blur too, toward what's under it
        uint16_t was[466];
        for (int y = y0; y <= y1; y++, p += stride) {
            memcpy(was, p, (size_t)(x1 - x0 + 1) * 2);
            uf_composite(g, p, (int)stride, x0, y, x1, y, w, h, s->show_w ? s->show_w : w, &k);
            for (int x = 0; x <= x1 - x0; x++) p[x] = lv_color_16_16_mix(p[x], was[x], op);
        }
        s->opaque = false;
        return;
    }
    uf_composite(g, p, (int)stride, x0, y0, x1, y1, w, h, s->show_w ? s->show_w : w, &k);
    s->opaque = g && g->baked;   // (uf_composite bakes the whole shape; a widening one isn't)
}

static void del_cb(lv_event_t *e)
{
    slot_t *s = lv_event_get_user_data(e);
    bar_pic_drop(s);
    s->obj = NULL;   // its part of the area stays taken
}

static lv_obj_t *glass(lv_obj_t *parent, int x, int y, int w, int h, const ui_frost_look_t *look)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(look->tint), 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    if (!s_kick) {
        s_kick = lv_timer_create(kick_cb, 40, NULL);
        lv_timer_pause(s_kick);
        lv_display_add_event_cb(lv_display_get_default(), render_start_cb, LV_EVENT_RENDER_START, NULL);
        s_glass = lv_timer_create(glass_cb, UI_FROST_FACE_GLASS_MS, NULL);
        s_bar_drop = lv_timer_create(bar_drop_cb, UI_FROST_BAR_DROP_MS, NULL);
        lv_timer_pause(s_glass);
        // (before voicechat's REFR_START: its waveform band is invalidated after this looks at the bar's area)
        lv_display_add_event_cb(lv_display_get_default(), glass_refr_cb, LV_EVENT_REFR_START, NULL);
        lv_display_add_event_cb(lv_display_get_default(), glass_refr_cb, LV_EVENT_REFR_READY, NULL);
    }
    slot_t *s = NULL;
    for (int i = 0; i < UI_FROST_SLOTS && !s; i++)
        if (!s_slot[i].obj) s = &s_slot[i];
    if (!s || w > UI_FROST_MAX_W || h > UI_FROST_MAX_H) {   // LVGL's own fill and rim: the tint, flat
        ESP_LOGW(TAG, "glass %dx%d drawn flat", w, h);
        lv_obj_set_style_bg_opa(o, look->tint_a, 0);
        lv_obj_set_style_border_width(o, 1, 0);
        lv_obj_set_style_border_color(o, lv_color_white(), 0);
        lv_obj_set_style_border_opa(o, look->rim_opa, 0);
        return o;
    }
    *s = (slot_t){ .obj = o, .look = look, .max_w = w, .max_h = h };
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);   // the glass and its rim are frost_cb's
    lv_obj_add_event_cb(o, frost_cb, LV_EVENT_DRAW_MAIN_BEGIN, s);
    lv_obj_add_event_cb(o, del_cb, LV_EVENT_DELETE, s);
    return o;
}

lv_obj_t *ui_frost_button(lv_obj_t *parent, int d, int cx, int cy, const lv_image_dsc_t *glyph, const ui_frost_look_t *look)
{
    lv_obj_t *o = glass(parent, cx - d / 2, cy - d / 2, d, d, look);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *im = lv_image_create(o);
    lv_image_set_src(im, glyph);
    lv_obj_set_style_image_recolor(im, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(im);
    return o;
}

lv_obj_t *ui_frost_bar(lv_obj_t *parent, int x, int y, int w, int h, const ui_frost_look_t *look)
{
    lv_obj_t *o = glass(parent, x, y, w, h, look);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

void ui_frost_bar_show(lv_obj_t *bar, int show_w)
{
    for (int i = 0; i < UI_FROST_SLOTS; i++)
        if (s_slot[i].obj == bar && s_slot[i].show_w != show_w) {
            s_slot[i].show_w = show_w;
            lv_obj_invalidate(bar);
        }
}

static void press_white_cb(lv_event_t *e)
{
    lv_obj_t *glyph = lv_obj_get_child(lv_event_get_current_target(e), 0);
    if (glyph) lv_obj_set_style_image_recolor(glyph, lv_event_get_code(e) == LV_EVENT_PRESSED ? lv_color_hex(0x1C1C1E) : lv_color_white(), 0);
}
void ui_frost_press_white(lv_obj_t *button)
{
    lv_obj_set_style_bg_color(button, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(button, press_white_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(button, press_white_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(button, press_white_cb, LV_EVENT_PRESS_LOST, NULL);
}
