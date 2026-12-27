// music_logic.c: see music_logic.h. No LVGL, no ESP-IDF: the host tests build it.
#include "music_logic.h"
#include "ui_carousel_logic.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define PAGE_W 466
#define PAGES  4   // Now playing, Controls, Speakers, Recent (20 Dec: the Home page went)

int music_page_after(float rest, int start_page)   // the shared carousel's choice (ui_carousel, 23 Dec)
{
    return ui_carousel_page_after(rest, start_page, PAGES, PAGE_W);
}
const char *music_repeat_next(const char *cur)
{
    if (!strcmp(cur, "all")) return "one";
    if (!strcmp(cur, "one")) return "off";
    return "all";
}

int music_slider_value(int x, int w)
{
    if (w <= 0) return 0;
    int v = (x * 100 + w / 2) / w;
    return v < 0 ? 0 : v > 100 ? 100 : v;
}

bool music_untick_allowed(bool ticked, int ticked_count)
{
    return !ticked || ticked_count > 1;
}

// "Album · Bedroom · 2 h ago": the room it last played in (owner, 11 Dec 10:18), each part if known
void music_rec_line(char *out, size_t n, const char *kind, const char *room, const char *ago)
{
    const char *k = !strcmp(kind, "album") ? "Album" : !strcmp(kind, "station") ? "Station" : "Playlist";
    int o = snprintf(out, n, "%s", k);
    if (room && *room && o >= 0 && (size_t)o < n) o += snprintf(out + o, n - o, " · %s", room);
    if (ago && *ago && o >= 0 && (size_t)o < n) snprintf(out + o, n - o, " · %s", ago);
}

// The picture cache's slot for one more picture of this kind (n = its size): a free slot, else
// the least recently used of the same kind once that kind has `keep`; -1 = none free.
int music_pc_slot(const int *kind, const int64_t *used, int cap, int n, int keep)
{
    int have = 0, oldest = -1, free_slot = -1;
    for (int i = 0; i < cap; i++) {
        if (!kind[i]) { if (free_slot < 0) free_slot = i; continue; }
        if (kind[i] != n) continue;
        have++;
        if (oldest < 0 || used[i] < used[oldest]) oldest = i;
    }
    if (have >= keep) return oldest;
    return free_slot;
}

// FNV-1a: the cache key for a picture's full id (a speaker's link can be long)
uint32_t music_pic_key(const char *s)
{
    uint32_t h = 2166136261u;
    for (; s && *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; }
    return h ? h : 1;
}

// Home is Music's Now playing while Sonos plays in the chosen group, and for 5 minutes after it's
// paused; stopped (or paused longer) home is the pal again (owner, 11 Dec 11:26, mockup v5).
#define MUSIC_HOME_PAUSED_MS (5 * 60 * 1000)
int64_t music_paused_since(int64_t since, const char *prev, const char *state, int64_t now)
{
    if (state && !strcmp(state, "playing")) return -1;
    // the 5 minutes start only when it goes from playing to paused here: a group found paused
    // (at boot, after a flash) was paused who knows when (owner, 13 Dec 10:14 PM)
    if (state && !strcmp(state, "paused") && since < 0 && prev && !strcmp(prev, "playing")) return now;
    return since;
}

// Opening Music as home: music PLAYING right now. Not paused, stopped or transitioning (a TV or
// line-in already reads "stopped"); not while you've left it (snoozed). Returns why in *why.
bool music_home_open(const char *state, const char *transport, bool other_playing, bool snoozed, const char **why)
{
    const char *w;
    bool open = false;
    if (snoozed) w = "you left Music";
    else if (state && !strcmp(state, "playing") && !(transport && !strcmp(transport, "TRANSITIONING"))) { w = "playing"; open = true; }
    else if (other_playing) { w = "another room playing"; open = true; }
    else if (transport && !strcmp(transport, "TRANSITIONING")) w = "transitioning";
    else w = state && *state ? state : "no state";
    if (why) *why = w;
    return open;
}

