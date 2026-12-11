// The weather card in the shared chat (owner, 10 Dec): Puffs answers a weather
// question with this instead of a white bubble. Full screen width (the round
// glass clips the corners), a slate-blue gradient, white text: city, the big
// temperature, condition, high/low, an hourly row that pages sideways five
// hours at a time (up to 24), and the next five days with low-to-high bars.
//
// The Mac sends it as JSON (frame 'F'), already formatted:
//   {"city":"Springfield","temp":44,"cond":"Light Rain","kind":"rain","hi":47,"lo":39,
//    "hourly":[{"t":"Now","k":"rain","v":44}, ...],
//    "daily":[{"d":"Today","k":"rain","lo":39,"hi":47}, ...]}
// Missing parts are left out of the card (no hourly row without "hourly").
//
// The icons are our own simple glyphs (sun, moon, partly cloudy by day and by
// night, cloud, fog, drizzle, rain, heavy rain, sleet, snow, storm, wind),
// drawn once into PSRAM with 4x4 supersampling.

#include <math.h>
#include <string.h>
#include <stdio.h>
#include "lvgl.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "weather_card.h"

LV_FONT_DECLARE(inter_regular_80_num);   // digits, minus and degree only
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_regular_26);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_semibold_16);

static const char *TAG = "weather";

#define CARD_W      466
#define CONTENT_W   424          // wide: near the top and bottom the round glass clips the ends (owner likes that)
#define ICON        34
#define HOURS_PAGE  5
#define C_TOP       0x4B6D93
#define C_BOTTOM    0x2D4664
#define C_INK       0xFFFFFF
#define C_DIM       0xC4D2E4     // labels, lows
#define C_LINE      0xFFFFFF     // dividers at 25%
#define C_BAR_TRACK 0x22364F
#define C_BAR_COLD  0x5AC8FA
#define C_BAR_WARM  0xFFD60A

// The icon set (owner, 10 Dec): every weather type, one simple style
enum { IC_SUN, IC_MOON, IC_PARTLY, IC_PARTLY_NIGHT, IC_CLOUD, IC_FOG, IC_DRIZZLE, IC_RAIN, IC_HEAVY_RAIN,
       IC_SLEET, IC_SNOW, IC_STORM, IC_WIND, IC_COUNT };
static const char *const ICON_NAME[IC_COUNT] = {
    "sun", "moon", "partly", "partly_night", "cloud", "fog", "drizzle", "rain", "heavy_rain",
    "sleet", "snow", "storm", "wind",
};
static lv_image_dsc_t s_icon[IC_COUNT];

// ------------------------------------------------------------ icon drawing

static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline bool in_circle(float x, float y, float cx, float cy, float r)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}
// a stroke with round ends, from (ax,ay) to (bx,by), half-width w
static bool in_capsule(float x, float y, float ax, float ay, float bx, float by, float w)
{
    float dx = bx - ax, dy = by - ay;
    float t = clampf(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy + 1e-6f), 0, 1);
    return in_circle(x, y, ax + t * dx, ay + t * dy, w);
}
// the right half of a ring: the curl at the end of a wind line
static bool in_curl(float x, float y, float cx, float cy, float r, float w)
{
    float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy));
    return x >= cx - 0.01f && fabsf(d - r) <= w;
}
static bool in_cloud(float x, float y, float ox, float oy, float s)
{
    x = (x - ox) / s; y = (y - oy) / s;
    return in_circle(x, y, 0.36f, 0.56f, 0.17f) || in_circle(x, y, 0.56f, 0.46f, 0.22f) ||
           in_circle(x, y, 0.74f, 0.60f, 0.13f) || in_capsule(x, y, 0.34f, 0.63f, 0.76f, 0.63f, 0.10f);
}
static bool in_sun(float x, float y, float cx, float cy, float r)
{
    if (in_circle(x, y, cx, cy, r)) return true;
    for (int i = 0; i < 8; i++) {
        float a = i * (float)M_PI / 4, c = cosf(a), s = sinf(a);
        if (in_capsule(x, y, cx + c * r * 1.45f, cy + s * r * 1.45f, cx + c * r * 1.95f, cy + s * r * 1.95f, r * 0.16f))
            return true;
    }
    return false;
}
static bool in_moon(float x, float y, float cx, float cy, float r)
{
    return in_circle(x, y, cx, cy, r) && !in_circle(x, y, cx + r * 0.5f, cy - r * 0.38f, r * 0.85f);
}

