// The drawer's icons and the sleep z's, inflated from icons_z.c only while they show (icons_inflate.h)
#include "icons_inflate.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "miniz.h"   // the ROM's tinfl (esp32s3.rom.ld: tinfl_decompress)
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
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
lv_image_dsc_t icon_chat, icon_pals, icon_settings, icon_music, icon_cameras, icon_guide, icon_gallery, icon_notes;
static lv_image_dsc_t *const s_dsc[IZ_ICON_N] = {   // icons_z.h's order
    [IZ_CHAT] = &icon_chat, [IZ_PALS] = &icon_pals, [IZ_SETTINGS] = &icon_settings, [IZ_MUSIC] = &icon_music,
    [IZ_CAMERAS] = &icon_cameras, [IZ_GUIDE] = &icon_guide, [IZ_GALLERY] = &icon_gallery, [IZ_NOTES] = &icon_notes,
};
#define DI_BYTES ((size_t)IZ_ICON_N * IZ_ICON_BYTES)   // 240 KB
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

// ------------------------------------------------------------------ the sleep z's
static uint8_t *s_zpx;
static unsigned s_zwho;
const uint8_t *zzz_px(int i)
{
    if (!s_zpx || i < 0 || i >= IZ_ZZZ_N) return NULL;
    size_t off = 0;
    for (int k = 0; k < i; k++) off += iz_zzz[k].len;
    return s_zpx + off;
}
const uint8_t *zzz_use(unsigned who, bool on)
{
    if (!on) {
        s_zwho &= ~who;
        if (!s_zwho && s_zpx) { heap_caps_free(s_zpx); s_zpx = NULL; }
        return NULL;
    }
    if (!s_zpx) {
        int64_t t0 = esp_timer_get_time();
        uint8_t *p = psram_malloc_if_room(IZ_ZZZ_BYTES, PSRAM_ROOM_SPARE);
        bool ok = p != NULL;
        for (int i = 0, off = 0; ok && i < IZ_ZZZ_N; off += iz_zzz[i].len, i++) ok = iz_inflate(&iz_zzz[i], p + off);
        if (!ok) {
            heap_caps_free(p);
            use_log("zzz: no room to inflate (%u KB; PSRAM largest %u KB): plain z's", (unsigned)(IZ_ZZZ_BYTES / 1024),
                    (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            return NULL;
        }
        s_zpx = p;
        use_log("zzz: inflated in %d ms", (int)((esp_timer_get_time() - t0) / 1000));
    }
    s_zwho |= who;
    return s_zpx;
}