void music_snooze_start(music_snooze_t *z, bool playing, const char *what)
{
    z->on = true;
    z->quiet = !playing;
    snprintf(z->what, sizeof(z->what), "%s", what ? what : "");
}

bool music_snooze_update(music_snooze_t *z, bool playing, const char *what)
{
    if (!z->on) return false;
    if (!playing) { z->quiet = true; return false; }
    if (z->quiet || strcmp(z->what, what ? what : "")) { z->on = false; return true; }
    return false;
}

bool music_home_is_music(const char *state, int64_t paused_ms)
{
    if (!state) return false;
    if (!strcmp(state, "playing") || !strcmp(state, "transitioning")) return true;
    return !strcmp(state, "paused") && paused_ms >= 0 && paused_ms < MUSIC_HOME_PAUSED_MS;
}

// Music closing: keep the playing track's art and backdrop (pair bytes) only if the largest
// free PSRAM block stays well above what Pals needs for its stills (~825 KB, 11 Dec 11:26 run).
#define MUSIC_KEEP_ABOVE (900 * 1024)
bool music_keep_on_close(size_t largest_free, size_t pair)
{
    return largest_free > pair && largest_free - pair > MUSIC_KEEP_ABOVE;
}

// Sonos playing anywhere counts (owner, 11 Dec 11:43): the chosen group is idle but another plays,
// so the keychain follows it. The first playing room that leads its group; -1 = no need.
int music_pick_playing(const bool *playing, const bool *leads, const bool *selected, int n)
{
    for (int i = 0; i < n; i++) if (selected[i] && playing[i]) return -1;   // the chosen group plays
    for (int i = 0; i < n; i++) if (playing[i] && leads[i]) return i;
    return -1;
}

// Speakers: the rooms in the music first, then the rest, each in its own order (owner, 11 Dec 12:37)
void music_order_selected(const bool *selected, int n, int *order)
{
    int k = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++) if (selected[i] == (pass == 0)) order[k++] = i;
}

// Recent: the one playing now goes first (owner, 11 Dec 12:37). Returns where it was, or -1.
int music_playing_index(const bool *playing, int n)
{
    for (int i = 0; i < n; i++) if (playing[i]) return i;
    return -1;
}

// ---- the backdrop: the cover's colours as gradients, dithered (owner, 11 Dec 12:59, 1:07)
static const uint8_t BAYER4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

// a part of an RGB565 picture (n x n): its average colour in 8 bits, at pct % brightness; 0xRRGGBB
uint32_t music_region_avg(const uint16_t *px, int n, int x0, int x1, int y0, int y1, int pct)
{
    uint32_t r = 0, g = 0, b = 0, k = 0;
    for (int y = y0; y < y1; y += 2)
        for (int x = x0; x < x1; x += 2, k++) {
            uint16_t p = px[y * n + x];
            r += p >> 11; g += (p >> 5) & 0x3F; b += p & 0x1F;
        }
    if (!k) return 0;
    r = r * 255 / (31 * k) * pct / 100;
    g = g * 255 / (63 * k) * pct / 100;
    b = b * 255 / (31 * k) * pct / 100;
    return (r << 16) | (g << 8) | b;
}

static int ch(uint32_t c, int s) { return (int)((c >> s) & 255); }
static int clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

