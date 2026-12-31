// Draw once, then replay the picture (perf/30fps, 13 Dec).
//
// A scrolling list redraws every row from scratch in every strip of every frame: text layout,
// letters, rounded corners, style lookups for each object. Nothing about a chat bubble or a
// card's text changes while it scrolls. ui_cache_list(list) makes each row of a list (its
// direct children) eligible: once a row's content has looked the same for a moment, what it
// draws is rendered once into a picture kept in PSRAM, LVGL skips the objects in it
// (opa_layered 0: LVGL returns before drawing them; they stay laid out, clickable and
// readable) and the picture is drawn in their place.
//
// What is pictured: the children of the row's "host". The host is the row itself, or, while a
// row holds nothing but one plain box (an alert's slot around its card), that box, and so on
// down. The host's own background is still drawn by LVGL, so a see-through card under text is
// two draws as before, not one flattened picture.
//
// Nothing has to tell the cache that a row changed. Before every frame is drawn, each
// pictured row on or near the screen has its signature recomputed: positions, sizes, hidden
// flags, states, colours, opacities, texts, fonts, picture sources, and that nothing from the
// host up to the screen is see-through, recoloured or transformed. A different signature
// drops the picture before that frame is drawn, and the row draws itself as always until it
// has settled again. A row with anything the signature can't vouch for (a widget other than
// a plain object, label or image; a scrolling label; a transform) is never pictured.
//
// Same pixels: the picture is rendered by LVGL itself: onto transparent ARGB8888 for the alpha
// (and the pure colour of see-through pixels), and onto RGB565 for the solid pixels, which are
// therefore bit-for-bit what the screen's own RGB565 drawing gives. Replaying mixes with
// LVGL's own arithmetic (ui_cache_logic.h, lvfast/puffs_blend.h). And each picture is proved
// before it is used: LVGL draws the row a third time onto a noisy background, and the picture
// replayed onto the same noise must match it pixel for pixel, or the row keeps drawing itself.
//
// Memory: PSRAM only, UC_BUDGET at most; when short, the pictures furthest from the middle of
// the screen go first; pictures of deleted rows and of lists off screen for a few seconds are
// freed, and when PSRAM is low nothing is pictured (rows just draw the old way).
#include "ui_cache.h"
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "esp_log.h"
#include "core/lv_obj_class_private.h"
#include <stdio.h>
#include "sdkconfig.h"
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "src/core/lv_obj_draw_private.h"
#include "src/core/lv_obj_private.h"
#include "src/core/lv_refr_private.h"
#include "src/display/lv_display_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "ui_cache_logic.h"

#define UC_LISTS     6
#define UC_ROWS      72                // pictures at most
#define UC_PEND      12                // rows being watched for a settled look
#define UC_BUDGET    (600 * 1024)      // bytes of pictures at most
#define UC_FLOOR     (350 * 1024)      // PSRAM left free while a picture is made, or no picture
#define UC_MAX_PX    (466 * 200)       // a bigger row draws the old way
#define UC_OBJS      40                // objects in a row at most
#define UC_SETTLE_MS 400               // the same look for this long before a picture is made
#define UC_GAP_MS    100               // between two pictures made while frames are drawn
#define UC_HIDDEN_MS 3000              // a list off screen this long gives its pictures back
#define UC_BAND      32                // lines rendered at a time (two small work buffers)

typedef struct {
    lv_obj_t *row;                     // NULL: free
    lv_obj_t *host;                    // whose children are pictured (the row, or a box in it)
    lv_obj_t *list;
    uint32_t sig;
    uint32_t *line;                    // h line starts (in words from ops), then the runs
    const uint16_t *ops;
    lv_area_t rel;                     // the picture's area, relative to the host's top-left
    size_t bytes;
    int64_t hidden_since;
} uc_row_t;
typedef struct { lv_obj_t *row; uint32_t sig; int64_t since; } uc_pend_t;   // since: ms, 0 = not seen yet

static lv_obj_t *s_list[UC_LISTS];
static int32_t s_list_x[UC_LISTS], s_list_y[UC_LISTS];
static int64_t s_list_at[UC_LISTS];   // when it last moved
static bool s_list_on[UC_LISTS];      // this one, also in a build with them off (ui_cache_only)
static bool s_talk;
static EXT_RAM_BSS_ATTR uc_row_t s_row[UC_ROWS];
static uc_pend_t s_pend[UC_PEND];
static size_t s_bytes;
static bool s_hooked, s_busy, s_full, s_yield;
// Off unless the build asks (config/perf-row-pictures.cfg): see the Kconfig help. A measurement
// build can still switch it at run time (serial "rowcache 1").
#if CONFIG_PUFFS_ROW_PICTURES
static bool s_off;
#else
static bool s_off = true;
#endif
static int64_t s_last_make;
static uint32_t s_made, s_dropped, s_refused, s_make_ms, s_slow_draws, s_inexact;
#define UC_BAD 24
typedef struct { lv_obj_t *row; uint32_t sig; } uc_bad_t;   // looked this way, its picture was not exact: not tried again
static uc_bad_t s_bad[UC_BAD];
static uint32_t s_bad_n;
static bool is_bad(lv_obj_t *row, uint32_t sig)
{
    for (int i = 0; i < UC_BAD; i++) if (s_bad[i].row == row && s_bad[i].sig == sig) return true;
    return false;
}

