// The weather card in the shared chat (owner, 10 Dec): Puffs answers a weather
// question with this instead of a white bubble.
//
// Glance layout (owner, 19 Dec: the old card was ~810 px tall, 1.7 screens): one
// line "City · condition", then a big icon, the temperature and today's high and
// low, then one panel with the next three days side by side. No hours, no paging,
// no captions, no bars, no gradient: about 28 objects and
// 280 px tall. Nothing on it moves after it arrives, and what it draws (the
// children's box, about 350 x 226 px) is under ui_cache's picture limit, so the
// chat draws it once and then only moves the picture while you scroll.
//
// A message bubble (owner, 22 Dec: "the new kind of like weather and drawing icon"): as wide as a Puffs text bubble
// can be (MEDIA_BUBBLE_W, as the drawings and camera clips), with a text bubble's corners (radius, from nav.c), left at
// the chat's column; its height follows what's on it (about 280 px). The days are 104 px each to fit inside it.
//
// Frosted (owner, 22 Dec 9:03 AM, option B of the mockup): the voice strip's glass, a smoky tint Messages' gradient
// shows through (no live blur: the tint only, as the strip), a 1 px white rim at 30%, white ink, the secondary words at
// 78% white. It was tuned over the weather skies (gone 22 Dec 12:00 PM, the look kept): over the brightest sky (sun)
// white text was 6.4:1 and the 78% words 4.7:1. Over the plain chat gradient (the pal's colours at 65%, so no channel
// above 0xA6) it reads better: white 8.4:1 and the 78% words 5.9:1 even over a 0xA6A6A6 grey, about 15:1 and 10:1 over
// the default purples. The rim is what sets it off the dark gradient (the tint alone is only 1.2-1.4:1 against it).
// The days sit under a thin line, no panel of their own.
//
// The Mac sends it as JSON (frame 'F'), already formatted:
//   {"city":"Springfield","temp":44,"cond":"Light Rain","kind":"rain","hi":47,"lo":39,
//    "daily":[{"d":"Today","k":"rain","lo":39,"hi":47}, ...]}
// Missing parts are left out of the card. "hourly" (older bridges) is ignored.
//
// The icons are our own simple glyphs (sun, moon, partly cloudy by day and by
// night, cloud, fog, drizzle, rain, heavy rain, sleet, snow, storm, wind),
// drawn into PSRAM with 4x4 supersampling the first time each one is needed.

#include <ctype.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "bsp/esp-bsp.h"
#include "lvgl.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "weather_card.h"
#include "cam_alert_logic.h"   // MEDIA_BUBBLE_W

LV_FONT_DECLARE(inter_regular_80_num);   // digits, minus and degree only
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_semibold_16);

static const char *TAG = "weather";

#define CARD_W      MEDIA_BUBBLE_W   // 366: a text bubble at its widest
#define CARD_PAD_H  17
#define CARD_IN     (CARD_W - 2 * CARD_PAD_H)   // 332: what fits inside it
#define ICON        34           // the days' icons
#define ICON_BIG    56           // the icon by the temperature
#define DAYS        3            // owner, 19 Dec: only the next three days
#define DAY_W       104          // one day's column
#define PANEL_PAD_H 10
#define PANEL_W     (DAYS * DAY_W + 2 * PANEL_PAD_H)   // 332: the card's inside, edge to edge
_Static_assert(PANEL_W <= CARD_IN, "the days fit inside the bubble");
#define C_INK       0xFFFFFF
#define OPA_DIM     200          // the secondary words (condition, lows, H/L, day names): white at 78%
#define OPA_RIM     77           // the 1 px rim: white at 30%
#define OPA_RULE    64           // the line over the days: white at 25%

// The icon set (owner, 10 Dec): every weather type, one simple style
enum { IC_SUN, IC_MOON, IC_PARTLY, IC_PARTLY_NIGHT, IC_CLOUD, IC_FOG, IC_DRIZZLE, IC_RAIN, IC_HEAVY_RAIN,
       IC_SLEET, IC_SNOW, IC_STORM, IC_WIND, IC_COUNT };
static const char *const ICON_NAME[IC_COUNT] = {
    "sun", "moon", "partly", "partly_night", "cloud", "fog", "drizzle", "rain", "heavy_rain",
    "sleet", "snow", "storm", "wind",
};
static lv_image_dsc_t s_icon[IC_COUNT], s_icon_big[IC_COUNT], s_icon_now[IC_COUNT];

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