// LVGL draws gradients in 8 bits and the screen is RGB565: dark gradients came out in bands
// ("too blocky"). These are drawn here with a 4x4 ordered dither and tiled by LVGL, unscaled.
// The base: left colour to right colour, w x h (h a multiple of 4), RGB565.
void music_grad_tile(uint32_t left, uint32_t right, uint16_t *dst, int w, int h)
{
    for (int x = 0; x < w; x++) {
        int t = w > 1 ? x * 256 / (w - 1) : 0;
        int r = ch(left, 16) + (ch(right, 16) - ch(left, 16)) * t / 256;
        int g = ch(left, 8) + (ch(right, 8) - ch(left, 8)) * t / 256;
        int b = ch(left, 0) + (ch(right, 0) - ch(left, 0)) * t / 256;
        for (int y = 0; y < h; y++) {
            int d = BAYER4[y & 3][x & 3];   // 0..15: 0 to just under one step of 5 bits (8) / 6 bits (4),
            int rr = clamp8(r + d / 2), gg = clamp8(g + d / 4), bb = clamp8(b + d / 2);   // as >> truncates
            dst[y * w + x] = (uint16_t)(((rr >> 3) << 11) | ((gg >> 2) << 5) | (bb >> 3));
        }
    }
}

// The backdrop as opaque bands (owner's swipes ran 15 fps with a full-screen see-through glow
// blended every frame, 11 Dec 1:17): the left-to-right base, already mixed toward the bottom
// colour by smoothstep(y) from start_y down. One tile of `rows` rows for the band at band_y (band_h
// tall, repeated by LVGL): tile row r stands for the band's middle rows, so where it repeats the
// mix is off by at most band_h/2 rows (a fraction of one RGB565 step; dithered). Dithered with the
// screen's own y (band_y a multiple of 4), so neighbouring bands meet without a step.
void music_band_tile(uint32_t left, uint32_t right, uint32_t bot, uint16_t *dst, int w, int rows,
                     int band_y, int band_h, int h, int start_y)
{
    for (int r = 0; r < rows; r++) {
        int y = band_y + r + (band_h - rows) / 2;      // the row this tile row stands for
        int f = 0;                                     // 0..1024: how much of the bottom colour
        if (y > start_y) {
            int t = (y - start_y) * 1024 / (h - 1 - start_y > 0 ? h - 1 - start_y : 1);
            if (t > 1024) t = 1024;
            f = (int)((int64_t)t * t * (3 * 1024 - 2 * t) / (1024LL * 1024));
        }
        // along a row each colour is a straight line in t (0..256 across): its start and slope are worked out once a
        // row, not once a pixel (20 Dec: Alerts spent ~52 ms on nearly every open before anything moved)
        int c0[3], c1[3];
        for (int k = 0; k < 3; k++) {
            int sh = 16 - 8 * k;
            c0[k] = ch(left, sh) * 256 * (1024 - f) + ch(bot, sh) * 256 * f;
            c1[k] = (ch(right, sh) - ch(left, sh)) * (1024 - f);
        }
        const uint8_t *by = BAYER4[(band_y + r) & 3];   // 0..15 sixteenths of a step, as >> truncates
        uint16_t *o = dst + r * w;
        int t = 0, e = 0;   // t = x * 256 / (w - 1), stepped: no division
        for (int x = 0; x < w; x++) {
            int d = by[x & 3];
            int rr = ((c0[0] + c1[0] * t) >> 14) + d * 8;   // x 16 (never below 0: between two colours)
            int gg = ((c0[1] + c1[1] * t) >> 14) + d * 4;
            int bb = ((c0[2] + c1[2] * t) >> 14) + d * 8;
            if (rr > 4095) rr = 4095;
            if (gg > 4095) gg = 4095;
            if (bb > 4095) bb = 4095;
            o[x] = (uint16_t)(((rr >> 7) << 11) | ((gg >> 6) << 5) | (bb >> 7));
            for (e += 256; w > 1 && e >= w - 1; e -= w - 1) t++;
        }
    }
}