// ---------------------------------------------------------------- signature
static inline void mix(uint32_t *h, uint32_t v) { *h = (*h ^ v) * 16777619u; }
static void mix_str(uint32_t *h, const char *s) { for (; s && *s; s++) *h = (*h ^ (uint8_t)*s) * 16777619u; }

// why the last row was turned down (the measurement build prints it: ui_cache_why)
static const char *s_why = "";
#define NO(reason) (s_why = (reason), false)

// false: something the signature can't vouch for; the row draws itself
static bool sig_obj(lv_obj_t *o, const lv_area_t *base, uint32_t *h, int *left, bool top, bool mine)
{
    if (--*left < 0) return NO("more than 40 objects in the row");
    const lv_obj_class_t *cls = lv_obj_get_class(o);
    bool hidden = lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
    mix(h, (uint32_t)(uintptr_t)cls);
    mix(h, hidden);
    if (hidden) return true;   // draws nothing, whatever is inside
    mix(h, (uint32_t)(o->coords.x1 - base->x1));
    mix(h, (uint32_t)(o->coords.y1 - base->y1));
    mix(h, (uint32_t)(o->coords.x2 - base->x1));
    mix(h, (uint32_t)(o->coords.y2 - base->y1));
    mix(h, lv_obj_get_state(o));
    if (lv_obj_get_style_transform_scale_x(o, 0) != 256 || lv_obj_get_style_transform_scale_y(o, 0) != 256 ||
        lv_obj_get_style_transform_rotation(o, 0) != 0 || lv_obj_get_style_transform_width(o, 0) != 0 ||
        lv_obj_get_style_transform_height(o, 0) != 0) return NO("a transform (press squeeze, bounce)");                      // a press squeeze, a bounce
    if (!(top && mine) && lv_obj_get_style_opa_layered(o, 0) != LV_OPA_COVER) return NO("a see-through group (opa_layered)");   // (top + mine: our own 0)
    if (lv_obj_get_style_blend_mode(o, 0) != LV_BLEND_MODE_NORMAL || lv_obj_get_style_clip_corner(o, 0) ||
        lv_obj_get_style_recolor_opa(o, 0) != LV_OPA_TRANSP || lv_obj_get_style_bitmap_mask_src(o, 0)) return NO("blend mode, clipped corners, recolour or a mask");
    mix(h, lv_obj_get_style_opa(o, 0));
    mix(h, lv_color_to_u32(lv_obj_get_style_bg_color(o, 0)));
    mix(h, lv_obj_get_style_bg_opa(o, 0));
    mix(h, lv_obj_get_style_bg_grad_dir(o, 0));
    mix(h, (uint32_t)(uintptr_t)lv_obj_get_style_bg_image_src(o, 0));
    mix(h, (uint32_t)lv_obj_get_style_radius(o, 0));
    mix(h, (uint32_t)lv_obj_get_style_border_width(o, 0));
    mix(h, lv_color_to_u32(lv_obj_get_style_border_color(o, 0)));
    mix(h, lv_obj_get_style_border_opa(o, 0));
    mix(h, (uint32_t)lv_obj_get_style_outline_width(o, 0));
    mix(h, (uint32_t)lv_obj_get_style_shadow_width(o, 0));
    if (cls == &lv_label_class) {
        lv_label_long_mode_t m = lv_label_get_long_mode(o);
        if (m == LV_LABEL_LONG_MODE_SCROLL || m == LV_LABEL_LONG_MODE_SCROLL_CIRCULAR) return NO("a label that scrolls by itself (marquee)");   // moves by itself
        mix(h, m);
        mix_str(h, lv_label_get_text(o));
        mix(h, (uint32_t)(uintptr_t)lv_obj_get_style_text_font(o, 0));
        mix(h, lv_color_to_u32(lv_obj_get_style_text_color(o, 0)));
        mix(h, lv_obj_get_style_text_opa(o, 0));
        mix(h, (uint32_t)lv_obj_get_style_text_line_space(o, 0));
        mix(h, (uint32_t)lv_obj_get_style_text_letter_space(o, 0));
        mix(h, lv_obj_get_style_text_align(o, 0));
        mix(h, lv_obj_get_style_text_decor(o, 0));
    } else if (cls == &lv_image_class) {
        const void *src = lv_image_get_src(o);
        mix(h, (uint32_t)(uintptr_t)src);
        mix(h, (uint32_t)lv_image_get_scale(o));
        mix(h, (uint32_t)lv_image_get_rotation(o));
        mix(h, lv_obj_get_style_image_opa(o, 0));
        mix(h, lv_color_to_u32(lv_obj_get_style_image_recolor(o, 0)));
        mix(h, lv_obj_get_style_image_recolor_opa(o, 0));
        if (src && lv_image_src_get_type(src) == LV_IMAGE_SRC_VARIABLE) {
            // pixels replaced in place under the same pointer (a thumbnail arriving): sample them
            const lv_image_dsc_t *d = src;
            mix(h, (uint32_t)(uintptr_t)d->data);
            mix(h, d->header.w | ((uint32_t)d->header.h << 16));
            if (d->data && d->data_size >= 64) {
                uint32_t step = d->data_size / 48;
                for (uint32_t i = 0; i + 4 <= d->data_size; i += step) { uint32_t v; memcpy(&v, d->data + i, 4); mix(h, v); }
            }
        } else if (src && lv_image_src_get_type(src) != LV_IMAGE_SRC_SYMBOL) return NO("a picture from a file");   // a file: not vouched for
        else if (src) mix_str(h, src);
    } else if (cls != &lv_obj_class) return NO(cls->name ? cls->name : "a widget that is not a box, label or picture");   // any other widget: not vouched for
    uint32_t n = lv_obj_get_child_count(o);
    mix(h, n);
    for (uint32_t i = 0; i < n; i++) if (!sig_obj(lv_obj_get_child(o, i), base, h, left, false, false)) return false;
    return true;
}