#define SUN   0xFFD23F
#define MOON  0xE6EBF5
#define CLOUD 0xF4F7FB
#define RAIN  0x7CC4FF
#define SNOWC 0xFFFFFF
#define FOGC  0xDDE5EF
#define WINDC 0xDDE7F3

// The colour at (x, y) in 0..1 icon space, front layer first; false = clear
static bool icon_px(int kind, float x, float y, uint32_t *c)
{
#define HIT(col) do { *c = (col); return true; } while (0)
    switch (kind) {
    case IC_SUN:
        if (in_sun(x, y, 0.5f, 0.5f, 0.22f)) HIT(SUN);
        return false;
    case IC_MOON:
        if (in_moon(x, y, 0.5f, 0.52f, 0.30f)) HIT(MOON);
        return false;
    case IC_CLOUD:
        if (in_cloud(x, y, 0, 0.02f, 1)) HIT(CLOUD);
        return false;
    case IC_PARTLY:
    case IC_PARTLY_NIGHT:
        if (in_cloud(x, y, 0.08f, 0.10f, 0.92f)) HIT(CLOUD);
        if (kind == IC_PARTLY ? in_sun(x, y, 0.36f, 0.36f, 0.16f) : in_moon(x, y, 0.36f, 0.34f, 0.22f))
            HIT(kind == IC_PARTLY ? SUN : MOON);
        return false;
    case IC_FOG:
        for (int i = 0; i < 3; i++) {
            float yy = 0.34f + i * 0.16f, x0 = i == 1 ? 0.14f : 0.22f, x1 = i == 1 ? 0.78f : 0.86f;
            if (in_capsule(x, y, x0, yy, x1, yy, 0.05f)) HIT(FOGC);
        }
        return false;
    case IC_WIND:
        if (in_capsule(x, y, 0.12f, 0.40f, 0.62f, 0.40f, 0.045f) || in_curl(x, y, 0.62f, 0.30f, 0.10f, 0.045f)) HIT(WINDC);
        if (in_capsule(x, y, 0.12f, 0.56f, 0.78f, 0.56f, 0.045f)) HIT(WINDC);
        if (in_capsule(x, y, 0.22f, 0.72f, 0.56f, 0.72f, 0.045f) || in_curl(x, y, 0.56f, 0.82f, 0.10f, 0.045f)) HIT(WINDC);
        return false;
    default:   // a cloud with something under it
        if (in_cloud(x, y, 0, -0.14f, 1)) HIT(CLOUD);
        switch (kind) {
        case IC_DRIZZLE:
            for (int i = 0; i < 3; i++) {
                float bx = 0.36f + i * 0.17f;
                if (in_capsule(x, y, bx, 0.72f, bx - 0.03f, 0.80f, 0.035f)) HIT(RAIN);
            }
            break;
        case IC_RAIN:
            for (int i = 0; i < 3; i++) {
                float bx = 0.36f + i * 0.17f;
                if (in_capsule(x, y, bx, 0.70f, bx - 0.06f, 0.88f, 0.04f)) HIT(RAIN);
            }
            break;
        case IC_HEAVY_RAIN:
            for (int i = 0; i < 4; i++) {
                float bx = 0.30f + i * 0.14f;
                if (in_capsule(x, y, bx, 0.68f, bx - 0.08f, 0.94f, 0.045f)) HIT(RAIN);
            }
            break;
        case IC_SLEET:
            if (in_capsule(x, y, 0.36f, 0.70f, 0.30f, 0.88f, 0.04f) || in_capsule(x, y, 0.70f, 0.70f, 0.64f, 0.88f, 0.04f)) HIT(RAIN);
            if (in_circle(x, y, 0.51f, 0.82f, 0.055f)) HIT(SNOWC);
            break;
        case IC_SNOW:
            for (int i = 0; i < 3; i++)
                if (in_circle(x, y, 0.34f + i * 0.17f, 0.78f + (i == 1 ? 0.08f : 0), 0.055f)) HIT(SNOWC);
            break;
        case IC_STORM:
            if (in_capsule(x, y, 0.56f, 0.62f, 0.46f, 0.78f, 0.045f) || in_capsule(x, y, 0.46f, 0.78f, 0.58f, 0.78f, 0.045f) ||
                in_capsule(x, y, 0.58f, 0.78f, 0.48f, 0.95f, 0.045f)) HIT(SUN);
            break;
        }
        return false;
    }
#undef HIT
}