// ---- the Volume panel's finger (owner, 11 Dec 1:07): what a gesture is, decided once it has
// moved 10 px. Vertical = a scroll or a swipe for its whole length, never a volume. A volume
// change only from a sideways drag that started on that slider's row. Closing: a swipe right from
// outside a row, or from within 40 px of the left edge.
int music_vol_gesture(int dx, int dy, bool vp_open, bool on_row, int x0)
{
    if (dx * dx + dy * dy < 100) return MG_WAIT;
    if (on_row ? (dy < 0 ? -dy : dy) * 1000 > (dx < 0 ? -dx : dx) * 700 : (dy < 0 ? -dy : dy) >= (dx < 0 ? -dx : dx)) return MG_VERTICAL;   // a slider: ±35° (17 Dec 4:09 PM, drag_slide_decide's rule)
    if (vp_open) {
        if (dx > 0 && x0 < MG_EDGE_PX) return MG_CLOSE;
        if (on_row) return MG_VOLUME;
        return dx > 0 ? MG_CLOSE : MG_IGNORE;
    }
    return on_row ? MG_VOLUME : MG_PAGE;
}

// a slider dragged from where its knob was (no jump to the finger): a tap never changes it
int music_vol_drag(int v_start, int dx, int track_w)
{
    if (track_w <= 0) return v_start;
    int v = v_start + (dx * 100 + (dx >= 0 ? track_w / 2 : -track_w / 2)) / track_w;
    return v < 0 ? 0 : v > 100 ? 100 : v;
}

// Volume on a curve (owner, 13 Dec 7:18 PM: most listening is under 20%, rarely past 25-30): the
// first half of a slider's travel is 0-20%, the second half 20-100%. pos and vol both 0..100.
int music_pos_to_vol_cap(int pos, int cap)
{
    cap = cap < 1 ? 1 : cap > 100 ? 100 : cap;
    pos = pos < 0 ? 0 : pos > 100 ? 100 : pos;
    int knee = cap / 5;
    if (knee < 1 || cap - knee < 1) return (pos * cap + 50) / 100;   // a tiny cap: straight
    return pos <= 50 ? (pos * knee + 25) / 50 : knee + ((pos - 50) * (cap - knee) + 25) / 50;
}
int music_vol_to_pos_cap(int vol, int cap)
{
    cap = cap < 1 ? 1 : cap > 100 ? 100 : cap;
    vol = vol < 0 ? 0 : vol > cap ? cap : vol;
    int knee = cap / 5;
    if (knee < 1 || cap - knee < 1) return (vol * 100 + cap / 2) / cap;
    return vol <= knee ? (vol * 50 + knee / 2) / knee : 50 + ((vol - knee) * 50 + (cap - knee) / 2) / (cap - knee);
}
int music_pos_to_vol(int pos) { return music_pos_to_vol_cap(pos, 100); }
int music_vol_to_pos(int vol) { return music_vol_to_pos_cap(vol, 100); }

bool music_bands_fit(size_t free_total, size_t need, size_t floor)
{
    return free_total >= need + floor;
}

uint32_t music_mix3(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t r = (((a >> 16) & 0xFF) + ((b >> 16) & 0xFF) + ((c >> 16) & 0xFF)) / 3;
    uint32_t g = (((a >> 8) & 0xFF) + ((b >> 8) & 0xFF) + ((c >> 8) & 0xFF)) / 3;
    uint32_t bl = ((a & 0xFF) + (b & 0xFF) + (c & 0xFF)) / 3;
    return (r << 16) | (g << 8) | bl;
}