// the row, or the one plain box that is all it shows (hidden things beside it don't count:
// an alert's slot holds its card and a hidden red pill), and so on down
static lv_obj_t *find_host(lv_obj_t *row)
{
    lv_obj_t *host = row;
    for (int depth = 0; depth < 3; depth++) {
        lv_obj_t *only = NULL;
        uint32_t n = lv_obj_get_child_count(host), shown = 0;
        for (uint32_t i = 0; i < n; i++) {
            lv_obj_t *c = lv_obj_get_child(host, i);
            if (!lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) { only = c; shown++; }
        }
        if (shown != 1 || lv_obj_get_class(only) != &lv_obj_class || lv_obj_get_child_count(only) == 0) break;
        host = only;
    }
    return host;
}

static bool row_sig(lv_obj_t *host, bool mine, uint32_t *out)
{
    uint32_t h = 2166136261u, n = lv_obj_get_child_count(host);
    int left = UC_OBJS;
    if (n == 0) return NO("a row with nothing inside it (a bare label)");
    // from the host up: nothing see-through, recoloured, transformed or drawn through a layer of its own
    for (lv_obj_t *o = host; o; o = lv_obj_get_parent(o)) {
        if ((o->spec_attr && o->spec_attr->layer_type != LV_LAYER_TYPE_NONE) || lv_obj_get_style_opa(o, 0) < LV_OPA_MAX ||
            lv_obj_get_style_recolor_opa(o, 0) != LV_OPA_TRANSP) return NO("it or a parent is see-through, recoloured or on a layer of its own");
    }
    mix(&h, (uint32_t)(uintptr_t)host);
    mix(&h, (uint32_t)lv_obj_get_width(host));
    mix(&h, (uint32_t)lv_obj_get_height(host));
    mix(&h, lv_obj_has_flag(host, LV_OBJ_FLAG_OVERFLOW_VISIBLE));
    mix(&h, (uint32_t)lv_obj_get_ext_draw_size(host));
    mix(&h, n);
    for (uint32_t i = 0; i < n; i++) if (!sig_obj(lv_obj_get_child(host, i), &host->coords, &h, &left, true, mine)) return false;
    *out = h;
    return true;
}

// ---------------------------------------------------------------- pictures
static uc_row_t *find(lv_obj_t *row)
{
    for (int i = 0; i < UC_ROWS; i++) if (s_row[i].row == row) return &s_row[i];
    return NULL;
}
static uc_row_t *find_by_host(lv_obj_t *host)
{
    for (int i = 0; i < UC_ROWS; i++) if (s_row[i].row && s_row[i].host == host) return &s_row[i];
    return NULL;
}

// ------------------------------------------------------------------ this file's draw unit
#define UC_TASK_CF ((lv_color_format_t)(LV_COLOR_FORMAT_PROPRIETARY_START + 0x0C))
static lv_draw_unit_t *s_unit;
static uint32_t s_unit_runs;

static bool uc_task(const lv_draw_task_t *t)
{
    if (t->type != LV_DRAW_TASK_TYPE_IMAGE) return false;
    const lv_draw_image_dsc_t *d = t->draw_dsc;
    return d->header.cf == UC_TASK_CF;
}

static int32_t uc_unit_evaluate(lv_draw_unit_t *u, lv_draw_task_t *t)
{
    if (!uc_task(t)) return 0;
    t->preferred_draw_unit_id = (uint8_t)u->idx;
    t->preference_score = 0;
    return 0;
}

