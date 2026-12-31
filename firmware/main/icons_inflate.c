// The drawer's icons and the sleep z's, inflated from icons_z.c only while they show (icons_inflate.h)
#include "icons_inflate.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "miniz.h"   // the ROM's tinfl (esp32s3.rom.ld: tinfl_decompress)
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "bigbuf.h"
#include "bigbuf_logic.h"   // BB_MIN
#include "psram_top.h"
#include "sprites.h"
#include "arena.h"   // arena_lend: the face's frame blocks lent while an app covers home (logged)
#include "use_log.h"

bool iz_inflate(const iz_blob_t *b, uint8_t *out)
{
    // the decompressor's tables (~11 KB) in PSRAM for the one stream: never on the caller's stack
    tinfl_decompressor *r = psram_malloc_if_room(sizeof(*r), PSRAM_ROOM_SPARE);
    if (!r) return false;
    tinfl_init(r);
    size_t in = b->zlen, outn = b->len;
    tinfl_status st = tinfl_decompress(r, b->z, &in, out, out, &outn, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    heap_caps_free(r);
    return st == TINFL_STATUS_DONE && outn == b->len;
}

// ------------------------------------------------------------------ the drawer's icons
// zeroed, in PSRAM (extram.lf: this file's statics), not initialised data in internal RAM: headers made at the first begin
lv_image_dsc_t icon_chat, icon_pals, icon_settings, icon_music, icon_cameras, icon_guide, icon_gallery, icon_notes, icon_force, icon_alerts;
static lv_image_dsc_t *const s_dsc[IZ_ICON_N] = {   // icons_z.h's order
    [IZ_CHAT] = &icon_chat, [IZ_PALS] = &icon_pals, [IZ_SETTINGS] = &icon_settings, [IZ_MUSIC] = &icon_music,
    [IZ_CAMERAS] = &icon_cameras, [IZ_GUIDE] = &icon_guide, [IZ_GALLERY] = &icon_gallery, [IZ_NOTES] = &icon_notes,
    [IZ_FORCE] = &icon_force, [IZ_ALERTS] = &icon_alerts,
};
#define DI_BYTES ((size_t)IZ_ICON_N * IZ_ICON_BYTES)   // 300 KB
enum { DI_NONE, DI_FRAME, DI_PSRAM, DI_PAL };          // where the buffer came from
static const char *const DI_WHERE[] = { "nothing", "a free frame block", "PSRAM", "the pal's frame block" };
static uint8_t *s_buf;
static int s_from, s_n;           // s_from: DI_*; s_n: icons in
static bool s_on, s_lent, s_bad;  // begin .. end; the pal's frames asked for; a stream failed
static int64_t s_t0;
static int s_ms;                  // time spent inflating this open

static int idx(const lv_image_dsc_t *d)
{
    for (int i = 0; i < IZ_ICON_N; i++) if (s_dsc[i] == d) return i;
    return -1;
}
bool drawer_icon_ready(const lv_image_dsc_t *d) { return d && d->data; }
uint32_t drawer_icon_tint(const lv_image_dsc_t *d) { int i = idx(d); return i < 0 ? 0x48484A : iz_icon_tint[i]; }
bool drawer_icons_held(void) { return s_on; }
int drawer_icon_index(const lv_image_dsc_t *d) { return idx(d); }

// ---- drawn by rows (28 Dec). Each is a solid disc with a soft edge, 8 of them on the glass in every frame of the
// drawer's slide and scroll. LVGL blended all 10,000 pixels of each one by one; here a row's solid middle is one copy and
// only its edge is blended, with LVGL's own mix: the same pixels (test_drawer_icon_rows.py).
typedef struct { uint8_t a, b, c, d; } span_t;   // a row: clear before a, solid b .. c-1, clear from d
static span_t s_span[IZ_ICON_N][IZ_ICON_H];
static lv_draw_unit_t *s_unit;
static void spans_make(int i, const uint8_t *px)   // once, as it is inflated
{
    const uint8_t *al = px + IZ_ICON_W * IZ_ICON_H * 2;
    for (int y = 0; y < IZ_ICON_H; y++, al += IZ_ICON_W) {
        int a = 0, b, c, d = IZ_ICON_W;
        while (a < d && !al[a]) a++;
        while (d > a && !al[d - 1]) d--;
        for (b = a; b < d && al[b] != 255; b++) { }
        for (c = b; c < d && al[c] == 255; c++) { }
        s_span[i][y] = (span_t){ (uint8_t)a, (uint8_t)b, (uint8_t)c, (uint8_t)d };
    }
}
// Only an icon as it is: its own size, opaque, not turned, tinted or masked, on the strip. Pressed, wiggling, see-through: LVGL's
static int icon_task(const lv_draw_task_t *t)
{
    if (t->type != LV_DRAW_TASK_TYPE_IMAGE) return -1;
    const lv_draw_image_dsc_t *d = t->draw_dsc;
    int i = d->header.cf == LV_COLOR_FORMAT_RGB565A8 ? idx(d->src) : -1;
    if (i < 0 || !s_dsc[i]->data || t->target_layer->color_format != LV_COLOR_FORMAT_RGB565) return -1;
    if (d->opa < LV_OPA_MAX || d->scale_x != LV_SCALE_NONE || d->scale_y != LV_SCALE_NONE || d->rotation || d->skew_x ||
        d->skew_y || d->clip_radius || d->tile || d->recolor_opa > LV_OPA_MIN || d->colorkey || d->bitmap_mask_src ||
        d->blend_mode != LV_BLEND_MODE_NORMAL) return -1;
    return lv_area_get_width(&t->area) == IZ_ICON_W && lv_area_get_height(&t->area) == IZ_ICON_H ? i : -1;
}
static int32_t icon_evaluate(lv_draw_unit_t *u, lv_draw_task_t *t)
{
    if (icon_task(t) < 0) return 0;
    t->preferred_draw_unit_id = (uint8_t)u->idx;
    t->preference_score = 0;
    return 0;
}
static void icon_run(const lv_draw_task_t *t, int i)
{
    lv_layer_t *l = t->target_layer;
    lv_area_t c;
    if (!l->draw_buf || !lv_area_intersect(&c, &t->area, &t->clip_area) || !lv_area_intersect(&c, &c, &l->buf_area)) return;
    int x0 = c.x1 - t->area.x1, x1 = c.x2 - t->area.x1 + 1;
    for (int32_t y = c.y1; y <= c.y2; y++) {
        int r = y - t->area.y1;
        const uint16_t *src = (const uint16_t *)s_dsc[i]->data + r * IZ_ICON_W;
        const uint8_t *al = s_dsc[i]->data + IZ_ICON_W * IZ_ICON_H * 2 + r * IZ_ICON_W;
        uint16_t *dst = (uint16_t *)(l->draw_buf->data + (size_t)(y - l->buf_area.y1) * l->draw_buf->header.stride) + (t->area.x1 - l->buf_area.x1);
        const span_t *s = &s_span[i][r];
        int b = LV_CLAMP(x0, s->b, x1), e = LV_CLAMP(x0, s->c, x1);
        for (int x = LV_MAX(x0, s->a); x < b; x++) dst[x] = lv_color_16_16_mix(src[x], dst[x], al[x]);
        if (e > b) lv_memcpy(dst + b, src + b, (size_t)(e - b) * 2);
        for (int x = LV_MAX(e, b); x < LV_MIN(x1, s->d); x++) dst[x] = lv_color_16_16_mix(src[x], dst[x], al[x]);
    }
}
static int32_t icon_dispatch(lv_draw_unit_t *u, lv_layer_t *layer)   // the LVGL task, once what is under it is drawn
{
    int32_t n = 0;
    lv_draw_task_t *t = NULL;
    while ((t = lv_draw_get_next_available_task(layer, t, (uint8_t)u->idx))) {
        int i = icon_task(t);
        if (i < 0) continue;
        t->state = LV_DRAW_TASK_STATE_IN_PROGRESS;
        t->draw_unit = u;
        icon_run(t, i);
        t->state = LV_DRAW_TASK_STATE_FINISHED;
        n++;
    }
    if (!n) return LV_DRAW_UNIT_IDLE;
    lv_draw_dispatch_request();
    return n;
}
static void icon_unit_init(void)
{
    if (s_unit) return;
    s_unit = lv_draw_create_unit(sizeof(lv_draw_unit_t));
    s_unit->name = "ICONS";
    s_unit->evaluate_cb = icon_evaluate;
    s_unit->dispatch_cb = icon_dispatch;
}

// A frame block if one is free (BB_MIN asks take one first), else PSRAM with its spare kept: never a failed ask
static uint8_t *take(int *from)
{
    uint8_t *p = NULL;
    if (bigbuf_fixed_free() > 0 && (p = bigbuf_get_if_room(BB_MIN, PSRAM_ROOM_SPARE)) != NULL && bigbuf_cap(p) >= DI_BYTES) {
        *from = DI_FRAME;
        return p;
    }
    if (p) bigbuf_put(p);   // (not a frame block after all)
    if ((p = psram_malloc_if_room(DI_BYTES, 64 * 1024)) != NULL) { *from = DI_PSRAM; return p; }
    return NULL;
}
bool drawer_icons_begin(void)
{
    if (s_on) return s_buf != NULL;
    for (int i = 0; i < IZ_ICON_N && !s_dsc[i]->header.magic; i++)
        *s_dsc[i] = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = IZ_ICON_W,
                                                  .h = IZ_ICON_H, .stride = IZ_ICON_W * 2 }, .data_size = IZ_ICON_BYTES };
    icon_unit_init();
    s_on = true;
    s_n = s_ms = 0;
    s_bad = false;
    s_t0 = esp_timer_get_time();
    s_buf = take(&s_from);
    if (!s_buf) {   // the pal is under the drawer: its frames, as the wiggle's tilts take them (plain tiles meanwhile)
        s_from = DI_NONE;
        s_lent = true;
        arena_lend(SPR_LEND_ICONS, true);
    }
    return s_buf != NULL;
}
bool drawer_icons_step(const int16_t *icon_top, int page_px, int budget_us)
{
    if (!s_on || s_bad) return false;
    if (!s_buf) {   // waiting for the pal's frames
        if (!s_lent || bigbuf_fixed_free() <= 0) return false;
        uint8_t *p = bigbuf_get_if_room(BB_MIN, PSRAM_ROOM_SPARE);
        if (!p) return false;
        if (bigbuf_cap(p) < DI_BYTES) { bigbuf_put(p); return false; }
        s_buf = p;
        s_from = DI_PAL;
    }
    if (s_n == IZ_ICON_N) return true;
    int64_t t0 = esp_timer_get_time();
    for (;;) {
        // the next one: any still out whose row shows (or nearly) first, else the highest still out
        int pick = -1;
        for (int i = 0; i < IZ_ICON_N; i++) {
            if (s_dsc[i]->data) continue;
            if (pick < 0 || (icon_top && icon_top[i] < icon_top[pick])) pick = i;
        }
        if (pick < 0) break;
        bool must = !icon_top || icon_top[pick] < page_px;
        if (!must && esp_timer_get_time() - t0 >= budget_us) break;
        uint8_t *out = s_buf + (size_t)pick * IZ_ICON_BYTES;
        if (!iz_inflate(&iz_icon[pick], out)) {
            use_log("drawer icons: %d won't inflate: plain tiles", pick);
            s_bad = true;
            break;
        }
        spans_make(pick, out);
        lv_image_cache_drop(s_dsc[pick]);
        s_dsc[pick]->data = out;
        s_n++;
    }
    s_ms += (int)((esp_timer_get_time() - t0) / 1000);
    return s_n == IZ_ICON_N;
}
void drawer_icons_end(void)
{
    if (!s_on) return;
    s_on = false;
    for (int i = 0; i < IZ_ICON_N; i++) {   // nothing points into the buffer once it's gone
        lv_image_cache_drop(s_dsc[i]);
        s_dsc[i]->data = NULL;
    }
    use_log("drawer icons: inflated %d in %d ms into %s%s (open %d ms)", s_n, s_ms, DI_WHERE[s_from],
            s_n < IZ_ICON_N ? ", the rest plain tiles" : "", (int)((esp_timer_get_time() - s_t0) / 1000));
    if (s_from == DI_PSRAM) heap_caps_free(s_buf);
    else if (s_buf) bigbuf_put(s_buf);
    s_buf = NULL;
    s_n = 0;
    s_from = DI_NONE;
    if (s_lent) { s_lent = false; arena_lend(SPR_LEND_ICONS, false); }   // after its block is back
}