static void icons_make(void)
{
    if (s_icon[0].data) return;
    for (int k = 0; k < IC_COUNT; k++) {
        uint8_t *px = heap_caps_malloc(ICON * ICON * 4, MALLOC_CAP_SPIRAM);
        if (!px) return;
        for (int y = 0; y < ICON; y++)
            for (int x = 0; x < ICON; x++) {
                int hits = 0;
                uint32_t r = 0, g = 0, b = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) {
                        uint32_t c;
                        if (icon_px(k, (x + (sx + 0.5f) / 4) / ICON, (y + (sy + 0.5f) / 4) / ICON, &c)) {
                            hits++;
                            r += c >> 16; g += (c >> 8) & 0xFF; b += c & 0xFF;
                        }
                    }
                uint8_t *p = px + (y * ICON + x) * 4;   // B G R A
                if (hits) { p[0] = b / hits; p[1] = g / hits; p[2] = r / hits; }
                else p[0] = p[1] = p[2] = 0;
                p[3] = hits * 255 / 16;
            }
        s_icon[k] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = ICON, .h = ICON, .stride = ICON * 4 },
            .data_size = ICON * ICON * 4, .data = px,
        };
    }
}

static int icon_of(const char *kind)
{
    if (kind)
        for (int i = 0; i < IC_COUNT; i++)
            if (!strcmp(kind, ICON_NAME[i])) return i;
    return IC_CLOUD;
}