// replays one row picture onto the strip, clipped to the task's clip, the picture and the strip
static void uc_run(lv_draw_task_t *t)
{
    const lv_draw_image_dsc_t *d = t->draw_dsc;
    const uc_row_t *r = d->src;
    lv_layer_t *layer = t->target_layer;
    lv_area_t c;
    if (!r || !r->ops || !layer || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    if (!lv_area_intersect(&c, &d->image_area, &t->clip_area)) return;
    if (!lv_area_intersect(&c, &c, &layer->buf_area)) return;
    const lv_area_t *pa = &d->image_area;
    if (lv_area_get_width(pa) != (int32_t)d->header.w || lv_area_get_height(pa) != (int32_t)d->header.h) return;
    uint32_t stride = layer->draw_buf->header.stride;
    for (int32_t y = c.y1; y <= c.y2; y++) {
        uint16_t *dst = (uint16_t *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride) + (c.x1 - layer->buf_area.x1);
        uc_draw_line(r->ops + r->line[y - pa->y1], dst, c.x1 - pa->x1, c.x2 - pa->x1);
    }
    s_unit_runs++;
}

// called by LVGL's dispatcher (the LVGL task): runs every row task that is free to go, at once
static int32_t uc_unit_dispatch(lv_draw_unit_t *u, lv_layer_t *layer)
{
    int32_t n = 0;
    lv_draw_task_t *t = NULL;
    while ((t = lv_draw_get_next_available_task(layer, t, (uint8_t)u->idx))) {
        if (!uc_task(t)) continue;
        t->state = LV_DRAW_TASK_STATE_IN_PROGRESS;
        t->draw_unit = u;
        uc_run(t);
        t->state = LV_DRAW_TASK_STATE_FINISHED;
        n++;
    }
    if (!n) return LV_DRAW_UNIT_IDLE;
    lv_draw_dispatch_request();   // finished: the tasks waiting on them can go
    return n;
}

static void uc_unit_init(void)
{
    if (s_unit) return;
    s_unit = lv_draw_create_unit(sizeof(lv_draw_unit_t));
    s_unit->name = "ROWPIC";
    s_unit->evaluate_cb = uc_unit_evaluate;
    s_unit->dispatch_cb = uc_unit_dispatch;
}

static void draw_cb(lv_event_t *e)
{
    lv_obj_t *host = lv_event_get_current_target(e);
    uc_row_t *r = find_by_host(host);
    if (!r) return;
    if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN_END) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t pa = { host->coords.x1 + r->rel.x1, host->coords.y1 + r->rel.y1, host->coords.x1 + r->rel.x2, host->coords.y1 + r->rel.y2 };
    int32_t w = lv_area_get_width(&pa), h = lv_area_get_height(&pa);
    lv_area_t c;
    if (!lv_area_intersect(&c, &pa, &layer->_clip_area)) return;
    if (layer->color_format == LV_COLOR_FORMAT_RGB565 && layer->draw_buf && layer->opa >= LV_OPA_MAX) {
        // the screen's own strip (or a screenshot's): handed to LVGL as a draw task of its own, run by
        // this file's draw unit (uc_unit_dispatch). LVGL's dispatcher runs it only once every earlier
        // task over its area is finished, and holds every later one until it is: the draw thread never
        // draws under or over it at the same time. Before 19 Dec the runs were written straight into the
        // strip from the LVGL task while the draw thread could still be drawing it (doubled bubble text,
        // 16 Dec 11:33 under LV_OS_FREERTOS).
        lv_draw_task_t *t = lv_draw_add_task(layer, &pa, LV_DRAW_TASK_TYPE_IMAGE);
        lv_draw_image_dsc_t *d = t->draw_dsc;
        lv_draw_image_dsc_init(d);
        d->src = r;
        d->header.cf = UC_TASK_CF;   // no other unit takes it (LVGL's software unit refuses proprietary formats)
        d->header.w = (uint32_t)w;
        d->header.h = (uint32_t)h;
        d->image_area = pa;
        t->_real_area = pa;
        lv_draw_finalize_task_creation(layer, t);
        return;
    }
    // any other layer (a see-through or rounded parent's): unpack to a plain picture and let LVGL blend it
    s_slow_draws++;
    // the picture's description lives with its pixels (not on this stack): a draw that can't finish leaves both
    size_t bytes = ((size_t)w * h * 3 + 15) & ~(size_t)15;
    uint8_t *px = heap_caps_malloc(bytes + sizeof(lv_image_dsc_t), MALLOC_CAP_SPIRAM);
    if (!px) return;
    for (int32_t y = 0; y < h; y++) uc_decode_line(r->ops + r->line[y], (uint16_t *)px + (size_t)y * w, px + (size_t)w * h * 2 + (size_t)y * w, w);
    lv_image_dsc_t *pic = (lv_image_dsc_t *)(px + bytes);
    *pic = (lv_image_dsc_t){ 0 };
    pic->header.magic = LV_IMAGE_HEADER_MAGIC;
    pic->header.cf = LV_COLOR_FORMAT_RGB565A8;
    pic->header.w = (uint32_t)w;
    pic->header.h = (uint32_t)h;
    pic->header.stride = (uint32_t)w * 2;
    pic->data = px;
    pic->data_size = (uint32_t)w * h * 3;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = pic;
    lv_draw_image(layer, &d, &pa);
    // drawn now: the picture is freed below (stuck: a draw task still points at it, so it stays: logged)
    if (!ui_layer_drain(layer, "cache picture")) return;
    lv_image_cache_drop(pic);
    heap_caps_free(px);
}

static void drop(uc_row_t *r, bool host_alive);
static void delete_cb(lv_event_t *e)
{
    uc_row_t *r = find_by_host(lv_event_get_current_target(e));
    if (r) drop(r, false);
}