// The Now playing cover's fallback (13 Dec): a bridge that doesn't serve 176 yet sends 220, made
// 176 here once, into the cover's own buffer. Bilinear in 8.8 fixed point, per channel.
void music_scale565(const uint16_t *src, int sn, uint16_t *dst, int dn)
{
    if (sn <= 0 || dn <= 0) return;
    for (int y = 0; y < dn; y++) {
        int fy = dn > 1 ? (y * (sn - 1) * 256) / (dn - 1) : 0;
        int y0 = fy >> 8, y1 = y0 + 1 < sn ? y0 + 1 : y0, wy = fy & 255;
        for (int x = 0; x < dn; x++) {
            int fx = dn > 1 ? (x * (sn - 1) * 256) / (dn - 1) : 0;
            int x0 = fx >> 8, x1 = x0 + 1 < sn ? x0 + 1 : x0, wx = fx & 255;
            uint16_t p[4] = { src[y0 * sn + x0], src[y0 * sn + x1], src[y1 * sn + x0], src[y1 * sn + x1] };
            int w[4] = { (256 - wx) * (256 - wy), wx * (256 - wy), (256 - wx) * wy, wx * wy };
            int r = 0, g = 0, b = 0;
            for (int i = 0; i < 4; i++) {
                r += ((p[i] >> 11) & 31) * w[i];
                g += ((p[i] >> 5) & 63) * w[i];
                b += (p[i] & 31) * w[i];
            }
            r = (r + 32768) >> 16; g = (g + 32768) >> 16; b = (b + 32768) >> 16;
            dst[y * dn + x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

int music_lerp(int a, int b, int t) { return a + (b - a) * t / 1000; }

void music_vp_fold(int t, bool *bands, int *panel_opa)
{
    t = t < 0 ? 0 : t > 1000 ? 1000 : t;
    *bands = t < 500;
    *panel_opa = t <= 700 ? 255 : 255 - 255 * (t - 700) / 300;
}

int music_progress_px(long long pos_ms, long long dur_ms, int w)
{
    if (dur_ms <= 0 || w <= 0 || pos_ms <= 0) return 0;
    if (pos_ms >= dur_ms) return w;
    return (int)(pos_ms * w / dur_ms);
}

void music_ring_put(music_ring_t *r, uint32_t key, int n, const uint8_t *d, int len)
{
    if (!r->buf || len <= 0 || len > r->cap / 2) return;
    if (r->head + len > r->cap) r->head = 0;
    int a = r->head, b = a + len;
    for (int i = 0; i < MUSIC_RING_ENTS; i++) {   // what these bytes overwrite, and an older copy
        if (!r->e[i].len) continue;
        if ((r->e[i].at < b && r->e[i].at + r->e[i].len > a) || (r->e[i].key == key && r->e[i].n == n)) r->e[i].len = 0;
    }
    memcpy(r->buf + a, d, (size_t)len);
    r->e[r->next].key = key;
    r->e[r->next].n = n;
    r->e[r->next].at = a;
    r->e[r->next].len = len;
    r->next = (r->next + 1) % MUSIC_RING_ENTS;
    r->head = b;
}

const uint8_t *music_ring_get(const music_ring_t *r, uint32_t key, int n, int *len)
{
    for (int i = 0; i < MUSIC_RING_ENTS; i++)
        if (r->e[i].len && r->e[i].key == key && r->e[i].n == n) { *len = r->e[i].len; return r->buf + r->e[i].at; }
    return NULL;
}

// ---- asked by voice, the Mac off (22 Dec): which room or Recent entry was meant
static bool wordy(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (unsigned char)c >= 0x80; }
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int next_word(const char **p, char *w, int n)   // lower case, "don't" as "dont"; 0: no more
{
    int k = 0;
    while (**p && !wordy(**p)) (*p)++;
    for (; **p && (wordy(**p) || **p == '\''); (*p)++) if (**p != '\'' && k < n - 1) w[k++] = lower(**p);
    w[k] = 0;
    return k;
}
static bool filler(const char *w)
{
    static const char *const F[] = { "the", "a", "an", "my", "some", "by", "from", "in", "on", "play", "music", "playlist",
                                     "album", "song", "songs", "station", "radio", "room", "speaker", "speakers" };
    for (unsigned i = 0; i < sizeof(F) / sizeof(*F); i++) if (!strcmp(w, F[i])) return true;
    return false;
}
int music_match(const char *said, const char *name)
{
    char w[32], x[32];
    bool same = true;
    const char *a = said, *b = name;
    for (;;) {
        int na = next_word(&a, w, sizeof(w)), nb = next_word(&b, x, sizeof(x));
        if (!na && !nb) break;
        if (na != nb || strcmp(w, x)) { same = false; break; }
    }
    if (same) return *said && *name ? 101 : 0;
    for (int all = 0; all < 2; all++) {   // without the filler; then with it, when there is nothing else ("Radio")
        int have = 0, hit = 0;
        for (a = said; next_word(&a, w, sizeof(w));) {
            if (!all && filler(w)) continue;
            have++;
            for (b = name; next_word(&b, x, sizeof(x));) if (!strcmp(w, x)) { hit++; break; }
        }
        if (have) return hit * 100 / have;
    }
    return 0;
}

int music_ring_sweep(int x, int y)
{
    double deg = atan2((double)(y - RING_CY), (double)(x - RING_CX)) * 180.0 / M_PI;   // -180..180, clockwise
    int t = (int)lround(deg * 10.0) - RING_START * 10;
    return ((t % 3600) + 3600) % 3600;
}

bool music_ring_hit(int x, int y)
{
    long dx = x - RING_CX, dy = y - RING_CY;
    if (dx * dx + dy * dy < (long)RING_HIT_IN * RING_HIT_IN) return false;
    int s = music_ring_sweep(x, y);
    return s <= RING_SPAN + RING_GAP_PAD || s >= 3600 - RING_GAP_PAD;
}

int music_ring_gesture(int x0, int y0, int dx, int dy)
{
    if (dx * dx + dy * dy < RING_MOVE_PX * RING_MOVE_PX) return MG_WAIT;
    // the top band: near straight down is the pull home, wherever on the upper arc it starts
    if (y0 < RING_TOP_BAND && dy > 0 && dy >= 2 * (dx < 0 ? -dx : dx)) return MG_IGNORE;   // within ~27 degrees of straight down
    double ux = x0 - RING_CX, uy = y0 - RING_CY, r = sqrt(ux * ux + uy * uy);
    if (r < 1) return MG_IGNORE;
    ux /= r; uy /= r;
    double across = fabs(dx * ux + dy * uy), along = fabs(-dx * uy + dy * ux);
    return along > across * RING_ALONG ? MG_RING : MG_IGNORE;   // clearly along it, not a near-tie
}

int music_ring_dsweep(int from, int to)
{
    int d = ((to - from) % 3600 + 3600) % 3600;
    return d > 1800 ? d - 3600 : d;
}

int music_ring_move(int pos_start, int dsweep)
{
    int pos = pos_start + (int)lround(dsweep * 100.0 / RING_SPAN);
    return pos < 0 ? 0 : pos > 100 ? 100 : pos;
}

int music_ring_point(int pos, int *x, int *y)
{
    if (pos < 0) pos = 0;
    if (pos > 100) pos = 100;
    double deg = RING_START + pos * (RING_SPAN / 10.0) / 100.0, a = deg * M_PI / 180.0;
    *x = RING_CX + (int)lround(RING_R * cos(a));
    *y = RING_CY + (int)lround(RING_R * sin(a));
    return ((int)lround(deg)) % 360;
}

int music_btn_vol(int cur, int dir, int cap)
{
    if (dir > 0) return cur >= cap ? cur : (cur + MUSIC_BTN_STEP > cap ? cap : cur + MUSIC_BTN_STEP);
    return cur - MUSIC_BTN_STEP < 0 ? 0 : cur - MUSIC_BTN_STEP;
}

void music_pick_lines(const char *name, int n, bool playing, int cap, char *main, size_t mn, char *sub, size_t sn)
{
    if (n > 1) snprintf(main, mn, "%s + %d", name, n - 1);
    else snprintf(main, mn, "%s", name);
    snprintf(sub, sn, "%s \xC2\xB7 up to %d%%", playing ? "Playing" : "Idle", cap);
}