// ------------------------------------------------------------ building blocks

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *f, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}
static lv_obj_t *icon(lv_obj_t *parent, const char *kind)
{
    lv_obj_t *im = lv_image_create(parent);
    if (s_icon[0].data) lv_image_set_src(im, &s_icon[icon_of(kind)]);
    lv_obj_set_size(im, ICON, ICON);
    return im;
}
static void divider(lv_obj_t *col)
{
    lv_obj_t *d = plain(col);
    lv_obj_set_size(d, CONTENT_W, 1);
    lv_obj_set_style_bg_color(d, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_20, 0);
    lv_obj_set_style_margin_top(d, 12, 0);
    lv_obj_set_style_margin_bottom(d, 12, 0);
}
static void heading(lv_obj_t *col, const char *s)
{
    lv_obj_t *l = text(col, &inter_semibold_16, C_DIM, s);
    lv_obj_set_width(l, CONTENT_W);
    lv_obj_set_style_text_letter_space(l, 1, 0);
    lv_obj_set_style_margin_bottom(l, 8, 0);
}
static int num(const cJSON *o, const char *k, int dflt)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(v) ? (int)lroundf((float)v->valuedouble) : dflt;
}
static const char *str(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

// --------------------------------------------------------------- hourly row

static void dots_update(lv_obj_t *pager)
{
    lv_obj_t *dots = lv_obj_get_user_data(pager);
    if (!dots) return;
    int page = (lv_obj_get_scroll_x(pager) + CONTENT_W / 2) / CONTENT_W;
    for (uint32_t i = 0; i < lv_obj_get_child_count(dots); i++)
        lv_obj_set_style_bg_opa(lv_obj_get_child(dots, i), (int)i == page ? LV_OPA_COVER : LV_OPA_40, 0);
}
static void pager_cb(lv_event_t *e) { dots_update(lv_event_get_target(e)); }

static void hourly(lv_obj_t *col, const cJSON *hours)
{
    int n = cJSON_GetArraySize(hours);
    if (n > 24) n = 24;
    if (n <= 0) return;
    int pages = (n + HOURS_PAGE - 1) / HOURS_PAGE;
    heading(col, "HOURLY");
    // pages side by side; a sideways swipe snaps to the next five hours, an
    // up/down drag goes on to the chat behind
    lv_obj_t *pager = plain(col);
    lv_obj_set_size(pager, CONTENT_W, LV_SIZE_CONTENT);
    lv_obj_add_flag(pager, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_ONE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_remove_flag(pager, LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_set_scroll_dir(pager, LV_DIR_HOR);
    lv_obj_set_scroll_snap_x(pager, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(pager, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(pager, LV_FLEX_FLOW_ROW);
    for (int p = 0; p < pages; p++) {
        lv_obj_t *page = plain(pager);
        lv_obj_add_flag(page, LV_OBJ_FLAG_SNAPPABLE);
        lv_obj_set_size(page, CONTENT_W, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(page, LV_FLEX_FLOW_ROW);
        for (int i = p * HOURS_PAGE; i < (p + 1) * HOURS_PAGE && i < n; i++) {
            const cJSON *h = cJSON_GetArrayItem(hours, i);
            lv_obj_t *cell = plain(page);
            lv_obj_set_size(cell, CONTENT_W / HOURS_PAGE, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_row(cell, 6, 0);
            const char *t = str(h, "t");
            text(cell, &inter_semibold_16, i == 0 ? C_INK : C_DIM, t ? t : "");
            icon(cell, str(h, "k"));
            char v[12];
            snprintf(v, sizeof(v), "%d\xC2\xB0", num(h, "v", 0));
            text(cell, &inter_regular_22, C_INK, v);
        }
    }
    if (pages > 1) {
        lv_obj_t *dots = plain(col);
        lv_obj_set_size(dots, CONTENT_W, 14);
        lv_obj_set_style_margin_top(dots, 8, 0);
        lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(dots, 8, 0);
        for (int p = 0; p < pages; p++) {
            lv_obj_t *d = plain(dots);
            lv_obj_set_size(d, 7, 7);
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(C_INK), 0);
            lv_obj_set_style_bg_opa(d, p ? LV_OPA_40 : LV_OPA_COVER, 0);
        }
        lv_obj_set_user_data(pager, dots);
        lv_obj_add_event_cb(pager, pager_cb, LV_EVENT_SCROLL_END, NULL);
    }
}

// ---------------------------------------------------------------- daily rows

static void daily(lv_obj_t *col, const cJSON *days)
{
    int n = cJSON_GetArraySize(days);
    if (n > 5) n = 5;
    if (n <= 0) return;
    int lo_all = 999, hi_all = -999;
    for (int i = 0; i < n; i++) {
        const cJSON *d = cJSON_GetArrayItem(days, i);
        int lo = num(d, "lo", 0), hi = num(d, "hi", 0);
        if (lo < lo_all) lo_all = lo;
        if (hi > hi_all) hi_all = hi;
    }
    int span = hi_all - lo_all > 0 ? hi_all - lo_all : 1;
    heading(col, n == 5 ? "NEXT 5 DAYS" : "NEXT DAYS");
    const int day_w = 92, temp_w = 56, bar_w = CONTENT_W - day_w - ICON - 2 * temp_w - 4 * 10;
    for (int i = 0; i < n; i++) {
        const cJSON *d = cJSON_GetArrayItem(days, i);
        lv_obj_t *row = plain(col);
        lv_obj_set_size(row, CONTENT_W, 48);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 10, 0);
        const char *name = str(d, "d");
        lv_obj_t *l = text(row, &inter_regular_22, C_INK, name ? name : "");
        lv_obj_set_width(l, day_w);
        icon(row, str(d, "k"));
        int lo = num(d, "lo", 0), hi = num(d, "hi", 0);
        char v[12];
        snprintf(v, sizeof(v), "%d\xC2\xB0", lo);
        l = text(row, &inter_regular_22, C_DIM, v);
        lv_obj_set_width(l, temp_w);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_t *track = plain(row);
        lv_obj_set_size(track, bar_w, 6);
        lv_obj_set_style_radius(track, 3, 0);
        lv_obj_set_style_bg_color(track, lv_color_hex(C_BAR_TRACK), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
        lv_obj_t *fill = plain(track);
        int x0 = (lo - lo_all) * bar_w / span, x1 = (hi - lo_all) * bar_w / span;
        if (x1 - x0 < 6) x1 = x0 + 6;
        if (x1 > bar_w) { x0 -= x1 - bar_w; x1 = bar_w; }
        lv_obj_set_pos(fill, x0, 0);
        lv_obj_set_size(fill, x1 - x0, 6);
        lv_obj_set_style_radius(fill, 3, 0);
        lv_obj_set_style_bg_color(fill, lv_color_hex(C_BAR_COLD), 0);
        lv_obj_set_style_bg_grad_color(fill, lv_color_hex(C_BAR_WARM), 0);
        lv_obj_set_style_bg_grad_dir(fill, LV_GRAD_DIR_HOR, 0);
        lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
        snprintf(v, sizeof(v), "%d\xC2\xB0", hi);
        l = text(row, &inter_regular_22, C_INK, v);
        lv_obj_set_width(l, temp_w);
    }
}

// ---------------------------------------------------------------- the card

lv_obj_t *weather_card_create(lv_obj_t *parent, const char *json)
{
    cJSON *w = cJSON_Parse(json);
    if (!w) {
        ESP_LOGW(TAG, "card: not JSON");
        return NULL;
    }
    icons_make();
    lv_obj_t *card = plain(parent);
    lv_obj_set_size(card, CARD_W, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(card, 36, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(C_TOP), 0);
    lv_obj_set_style_bg_grad_color(card, lv_color_hex(C_BOTTOM), 0);
    lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(card, 40, 0);
    lv_obj_set_style_pad_bottom(card, 52, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    const char *city = str(w, "city");
    if (city && *city) text(card, &inter_semibold_26, C_INK, city);
    const cJSON *temp = cJSON_GetObjectItem(w, "temp");
    if (cJSON_IsNumber(temp)) {
        char t[12];
        snprintf(t, sizeof(t), "%d\xC2\xB0", (int)lroundf((float)temp->valuedouble));
        lv_obj_t *l = text(card, &inter_regular_80_num, C_INK, t);
        lv_obj_set_style_margin_left(l, 24, 0);   // the degree sign hangs off the right, as in Weather
    }
    const char *cond = str(w, "cond");
    if (cond && *cond) text(card, &inter_regular_26, C_INK, cond);
    if (cJSON_GetObjectItem(w, "hi") && cJSON_GetObjectItem(w, "lo")) {
        char hl[32];
        snprintf(hl, sizeof(hl), "H %d\xC2\xB0  L %d\xC2\xB0", num(w, "hi", 0), num(w, "lo", 0));
        lv_obj_t *l = text(card, &inter_regular_26, C_INK, hl);
        lv_obj_set_style_margin_top(l, 2, 0);
    }
    const cJSON *hours = cJSON_GetObjectItem(w, "hourly"), *days = cJSON_GetObjectItem(w, "daily");
    if (cJSON_GetArraySize(hours) > 0) {
        divider(card);
        hourly(card, hours);
    }
    if (cJSON_GetArraySize(days) > 0) {
        divider(card);
        daily(card, days);
    }
    ESP_LOGI(TAG, "card: %s %s, %d hours, %d days", city ? city : "?", cond ? cond : "?",
             cJSON_GetArraySize(hours), cJSON_GetArraySize(days));
    cJSON_Delete(w);
    return card;
}