static void drop(uc_row_t *r, bool host_alive)
{
    lv_obj_t *host = r->host;
    void *mem = r->line;
    s_bytes -= r->bytes;
    memset(r, 0, sizeof(*r));   // first: the callbacks below must not find it
    if (host_alive) {
        uint32_t n = lv_obj_get_child_count(host);
        for (uint32_t i = 0; i < n; i++) lv_obj_remove_local_style_prop(lv_obj_get_child(host, i), LV_STYLE_OPA_LAYERED, 0);
        lv_obj_remove_event_cb(host, draw_cb);
        lv_obj_remove_event_cb(host, delete_cb);
        lv_obj_invalidate(host);
    }
    heap_caps_free(mem);
    s_dropped++;
    s_full = false;
}

// the host's children, drawn by LVGL into buf (which covers area a of the screen)
static uint16_t noise(int32_t x, int32_t y) { return (uint16_t)((((uint32_t)x * 2654435761u) ^ ((uint32_t)y * 2246822519u)) >> 11); }

static void shoot(lv_obj_t *host, lv_draw_buf_t *buf, const lv_area_t *a, lv_color_format_t cf, bool on_noise)
{
    lv_draw_buf_clear(buf, NULL);
    if (on_noise) {
        for (int32_t y = 0; y < (int32_t)buf->header.h; y++) {
            uint16_t *d = (uint16_t *)(buf->data + (size_t)y * buf->header.stride);
            for (int32_t x = 0; x < (int32_t)buf->header.w; x++) d[x] = noise(x, a->y1 + y);
        }
    }
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = buf;
    layer.buf_area = *a;
    layer.color_format = cf;
    layer._clip_area = *a;
    layer.phy_clip_area = *a;
    lv_display_t *disp_old = lv_refr_get_disp_refreshing();
    lv_display_t *disp = lv_obj_get_display(host);
    lv_layer_t *layer_old = disp->layer_head;
    disp->layer_head = &layer;
    lv_refr_set_disp_refreshing(disp);
    uint32_t n = lv_obj_get_child_count(host);
    for (uint32_t i = 0; i < n; i++) lv_obj_refr(&layer, lv_obj_get_child(host, i));
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    disp->layer_head = layer_old;
    lv_refr_set_disp_refreshing(disp_old);
}

static void grow(lv_obj_t *o, lv_area_t *a, int *left)
{
    if (--*left < 0 || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (o->coords.x1 < a->x1) a->x1 = o->coords.x1;
    if (o->coords.y1 < a->y1) a->y1 = o->coords.y1;
    if (o->coords.x2 > a->x2) a->x2 = o->coords.x2;
    if (o->coords.y2 > a->y2) a->y2 = o->coords.y2;
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) grow(lv_obj_get_child(o, i), a, left);
}

// how far a row's middle is from the middle of its list's window
static int32_t dist(lv_obj_t *list, lv_obj_t *row)
{
    int32_t d = (row->coords.y1 + row->coords.y2) / 2 - (list->coords.y1 + list->coords.y2) / 2;
    return d < 0 ? -d : d;
}

// room for `need` more bytes of pictures, taking it from rows further away than this one
static bool make_room(lv_obj_t *list, lv_obj_t *row, size_t need)
{
    while (s_bytes + need > (s_talk ? UC_BUDGET_TALK : UC_BUDGET)) {
        uc_row_t *worst = NULL;
        int32_t worst_d = dist(list, row);
        for (int i = 0; i < UC_ROWS; i++) {
            if (!s_row[i].row) continue;
            int32_t d = s_row[i].list == list ? dist(list, s_row[i].row) : INT32_MAX;
            if (d > worst_d) { worst_d = d; worst = &s_row[i]; }
        }
        if (!worst) return false;
        drop(worst, true);
    }
    return true;
}

static bool refuse(void)
{
    s_refused++;
    s_full = true;
    return false;
}