// One icon at one size, made the first time it's needed and kept (a few KB each)
static const lv_image_dsc_t *icon_make(lv_image_dsc_t *d, int k, const int n)
{
    if (d->data) return d;
    uint8_t *px = heap_caps_malloc(n * n * 4, MALLOC_CAP_SPIRAM);
    if (!px) return NULL;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int hits = 0;
            uint32_t r = 0, g = 0, b = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    uint32_t c;
                    if (icon_px(k, (x + (sx + 0.5f) / 4) / n, (y + (sy + 0.5f) / 4) / n, &c)) {
                        hits++;
                        r += c >> 16; g += (c >> 8) & 0xFF; b += c & 0xFF;
                    }
                }
            uint8_t *p = px + (y * n + x) * 4;   // B G R A
            if (hits) { p[0] = b / hits; p[1] = g / hits; p[2] = r / hits; }
            else p[0] = p[1] = p[2] = 0;
            p[3] = hits * 255 / 16;
        }
    *d = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = n, .h = n, .stride = n * 4 },
        .data_size = n * n * 4, .data = px,
    };
    return d;
}
static const lv_image_dsc_t *icon_img(int k, bool big) { return icon_make(big ? &s_icon_big[k] : &s_icon[k], k, big ? ICON_BIG : ICON); }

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
static lv_obj_t *box(lv_obj_t *parent, lv_flex_flow_t flow, int gap)   // a content-sized flex box, centred
{
    lv_obj_t *o = plain(parent);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, flow);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (flow == LV_FLEX_FLOW_ROW) lv_obj_set_style_pad_column(o, gap, 0);
    else lv_obj_set_style_pad_row(o, gap, 0);
    return o;
}
static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *f, bool dim, const char *s)   // white, or white at 78%
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(C_INK), 0);
    if (dim) lv_obj_set_style_text_opa(l, OPA_DIM, 0);
    lv_label_set_text(l, s);
    return l;
}
static lv_obj_t *icon(lv_obj_t *parent, const char *kind, bool big)
{
    lv_obj_t *im = lv_image_create(parent);
    const lv_image_dsc_t *d = icon_img(icon_of(kind), big);
    if (d) lv_image_set_src(im, d);
    lv_obj_set_size(im, big ? ICON_BIG : ICON, big ? ICON_BIG : ICON);
    return im;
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

// ---------------------------------------------------------------- the days

// The next three days side by side under a thin line: name, icon, then the high (white) and low (78%)
static void days(lv_obj_t *card, const cJSON *list)
{
    int n = cJSON_GetArraySize(list);
    if (n > DAYS) n = DAYS;
    if (n <= 0) return;
    lv_obj_t *rule = plain(card);
    lv_obj_set_size(rule, CARD_IN, 1);
    lv_obj_set_style_bg_color(rule, lv_color_hex(C_INK), 0);
    lv_obj_set_style_bg_opa(rule, OPA_RULE, 0);
    lv_obj_set_style_margin_top(rule, 12, 0);
    lv_obj_t *p = plain(card);
    lv_obj_set_size(p, PANEL_W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(p, PANEL_PAD_H, 0);
    lv_obj_set_style_pad_top(p, 12, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    for (int i = 0; i < n; i++) {
        const cJSON *d = cJSON_GetArrayItem(list, i);
        lv_obj_t *col = box(p, LV_FLEX_FLOW_COLUMN, 6);
        lv_obj_set_width(col, DAY_W);
        const char *name = str(d, "d");
        text(col, &inter_semibold_16, true, name ? name : "");
        icon(col, str(d, "k"), false);
        lv_obj_t *t = box(col, LV_FLEX_FLOW_ROW, 6);
        char v[12];
        snprintf(v, sizeof(v), "%d\xC2\xB0", num(d, "hi", 0));
        text(t, &inter_semibold_22, false, v);
        snprintf(v, sizeof(v), "%d\xC2\xB0", num(d, "lo", 0));
        text(t, &inter_regular_22, true, v);
    }
}

// ---------------------------------------------------------------- the card

lv_obj_t *weather_card_create(lv_obj_t *parent, const char *json, int radius)
{
    cJSON *w = cJSON_Parse(json);
    if (!w) {
        ESP_LOGW(TAG, "card: not JSON");
        return NULL;
    }
    lv_obj_t *card = plain(parent);
    lv_obj_set_size(card, CARD_W, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(card, radius, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(WEATHER_CARD_TINT), 0);   // frosted: the gradient shows through
    lv_obj_set_style_bg_opa(card, WEATHER_CARD_TINT_A, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(C_INK), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_opa(card, OPA_RIM, 0);
    lv_obj_set_style_pad_hor(card, CARD_PAD_H, 0);
    lv_obj_set_style_pad_top(card, 20, 0);
    lv_obj_set_style_pad_bottom(card, CARD_PAD_H, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // "Springfield · Light rain": the condition in sentence case, dimmed
    const char *city = str(w, "city"), *cond = str(w, "cond");
    if ((city && *city) || (cond && *cond)) {
        lv_obj_t *top = box(card, LV_FLEX_FLOW_ROW, 0);
        int room = CARD_IN;   // a long name or condition ends in "..." inside the bubble, the city first in line
        if (city && *city) {
            lv_obj_t *l = text(top, &inter_semibold_22, false, city);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            lv_obj_set_style_max_width(l, CARD_IN * 2 / 3, 0);
            lv_point_t sz;
            lv_text_get_size(&sz, city, &inter_semibold_22, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            room -= sz.x < CARD_IN * 2 / 3 ? sz.x : CARD_IN * 2 / 3;
        }
        if (cond && *cond) {
            char c[64];
            snprintf(c, sizeof(c), "%s%s", city && *city ? "  \xC2\xB7  " : "", cond);
            for (char *q = c + (city && *city ? 6 : 0) + 1; *q; q++) *q = (char)tolower((unsigned char)*q);
            lv_obj_t *l = text(top, &inter_regular_22, true, c);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            lv_obj_set_style_max_width(l, room, 0);
        }
    }
    // the big icon, the temperature, and today's high over its low
    const cJSON *temp = cJSON_GetObjectItem(w, "temp");
    bool hl = cJSON_GetObjectItem(w, "hi") && cJSON_GetObjectItem(w, "lo");
    if (cJSON_IsNumber(temp) || hl) {
        lv_obj_t *mid = box(card, LV_FLEX_FLOW_ROW, 14);
        lv_obj_set_style_margin_top(mid, 4, 0);
        icon(mid, str(w, "kind"), true);
        if (cJSON_IsNumber(temp)) {
            char t[12];
            snprintf(t, sizeof(t), "%d\xC2\xB0", (int)lroundf((float)temp->valuedouble));
            text(mid, &inter_regular_80_num, false, t);
        }
        if (hl) {
            lv_obj_t *col = plain(mid);
            lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
            char v[16];
            snprintf(v, sizeof(v), "H %d\xC2\xB0", num(w, "hi", 0));
            text(col, &inter_regular_22, true, v);
            snprintf(v, sizeof(v), "L %d\xC2\xB0", num(w, "lo", 0));
            text(col, &inter_regular_22, true, v);
        }
    }
    const cJSON *list = cJSON_GetObjectItem(w, "daily");
    days(card, list);
    ESP_LOGI(TAG, "card: %s %s, %d days", city ? city : "?", cond ? cond : "?", cJSON_GetArraySize(list));
    cJSON_Delete(w);
    return card;
}

lv_obj_t *weather_icon_white(lv_obj_t *parent, const char *kind)   // Now's: the same shapes, all white
{
    int k = icon_of(kind);
    const lv_image_dsc_t *d = icon_make(&s_icon_now[k], k, 50);
    if (!d) return NULL;
    lv_obj_t *im = lv_image_create(parent);
    lv_image_set_src(im, d);
    lv_obj_set_size(im, 50, 50);
    lv_obj_set_style_image_recolor(im, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    return im;
}
void weather_icon_ready(const char *kind)   // the watch task's, off the display lock: 40,000 samples, made before the pull that shows it
{
    int k = icon_of(kind);
    lv_image_dsc_t d = { 0 };
    if (s_icon_now[k].data || !icon_make(&d, k, 50)) return;
    bsp_display_lock(-1);
    bool mine = !s_icon_now[k].data;
    if (mine) s_icon_now[k] = d;
    bsp_display_unlock();
    if (!mine) heap_caps_free((void *)d.data);
}