static bool make(lv_obj_t *list, lv_obj_t *row, lv_obj_t *host, uint32_t sig)
{
    uc_unit_init();   // the first picture registers the draw unit that replays them (none in a build with pictures off)
    // what the children cover, as far as the host lets them show (LVGL clips a host's children
    // to its own area, plus its draw margin when it lets them overflow)
    lv_area_t a = { INT32_MAX / 2, INT32_MAX / 2, INT32_MIN / 2, INT32_MIN / 2 };
    int left = UC_OBJS;
    uint32_t n = lv_obj_get_child_count(host);
    for (uint32_t i = 0; i < n; i++) grow(lv_obj_get_child(host, i), &a, &left);
    lv_area_t lim = host->coords;
    int32_t margin = lv_obj_has_flag(host, LV_OBJ_FLAG_OVERFLOW_VISIBLE) ? lv_obj_get_ext_draw_size(host) : 0;
    lv_area_increase(&lim, margin, margin);
    if (!lv_area_intersect(&a, &a, &lim)) return false;
    int32_t w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    if (w <= 0 || h <= 0 || w > 0x3FFF || w * h > UC_MAX_PX) { s_refused++; return false; }
    size_t head = (size_t)h * sizeof(uint32_t), most = head + (size_t)h * UC_LINE_WORDS(w) * 2;
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < most + (s_talk ? UC_FLOOR_TALK : UC_FLOOR) + (size_t)w * UC_BAND * 8 ||
        !make_room(list, row, (size_t)w * h / 2)) return refuse();
    int64_t t0 = esp_timer_get_time();
    uint32_t *mem = heap_caps_malloc(most, MALLOC_CAP_SPIRAM);
    lv_draw_buf_t *b32 = lv_draw_buf_create(w, UC_BAND, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    lv_draw_buf_t *b16 = lv_draw_buf_create(w, UC_BAND, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    lv_draw_buf_t *bn = lv_draw_buf_create(w, UC_BAND, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    uint8_t *al = heap_caps_malloc((size_t)w * 3 + 4, MALLOC_CAP_SPIRAM);   // a line of alphas, then a line of pixels
    if (!mem || !b32 || !b16 || !bn || !al) {
        heap_caps_free(mem);
        heap_caps_free(al);
        if (b32) lv_draw_buf_destroy(b32);
        if (b16) lv_draw_buf_destroy(b16);
        if (bn) lv_draw_buf_destroy(bn);
        return refuse();
    }
    uint16_t *replay = (uint16_t *)(void *)(al + ((size_t)w + 3) / 4 * 4);
    bool same = true;
    uint16_t *ops = (uint16_t *)(mem + h);
    size_t used = 0;   // words
    s_busy = true;
    for (int32_t y0 = 0; y0 < h; y0 += UC_BAND) {
        int32_t rows = h - y0 < UC_BAND ? h - y0 : UC_BAND;
        lv_area_t band = { a.x1, a.y1 + y0, a.x2, a.y1 + y0 + rows - 1 };
        shoot(host, b32, &band, LV_COLOR_FORMAT_ARGB8888, false);
        shoot(host, b16, &band, LV_COLOR_FORMAT_RGB565, false);
        shoot(host, bn, &band, LV_COLOR_FORMAT_RGB565, true);
        for (int32_t y = 0; y < rows && same; y++) {
            const uint8_t *s32 = b32->data + (size_t)y * b32->header.stride;
            uint16_t *s16 = (uint16_t *)(b16->data + (size_t)y * b16->header.stride);
            // solid: exactly what the screen's own RGB565 drawing gives. See-through: the pure
            // colour (ARGB8888 keeps it unmixed), mixed with what is behind when replayed
            for (int32_t x = 0; x < w; x++, s32 += 4) {
                al[x] = s32[3];
                if (s32[3] != 255) s16[x] = (uint16_t)(((s32[2] & 0xF8) << 8) | ((s32[1] & 0xFC) << 3) | (s32[0] >> 3));
            }
            mem[y0 + y] = (uint32_t)used;
            size_t words = uc_encode_line(s16, al, w, ops + used);
            // the proof: replayed onto a noisy background, the line must be exactly what LVGL
            // itself drew onto that background, but for a rounding step where two soft edges cross (a
            // tail under its bubble's corner). More than that, and the row keeps drawing itself
            for (int32_t x = 0; x < w; x++) replay[x] = noise(x, band.y1 + y);
            uc_draw_line(ops + used, replay, 0, w - 1);
            same = uc_same_line(replay, (const uint16_t *)(bn->data + (size_t)y * bn->header.stride), w);
            used += words;
        }
    }
    s_busy = false;
    lv_draw_buf_destroy(b32);
    lv_draw_buf_destroy(b16);
    lv_draw_buf_destroy(bn);
    heap_caps_free(al);
    if (!same) {
        heap_caps_free(mem);
        s_inexact++;
        s_bad[s_bad_n++ % UC_BAD] = (uc_bad_t){ row, sig };
        return false;
    }
    size_t bytes = head + used * 2;
    uint32_t *fit = heap_caps_realloc(mem, bytes, MALLOC_CAP_SPIRAM);
    if (fit) mem = fit;
    uc_row_t *r = NULL;
    if (make_room(list, row, bytes)) for (int i = 0; i < UC_ROWS && !r; i++) if (!s_row[i].row) r = &s_row[i];
    if (!r) {
        heap_caps_free(mem);
        return refuse();
    }
    memset(r, 0, sizeof(*r));
    r->list = list;
    r->host = host;
    r->sig = sig;
    r->bytes = bytes;
    r->line = mem;
    r->ops = (const uint16_t *)(mem + h);
    r->rel = (lv_area_t){ a.x1 - host->coords.x1, a.y1 - host->coords.y1, a.x2 - host->coords.x1, a.y2 - host->coords.y1 };
    s_bytes += bytes;
    r->row = row;
    lv_obj_add_event_cb(host, draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(host, delete_cb, LV_EVENT_DELETE, NULL);
    for (uint32_t i = 0; i < n; i++) lv_obj_set_style_opa_layered(lv_obj_get_child(host, i), LV_OPA_TRANSP, 0);
    lv_obj_invalidate(host);
    s_made++;
    s_make_ms += (uint32_t)((esp_timer_get_time() - t0) / 1000);
    return true;
}

// ---------------------------------------------------------------- every frame
static uc_pend_t *pend(lv_obj_t *row)
{
    uc_pend_t *free_slot = NULL;
    for (int i = 0; i < UC_PEND; i++) {
        if (s_pend[i].row == row) return &s_pend[i];
        if (!s_pend[i].row && !free_slot) free_slot = &s_pend[i];
    }
    if (free_slot) { free_slot->row = row; free_slot->since = 0; free_slot->sig = 0; }
    return free_slot;
}

static bool near_list(lv_obj_t *list, lv_obj_t *row)
{
    int32_t vh = lv_area_get_height(&list->coords);
    return row->coords.y2 >= list->coords.y1 - vh / 2 && row->coords.y1 <= list->coords.y2 + vh / 2;
}

static bool list_on(lv_obj_t *list)
{
    if (!s_off) return true;
    for (int i = 0; i < UC_LISTS; i++) if (s_list[i] == list) return s_list_on[i];
    return false;
}

static void check(bool in_frame)
{
    if (s_busy) return;
    int64_t now = esp_timer_get_time() / 1000 + 1;
    // a talk that begins, or a short heap: everything is given back (ui_cache_logic.h)
    static int64_t talk_since;
    extern bool talk_busy(void);
    size_t ps_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), int_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    s_talk = talk_busy();
    bool yield = uc_must_yield(uc_talk_begins(s_talk, now, &talk_since), ps_free, int_free), off = yield;
    if (yield != s_yield) {
        s_yield = yield;
        ESP_LOGI("ui_cache", "%s: PSRAM free %u KB (largest %u KB), internal free %u KB (lowest %u KB); %u KB of pictures",
                 yield ? (talk_since ? "giving the pictures back (a talk)" : "giving the pictures back (memory short)") : "pictures allowed again",
                 (unsigned)(ps_free / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(int_free / 1024),
                 (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(s_bytes / 1024));
    }
    // 1. pictures whose row changed (those on or near the screen: the others are not drawn,
    //    and are looked at again before they are), and pictures of lists long off screen
    for (int i = 0; i < UC_ROWS; i++) {
        uc_row_t *r = &s_row[i];
        if (!r->row) continue;
        uint32_t sig;
        if (off || !list_on(r->list)) { drop(r, true); continue; }
        if (!lv_obj_is_visible(r->list)) {
            if (!r->hidden_since) r->hidden_since = now;
            else if (now - r->hidden_since > UC_HIDDEN_MS) drop(r, true);
            continue;
        }
        r->hidden_since = 0;
        if (!near_list(r->list, r->row)) continue;
        if (find_host(r->row) != r->host || !row_sig(r->host, true, &sig) || sig != r->sig) drop(r, true);
    }
    if (off) return;
    // 2. rows that have settled: one picture at a time
    bool made = false, may = !in_frame || now - s_last_make >= UC_GAP_MS;
    for (int li = 0; li < UC_LISTS && !made; li++) {
        lv_obj_t *list = s_list[li];
        if (!list || !list_on(list) || !lv_obj_is_visible(list)) continue;
        const int32_t at = list->coords.y1 - lv_obj_get_scroll_y(list);
        if (list->coords.x1 != s_list_x[li] || at != s_list_y[li]) s_list_at[li] = now;
        s_list_x[li] = list->coords.x1;
        s_list_y[li] = at;
        const bool paged = now - s_list_at[li] < UC_STILL_MS;   // swiped, scrolled or slid in: no pictures made meanwhile
        lv_area_t v = list->coords;
        uint32_t n = lv_obj_get_child_count(list);
        // on screen first, then just off it; the rest (pass 2) only between frames, nearest first
        for (int pass = 0; pass < 3 && !made; pass++) {
            if (pass == 2 && (in_frame || s_full || paged)) break;
            lv_obj_t *best = NULL;
            int32_t best_d = INT32_MAX;
            for (uint32_t i = 0; i < n && !made; i++) {
                lv_obj_t *row = lv_obj_get_child(list, i);
                if (lv_obj_has_flag(row, LV_OBJ_FLAG_HIDDEN)) continue;
                bool on = row->coords.y2 >= v.y1 && row->coords.y1 <= v.y2;
                bool near = near_list(list, row);
                if (pass == 0 ? !on : pass == 1 ? (on || !near) : near) continue;
                if (find(row)) continue;
                if (pass == 2) {
                    int32_t d = dist(list, row);
                    for (int b = 0; b < UC_BAD; b++) if (s_bad[b].row == row) d = INT32_MAX;   // (not exact before: left to pass 1)
                    // a row that can never be pictured (a title with a marquee, a bare label) is
                    // passed over: it used to be picked as the nearest, fail, and stop every row
                    // behind it from being pictured ahead of the scroll
                    uint32_t fsig;
                    if (d < best_d && row_sig(find_host(row), false, &fsig)) { best_d = d; best = row; }
                    continue;
                }
                uint32_t sig;
                uc_pend_t *p = pend(row);
                if (!p) continue;
                lv_obj_t *host = find_host(row);
                if (!row_sig(host, false, &sig) || is_bad(row, sig)) { p->row = NULL; continue; }
                if (!p->since || p->sig != sig) { p->sig = sig; p->since = now; }
                if (may && !paged && now >= p->since + UC_SETTLE_MS) {
                    made = make(list, row, host, sig);
                    if (made) p->row = NULL;
                    else p->since = now + 2000;   // no room, or too big: not again for a while
                    may = false;
                }
            }
            if (pass == 2 && best) {
                uint32_t sig;
                lv_obj_t *host = find_host(best);
                if (row_sig(host, false, &sig)) made = make(list, best, host, sig);
            }
        }
    }
    if (made) s_last_make = now;
    // 3. forget watched rows that are gone or far (their slot is needed by others)
    for (int i = 0; i < UC_PEND; i++) {
        lv_obj_t *row = s_pend[i].row;
        if (!row) continue;
        bool alive = false;
        for (int li = 0; li < UC_LISTS && !alive; li++) {
            lv_obj_t *list = s_list[li];
            if (!list || !lv_obj_is_visible(list)) continue;
            uint32_t n = lv_obj_get_child_count(list);
            bool member = false;   // looked up, not followed: a deleted row's pointer is never read
            for (uint32_t k = 0; k < n && !member; k++) member = lv_obj_get_child(list, k) == row;
            if (member) alive = near_list(list, row);
        }
        if (!alive) s_pend[i].row = NULL;
    }
}

static void refr_start_cb(lv_event_t *e) { (void)e; check(true); }
static void tick_cb(lv_timer_t *t) { (void)t; check(false); }
static void list_delete_cb(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_current_target(e);
    for (int i = 0; i < UC_ROWS; i++) if (s_row[i].row && s_row[i].list == list) drop(&s_row[i], false);
    for (int i = 0; i < UC_LISTS; i++) if (s_list[i] == list) s_list[i] = NULL;
    memset(s_pend, 0, sizeof(s_pend));
}

void ui_cache_list(lv_obj_t *list)
{
    if (!list) return;
    for (int i = 0; i < UC_LISTS; i++) if (s_list[i] == list) return;
    for (int i = 0; i < UC_LISTS; i++) {
        if (s_list[i]) continue;
        s_list[i] = list;
        lv_obj_add_event_cb(list, list_delete_cb, LV_EVENT_DELETE, NULL);
        if (!s_hooked) {
            s_hooked = true;
            lv_display_add_event_cb(lv_obj_get_display(list), refr_start_cb, LV_EVENT_REFR_START, NULL);
            lv_timer_create(tick_cb, 200, NULL);
        }
        return;
    }
}

#if CONFIG_PUFFS_PERF_SERIAL
// Measurement build: one line per row on screen in every cached list, pictured or why not.
void ui_cache_why(void)
{
    int pic = 0, plain = 0;
    for (int li = 0; li < UC_LISTS; li++) {
        lv_obj_t *list = s_list[li];
        if (!list || !lv_obj_is_visible(list)) continue;
        uint32_t n = lv_obj_get_child_count(list);
        for (uint32_t i = 0; i < n; i++) {
            lv_obj_t *row = lv_obj_get_child(list, i);
            if (lv_obj_has_flag(row, LV_OBJ_FLAG_HIDDEN)) continue;
            if (row->coords.y2 < list->coords.y1 || row->coords.y1 > list->coords.y2) continue;
            lv_obj_t *host = find_host(row);
            uint32_t sig = 0;
            const char *why;
            char buf[72];
            if (find(row)) { pic++; continue; }
            plain++;
            if (!row_sig(host, false, &sig)) why = s_why;
            else if (is_bad(row, sig)) why = "its picture was not pixel-exact (proof failed)";
            else {
                lv_area_t a = { INT32_MAX / 2, INT32_MAX / 2, INT32_MIN / 2, INT32_MIN / 2 };
                int left = UC_OBJS;
                uint32_t hn = lv_obj_get_child_count(host);
                for (uint32_t k = 0; k < hn; k++) grow(lv_obj_get_child(host, k), &a, &left);
                int32_t w = lv_area_get_width(&a), h = lv_area_get_height(&a);
                if (w * h > UC_MAX_PX) { snprintf(buf, sizeof(buf), "too big for a picture: %d x %d (limit %d pixels)", (int)w, (int)h, UC_MAX_PX); why = buf; }
                else why = s_off ? "the cache is switched off" : "picturable, no picture yet (settling, dropped, or no room)";
            }
            printf("PROF>rowwhy list %d row %u y %d h %d: %s\n", li, (unsigned)i, (int)row->coords.y1, (int)lv_obj_get_height(row), why);
        }
    }
    printf("PROF>rowwhy on screen: %d pictured, %d drawn normally; made %u, dropped %u, refused %u, not exact %u, slow draws %u\n",
           pic, plain, (unsigned)s_made, (unsigned)s_dropped, (unsigned)s_refused, (unsigned)s_inexact, (unsigned)s_slow_draws);
}
#endif

void ui_cache_enable(bool on) { s_off = !on; }
void ui_cache_only(lv_obj_t *list, bool on) { for (int i = 0; i < UC_LISTS; i++) if (list && s_list[i] == list) s_list_on[i] = on; }

void ui_cache_stats(uint32_t *rows, uint32_t *kb, uint32_t *made, uint32_t *dropped, uint32_t *refused, uint32_t *make_ms)
{
    uint32_t n = 0;
    for (int i = 0; i < UC_ROWS; i++) n += s_row[i].row != NULL;
    *rows = n;
    *kb = (uint32_t)(s_bytes / 1024);
    *made = s_made;
    *dropped = s_dropped;
    *refused = s_refused + s_slow_draws * 1000 + s_inexact * 1000000;
    *make_ms = s_make_ms;
}
