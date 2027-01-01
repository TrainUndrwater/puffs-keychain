// now.c: see now.h. Made at the pull from what now_ready had ready (nothing is fetched first), then made new only when
// something inside a row changed. Its pictures (the weather's sky, the song's cover card) are made once and only copied.
#include "now.h"
#include "now_logic.h"
#include "now_pic.h"
#include "now_scroll.h"
#include "now_bars.h"
#include "app.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "forecast_logic.h"
#include "live.h"
#include "live_tools.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "music.h"
#include "mapbox.h"
#include "mycal.h"
#include "nav.h"
#include "place_card.h"
#include "sync.h"
#include "talk.h"
#include "ui_backdrop.h"
#include "ui_drag.h"
#include "ui_grow.h"
#include "ui_press.h"
#include "ui_status.h"
#include "ui_status_logic.h"
#include "use_log.h"
#include "watch.h"
#include "weather_card.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(inter_semibold_29);
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_semibold_24);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_semibold_17);
LV_FONT_DECLARE(inter_medium_22);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_regular_17);
LV_FONT_DECLARE(oswald_74_time);
LV_FONT_DECLARE(oswald_58_time);
LV_FONT_DECLARE(oswald_54_time);
LV_FONT_DECLARE(oswald_38_time);

#define EVENT_COL   0xCF4236
#define TILE        48
#define ICON        50
#define WX_RIGHT    16
#define WX_LAST     25                    // its last line's height
#define PLAY_D      52                    // the music card's button (30 Dec) ...
#define PLAY_RIGHT  14                    // ... from the card's edge
#define PLAY_HIT    88                    // what takes its touch: the card's whole right end
#define KEEP_ROOM   (512 * 1024)          // less than this free as Now closes: its pictures go

typedef struct {   // all it shows; memset first, so two alike compare equal
    bool alert, event, music, wx, again;
    now_event_words_t e;
    now_event_t ev;   // the event itself, for its card
    now_alert_t a;
    char m_title[80], m_where[56];
    uint32_t m_art;
    wx_now_t w;
    char g_id[12], g_title[64], g_where[56];
    uint32_t g_art;
    int pct;
    bool chg;
    struct { bool paused; int state, press; } b;         // the music card's button: a change of these alone is made in place
    uint32_t pic_sky, pic_music, pic_again;   // the pictures it has (0: not in yet)
} model_t;
static model_t s_shown, s_next;           // PSRAM (extram.lf)
static int s_seed;
static volatile bool s_sky_want;          // a page was made without its sky
static now_again_t s_again;               // how its last tap goes ...
static now_press_t s_press;               // ... and what that asked for
static int64_t s_again_at;

typedef struct { uint16_t *px; lv_image_dsc_t d; uint32_t key; } pic_t;
static pic_t s_sky, s_song, s_rec;        // rows: the sky (key: its kind), the playing song, play again

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---- its pictures
static void pic_free(pic_t *p)
{
    if (p->px) { lv_image_cache_drop(&p->d); heap_caps_free(p->px); }
    memset(p, 0, sizeof(*p));
}
static void pic_set(pic_t *p, uint16_t *px, int w, int h, uint32_t key)
{
    pic_free(p);
    p->px = px;
    p->key = key;
    p->d = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = w, .h = h, .stride = w * 2 },
                             .data_size = w * h * 2, .data = (const uint8_t *)px };
}
static uint16_t *card_px(void) { return heap_caps_malloc(NOW_PIC_W * NOW_PIC_H * 2, MALLOC_CAP_SPIRAM); }
static uint32_t key_of(const char *id) { uint32_t h = 2166136261u; while (*id) h = (h ^ (uint8_t)*id++) * 16777619u; return h ? h : 1; }
static void cover_row(pic_t *p, uint32_t key, uint32_t col, uint16_t *c, bool flat)   // its picture, once a song; c is let go
{
    uint16_t *px = card_px();
    if (px) {
        now_music_draw(px, c, NOW_COVER_W, col, flat);
        pic_set(p, px, NOW_PIC_W, NOW_PIC_H, key);
    }
    heap_caps_free(c);
}
typedef struct { pic_t *to; uint32_t key, col; uint16_t *c; bool flat; } cover_t;
static cover_t cover_in(const model_t *m)   // one its row hasn't yet; c NULL: none, or it isn't here (then it's asked for, once)
{
    cover_t v = { 0 };
    if (m->music && m->m_art && s_song.key != m->m_art) v = (cover_t){ .to = &s_song, .key = m->m_art };
    else if (m->again && m->g_art && s_rec.key != m->g_art) v = (cover_t){ .to = &s_rec, .key = m->g_art, .flat = true };
    if (v.key) v.c = music_now_cover(v.key, NOW_COVER_W, &v.col);
    if (v.flat) v.col = NOW_ROW_COL;
    return v;
}

// ---- what it would show
static void seed_fill(model_t *m, int k)   // made-up, for pictures and measuring: bits 1 alert, 2 music, 4 weather, 8 play again, 16 an event; 32 and up: which weather, 512 the event hasn't begun, 1024 its name is long;
    // the music card: 2048 paused, 4096 a long name, 8192 a long room and more, 16384 starting (or pausing, on one that plays), 32768 it didn't
{
    if (k & 1) {
        m->alert = true;
        snprintf(m->a.title, sizeof(m->a.title), "Library books are due");
        snprintf(m->a.sub, sizeof(m->a.sub), "A made-up alert, with words that run on past the end of its line");
        snprintf(m->a.type, sizeof(m->a.type), "todo");
    }
    if (k & 16) {
        now_event_t e = { .start = 1798560000, .end = 1798560000 + 4 * 3600 };
        snprintf(e.title, sizeof(e.title), "%s", k & 1024 ? "Swim meet at the made-up community pool" : "A made-up swim meet");
        m->event = true;
        now_event_words(&e, e.start + (k & 512 ? -3600 : 9900), &m->e);
    }
    if (k & 2) {
        m->music = true;
        snprintf(m->m_title, sizeof(m->m_title), "%s", k & 4096 ? "A Made-Up Song With a Name That Goes On for Far Too Long" : "A Made-Up Song");
        snprintf(m->m_where, sizeof(m->m_where), "%s", k & 8192 ? "Made-Up Sunroom + 5" : "Kitchen + 2");
    }
    if (k & 4) {
        static const struct { int code, day; const char *kind, *title, *sub, *mid; } W[] = {
            { 0, 1, "sun", "Dry today", "Sunny tomorrow, 57\xC2\xB0", "High 54\xC2\xB0, low 48\xC2\xB0" }, { 3, 1, "cloud", "Dry today", "Cold tonight, 41\xC2\xB0", "High 52\xC2\xB0, low 38\xC2\xB0" },
            { 61, 1, "rain", "Rain at 5 PM", "Tonight 46\xC2\xB0", "" }, { 73, 1, "snow", "Snow all day", "Cold tonight, 28\xC2\xB0", "High 34\xC2\xB0, low 25\xC2\xB0" },
            { 0, 0, "rain", "Rainy tomorrow", "Tonight 47\xC2\xB0", "High 52\xC2\xB0, low 44\xC2\xB0" }, { 0, 1, "rain", "Rain stops at 11 PM", "Partly cloudy tomorrow, 52\xC2\xB0", "High 54\xC2\xB0, low 41\xC2\xB0" } };
        int i = (k >> 5 & 15) % 6;
        m->wx = true;
        m->w.code = W[i].code;
        m->w.is_day = W[i].day;
        snprintf(m->w.kind, sizeof(m->w.kind), "%s", W[i].kind);
        snprintf(m->w.title, sizeof(m->w.title), "%s", W[i].title);
        snprintf(m->w.sub, sizeof(m->w.sub), "%s", W[i].sub);
        snprintf(m->w.mid, sizeof(m->w.mid), "%s", W[i].mid);
    }
    if (k & 8) {
        m->again = true;
        snprintf(m->g_title, sizeof(m->g_title), "%s", k & 4096 ? "A Made-Up Playlist With a Name That Goes On and On" : "A Made-Up Playlist");
        snprintf(m->g_where, sizeof(m->g_where), "%s", k & 8192 ? "Made-Up Sunroom + 5" : "Kitchen");
    }
    m->b.paused = m->music && (k & 2048);
    m->b.state = k & 32768 ? AGAIN_FAILED : k & 16384 ? AGAIN_STARTING : AGAIN_IDLE;
    m->b.press = m->again ? PRESS_AGAIN : m->b.paused ? PRESS_PLAY : PRESS_PAUSE;
}
static void model_words(model_t *m)
{
    memset(m, 0, sizeof(*m));
    ui_status_battery_now(&m->pct, &m->chg);
    if (s_seed) {
        seed_fill(m, s_seed);
        return;
    }
    static now_event_t ev[NOW_EVENTS];     // PSRAM (extram.lf)
    int64_t t = time(NULL);
    int nev = t > 1735689600 ? mycal_long(ev, NOW_EVENTS) : 0, at = now_event(ev, nev, t);
    if ((m->event = at >= 0)) { m->ev = ev[at]; now_event_words(&ev[at], t, &m->e); }
    m->alert = watch_newest_alert(&m->a) && now_fresh(m->a.at, time(NULL));
    m->music = music_now_line(m->m_title, sizeof(m->m_title), m->m_where, sizeof(m->m_where), &m->m_art, &m->b.paused);
    m->wx = lt_forecast_now(&m->w);
    bool rec = music_again_line(m->g_id, sizeof(m->g_id), m->g_title, sizeof(m->g_title), m->g_where, sizeof(m->g_where), &m->g_art);
    int res = s_press == PRESS_AGAIN ? music_again_result() : music_now_result();
    if (!res && s_press != PRESS_AGAIN && now_ms() - s_again_at > NOW_PRESS_MS) res = -1;
    if (now_again_step(&s_again, s_again_at, now_ms(), res) && s_again == AGAIN_FAILED) music_now_refresh(0);   // what they do now
    if (!m->music) m->b.paused = false;
    s_again = now_press_true(s_again, s_press, m->music && !m->b.paused);
    m->again = rec && !m->music;
    if (!m->alert) memset(&m->a, 0, sizeof(m->a));   // nothing it doesn't show counts as a change
    if (!m->wx) memset(&m->w, 0, sizeof(m->w));
    if (!m->again) { m->g_id[0] = 0; memset(m->g_title, 0, sizeof(m->g_title)); memset(m->g_where, 0, sizeof(m->g_where)); m->g_art = 0; }
    if (m->music || m->again) {
        m->b.state = s_again == AGAIN_STARTING && s_press == PRESS_AGAIN && music_again_trying() ? AGAIN_RETRYING : s_again;
        m->b.press = s_again == AGAIN_IDLE ? 0 : s_press;
    }
}
#define SEED_ART 0x5EED
static cover_t seed_cover(const model_t *m)   // a made-up one, so that made-up cards look as real ones do
{
    cover_t v = { .to = m->music ? &s_song : &s_rec, .key = SEED_ART, .col = m->music ? 0x7A3E9A : NOW_ROW_COL, .flat = !m->music };
    if ((!m->music && !m->again) || v.to->key == SEED_ART || !(v.c = heap_caps_malloc(NOW_COVER_W * NOW_COVER_W * 2, MALLOC_CAP_SPIRAM))) return v;
    for (int y = 0; y < NOW_COVER_W; y++)
        for (int x = 0; x < NOW_COVER_W; x++) {
            const int dx = x - 62, dy = y - 44, in = dx * dx + dy * dy < 26 * 26;
            v.c[y * NOW_COVER_W + x] = in ? 0xFDCB : (uint16_t)((8 + y / 6) << 11 | (10 + x / 8) << 5 | (16 + y / 10));
        }
    return v;
}
static void model_pics(model_t *m, bool draw)   // which of its pictures are here; draw: a cover that came in gets its row's picture now
{
    now_sky_t k = m->wx ? now_sky(m->w.code, m->w.is_day) : SKY_NONE;
    m->pic_sky = k != SKY_NONE && s_sky.key == (uint32_t)k ? k : 0;
    m->pic_music = m->pic_again = 0;
    if (s_seed) {
        cover_t v = draw ? seed_cover(m) : (cover_t){ 0 };
        if (v.c) cover_row(v.to, v.key, v.col, v.c, v.flat);
        m->pic_music = m->music && s_song.key == SEED_ART ? SEED_ART : 0;
        m->pic_again = m->again && s_rec.key == SEED_ART ? SEED_ART : 0;
        return;
    }
    cover_t v = draw ? cover_in(m) : (cover_t){ 0 };
    if (v.c) cover_row(v.to, v.key, v.col, v.c, v.flat);
    m->pic_music = m->music && s_song.key == m->m_art ? s_song.key : 0;
    m->pic_again = m->again && s_rec.key == m->g_art ? s_rec.key : 0;
}
// While it's up no row comes, goes or moves, whatever is heard late (29 Dec): that waits for the next pull. Inside a row other words may come once; the same one's own
// (how long an event has left, what became of a tap) as they change
enum { SW_TOP = 1, SW_WX = 2, SW_BOTTOM = 4 };
static int s_swapped;             // the rows that had theirs since the pull
static bool s_up_next, s_at_end;  // the page is made again from s_next, scrolled up as it was
static int held(model_t *n, const model_t *s, int swapped)
{
    bool other = strcmp(n->e.title, s->e.title) || n->e.ends != s->e.ends || strcmp(n->a.id, s->a.id);
    if (n->event != s->event || n->alert != s->alert || (other && (swapped & SW_TOP))) {
        n->event = s->event;
        n->alert = s->alert;
        n->e = s->e;
        n->ev = s->ev;
        n->a = s->a;
    } else if (other) swapped |= SW_TOP;
    other = memcmp(&n->w, &s->w, sizeof(n->w)) != 0;
    if (n->wx != s->wx || (other && (swapped & SW_WX))) {
        n->wx = s->wx;
        n->w = s->w;
    } else if (other) swapped |= SW_WX;
    other = n->music != s->music || strcmp(n->m_title, s->m_title) || strcmp(n->g_id, s->g_id);
    const bool tapped = s->again && s->b.state != AGAIN_IDLE;   // its own tap's music
    if ((n->music || n->again) != (s->music || s->again) || (other && !tapped && (swapped & SW_BOTTOM))) {
        if (n->music != s->music || n->again != s->again) n->b = s->b;
        n->music = s->music;
        n->again = s->again;
        memcpy(n->m_title, s->m_title, sizeof(n->m_title));
        memcpy(n->m_where, s->m_where, sizeof(n->m_where));
        memcpy(n->g_id, s->g_id, sizeof(n->g_id));
        memcpy(n->g_title, s->g_title, sizeof(n->g_title));
        memcpy(n->g_where, s->g_where, sizeof(n->g_where));
        n->m_art = s->m_art;
        n->g_art = s->g_art;
    } else if (other && !tapped) swapped |= SW_BOTTOM;
    return swapped;
}
static void music_look(void);     // below
bool now_changed(void)
{
    model_words(&s_next);
    int sw = held(&s_next, &s_shown, s_swapped);
    model_pics(&s_next, true);
    if (!memcmp(&s_next, &s_shown, sizeof(s_shown))) return false;
    __typeof__(s_next.b) b = s_next.b;    // the button's alone: its icon, the line and the bars, in place
    s_next.b = s_shown.b;
    const bool same = !memcmp(&s_next, &s_shown, sizeof(s_shown));
    s_next.b = b;
    if (same) { s_shown.b = b; music_look(); return false; }
    s_swapped = sw;
    s_at_end = now_scrolls() && now_scroll_end();
    return s_up_next = true;
}

// ---- taps: only a real tap, not a swipe up that began on a card, nor a touch while the page still moves
enum { T_ALERT, T_MUSIC, T_WX, T_PLAY, T_EVENT };
static now_event_t s_due_ev;      // PSRAM (extram.lf). The calendar card's, as its words are made; end 0: the weather's
static event_more_t s_made_more;  // a made-up one's (now_seed_event)
static now_event_t s_made_ev;
static struct { lv_point_t p0; bool no; } s_tp;
static void play_go(void)     // the button: what its icon said, once a tap, by Music's own way
{
    const bool plays = s_shown.music && !s_shown.b.paused;
    if ((!s_shown.music && !s_shown.again) || !now_again_tap(&s_again, &s_again_at, now_ms())) return;
    s_press = !s_shown.music ? PRESS_AGAIN : plays ? PRESS_PAUSE : PRESS_PLAY;
    if (s_press == PRESS_AGAIN) { if (!music_again_play(s_shown.g_id)) s_again = AGAIN_FAILED; }
    else if (!music_now_press(plays)) s_again = AGAIN_IDLE;
    s_shown.b.state = s_again;
    s_shown.b.press = s_again == AGAIN_IDLE ? 0 : s_press;
    music_look();                         // at the touch; how it went is seen by now_changed
}
static char *card_words(void);
static void event_map(void);
static void tap_go(void *u)   // not inside its own event: the page is made new, or goes
{
    int what = (int)(intptr_t)u;
    if (s_seed && what == T_EVENT) {
        if (!s_made_ev.end) now_seed_event(0, "");
    } else if (s_seed) { use_log("now: a made-up card, its tap does nothing"); return; }
    if (what == T_ALERT) watch_open_alert_id(s_shown.a.id);
    else if (what == T_MUSIC) { watch_close_now("music"); nav_open_music_locked(); }
    else if (what == T_WX || what == T_EVENT) {   // its card in Messages, no talk
        const now_event_t e = what == T_WX ? (now_event_t){ .end = 0 } : s_seed ? s_made_ev : s_shown.ev;
        if (talk_busy() || live_busy()) { use_log("now: a tap, nothing opened: a talk isn't over"); return; }
        s_due_ev = e;
        char *j = card_words();
        if (!j || !watch_push_messages(j))    // in Messages before it moves: one move, and it is there
            use_log("now: a tap, nothing opened: %s", j ? "Messages can't come in" : "no words for its card");
        heap_caps_free(j);
    } else if (what == T_PLAY) play_go();
}
static struct { lv_obj_t *hit, *disc, *icon, *line, *dim, *bars, *note; int w; } s_card;   // the music card on the page
static void press_look(lv_obj_t *o, bool in)
{
    if (o == s_card.hit) { ui_press_squeeze(s_card.disc, in); return; }   // the button alone, not its card
    if (in) ui_grow_press(o);   // every row the same, its corners, picture and words together (30 Dec: a picture row turned square)
    else ui_grow_release();
}
static void tap_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *o = lv_event_get_current_target(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (in) lv_indev_get_point(in, &p);
    if (code == LV_EVENT_PRESSED) {
        s_tp.p0 = p;
        watch_pull_land();                // (no room for its picture: the live page came in, and this is on it)
        s_tp.no = watch_list_moving();
        if (s_tp.no) use_log("now: a touch while the page moves, no tap");
        press_look(o, true);
        if (!s_tp.no && (int)(intptr_t)lv_event_get_user_data(e) == T_EVENT) event_map();   // (there already, unless the event came while Now was up)
    } else if (code == LV_EVENT_PRESSING || code == LV_EVENT_CLICKED) {
        if (!s_tp.no && (LV_ABS(p.x - s_tp.p0.x) > 12 || LV_ABS(p.y - s_tp.p0.y) > 12)) { s_tp.no = true; press_look(o, false); }
        if (code != LV_EVENT_CLICKED || s_tp.no) return;
        ui_haptic_tap();
        lv_async_call(tap_go, lv_event_get_user_data(e));
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) press_look(o, false);
}

// ---- the page
static lv_obj_t *flat(lv_obj_t *par, int w, int h, int r, uint32_t col)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static void tappable(lv_obj_t *o, int what)
{
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(o, tap_cb, LV_EVENT_ALL, (void *)(intptr_t)what);
}
static lv_obj_t *row(lv_obj_t *page, const now_place_t *p, int what, pic_t *pic, bool right)   // plain, or its picture's left or right part
{
    lv_obj_t *c;
    if (pic && pic->px) {
        pic->d.header.w = p->w;            // (as wide and as high as the row: the round corners are the picture's own)
        pic->d.header.h = p->h;
        pic->d.data = (const uint8_t *)(pic->px + (right ? NOW_PIC_W - p->w : 0));
        pic->d.data_size = NOW_PIC_W * p->h * 2;   // LVGL draws nothing for less than stride x height (29 Dec: rows without their picture)
        lv_image_cache_drop(&pic->d);
        c = lv_image_create(page);
        lv_image_set_src(c, &pic->d);
        lv_obj_set_size(c, p->w, p->h);
        lv_obj_set_style_radius(c, p->r, 0);
    } else c = flat(page, p->w, p->h, p->r, NOW_ROW_COL);
    lv_obj_set_pos(c, p->x, p->y);
    if (what >= 0) tappable(c, what);
    return c;
}
static lv_obj_t *words(lv_obj_t *par, int x, int y, int w, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);   // one line, "..."
    lv_label_set_text(l, t);
    lv_obj_set_pos(l, x, y);
    return l;
}
static int wide(const lv_font_t *f, const char *t)
{
    lv_point_t p;
    lv_text_get_size(&p, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
}
// From where to where a line at y, h high, can be in its row: beside x, and as far as the round glass lets it
static int room(const now_place_t *p, int x, int right, int y, int h, int *l)
{
    int g = now_glass_x(p->y + y + 4, p->y + y + h - 4, 10);
    *l = LV_MAX(x, g - p->x);
    return LV_MIN(p->w - right, 466 - g - p->x) - *l;
}
static size_t back(const char *t, size_t n) { do n--; while (n && ((uint8_t)t[n] & 0xC0) == 0x80); return n; }   // a whole letter less
// The first n of t and what always stays after it, in w px: letters go, for "...", till it fits
static void cut(char *out, size_t on, const lv_font_t *f, const char *t, const char *end, int w)
{
    size_t n = strlen(t);
    snprintf(out, on, "%s%s", t, end);
    while (n > 1 && wide(f, out) > w) {
        n = back(t, n);
        while (n > 1 && t[n - 1] == ' ') n--;
        snprintf(out, on, "%.*s...%s", (int)n, t, end);
    }
}
// How much of t, whole words, goes on a line w px wide: its length, or 0 when even the first word doesn't fit
static size_t whole(const lv_font_t *f, const char *t, int w)
{
    char s[176];
    size_t best = 0;
    for (size_t n = 1; n < sizeof(s); n++) {
        if (t[n] && t[n] != ' ') continue;
        snprintf(s, sizeof(s), "%.*s", (int)n, t);
        if (wide(f, s) > w) break;
        best = n;
        if (!t[n]) break;
    }
    return best;
}
// A title and a line under it beside x, each as far as the round glass lets it (right: what's kept free at the right).
// A title too long for its line goes on two in the style's second font, between words (29 Dec); NULL: one.
// less: said under it when sub is too wide. ends: " ends" stays, the title before it gives way
#define TITLE_STEP 30
typedef struct { const lv_font_t *one, *two, *sub; int h1, h2, hs, hs2; } say_t;   // and their lines' heights (0: the font's); hs2: sub under two
static const say_t FAT = { &inter_semibold_29, &inter_semibold_26, &inter_medium_22, 0, TITLE_STEP, 0, 0 };
static const say_t LOW = { &inter_semibold_26, &inter_semibold_24, &inter_semibold_20, 31, 27, 26, 24 };   // all three rows: narrower
static const say_t FAT_ONE = { &inter_semibold_29, NULL, &inter_medium_22, 0, 0, 0, 0 };
static int line_h(const lv_font_t *f, int h) { return h ? h : lv_font_get_line_height(f); }
static lv_obj_t *say_line(lv_obj_t *c, const now_place_t *p, int x, int right, int y, int step, const lv_font_t *f, const char *t)   // in a line `step` high at y
{
    int l, h = lv_font_get_line_height(f), w = room(p, x, right, y - (h - step) / 2, h, &l);
    return words(c, l, y - (h - step) / 2, w, f, 0xFFFFFF, t);
}
static int say_w(const now_place_t *p, int x, int right, int y, int step, const lv_font_t *f)
{
    int l, h = lv_font_get_line_height(f);
    return room(p, x, right, y - (h - step) / 2, h, &l);
}
static void two(lv_obj_t *c, const now_place_t *p, int x, int right, const say_t *s, const char *title, const char *sub, const char *less, bool ends)
{
    const char *end = ends ? " ends" : "";
    int b = *sub ? line_h(s->sub, s->hs) : 0, a = line_h(s->one, s->h1), y = (p->h - a - b) / 2, w = say_w(p, x, right, y, a, s->one), at;
    char line[176];
    snprintf(line, sizeof(line), "%s%s", title, end);
    if (!s->two || wide(s->one, line) <= w) {
        cut(line, sizeof(line), s->one, title, end, w);
        say_line(c, p, x, right, y, a, s->one, line);
        at = y + a;
    } else {
        const lv_font_t *f = s->two;
        a = line_h(f, s->h2);
        b = *sub ? line_h(s->sub, s->hs2) : 0;
        y = (p->h - 2 * a - b) / 2;
        w = say_w(p, x, right, y, a, f);
        size_t n = whole(f, title, w);
        if (n) snprintf(line, sizeof(line), "%.*s", (int)n, title);
        else cut(line, sizeof(line), f, title, "", w);   // one word, wider than the line
        const char *rest = n ? title + n : "";
        while (*rest == ' ') rest++;
        if (!*rest && ends) end++;        // "ends" alone on the second
        const bool more = *rest || ends;
        if (!more) y += a / 2;
        say_line(c, p, x, right, y, a, f, line);
        at = y + a;
        if (more) {
            cut(line, sizeof(line), f, rest, end, say_w(p, x, right, at, a, f));
            say_line(c, p, x, right, at, a, f, line);
            at += a;
        }
    }
    if (!*sub) return;
    lv_obj_t *o = say_line(c, p, x, right, at, b, s->sub, *less && wide(s->sub, sub) > say_w(p, x, right, at, b, s->sub) ? less : sub);
    lv_obj_set_style_text_opa(o, 224, 0);   // 88%
}
static void battery(lv_obj_t *page, int pct, bool chg)   // its icon and the percent, always
{
    ui_status_batt_t b = ui_status_batt(pct, chg);
    if (!b.known) return;
    uint32_t c = b.low ? 0xFF453A : 0xFFFFFF;
    lv_obj_t *r = flat(page, LV_SIZE_CONTENT, NOW_BATT_H, 0, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 7, 0);
    lv_obj_align(r, LV_ALIGN_TOP_MID, 0, NOW_BATT_Y);
    lv_obj_t *w = flat(r, 31, 14, 0, 0);
    lv_obj_set_style_bg_opa(w, LV_OPA_TRANSP, 0);
    lv_obj_t *o = flat(w, 28, 14, 4, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(c), 0);
    lv_obj_align(flat(o, ui_status_fill_px(b, 22), 8, 1, c), LV_ALIGN_LEFT_MID, 1, 0);
    lv_obj_align(flat(w, 2, 6, 0, c), LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_t *l = lv_label_create(r);
    lv_obj_set_style_text_font(l, &inter_semibold_17, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_label_set_text_fmt(l, "%d%%", pct);
    if (chg) {
        l = lv_label_create(r);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_label_set_text(l, LV_SYMBOL_CHARGE);
    }
}
static void weather(lv_obj_t *page, const now_place_t *p, const wx_now_t *w)
{
    bool pic = s_shown.pic_sky != 0;   // not made yet: plain, and the sky comes in once it is (now_ready)
    if (!pic) s_sky_want = true;
    lv_obj_t *c = row(page, p, T_WX, pic ? &s_sky : NULL, true), *ic = weather_icon_white(c, w->kind);
    if (ic) lv_obj_align(ic, LV_ALIGN_LEFT_MID, 22, 0);
    char less[sizeof(w->sub)];
    snprintf(less, sizeof(less), "%s", w->sub);
    char *deg = strstr(less, ", ");      // too wide: the degrees go, whole
    if (deg) *deg = 0;
    const int x = 22 + ICON + 12;
    if (*w->mid) {                       // what comes, the high and low (30 Dec), then what's after it
        const struct { const lv_font_t *f; int step; const char *t; } L[] = {
            { &inter_semibold_26, TITLE_STEP, w->title }, { &inter_semibold_26, TITLE_STEP, w->mid }, { &inter_semibold_20, WX_LAST, w->sub } };
        const int n = *w->sub ? 3 : 2;
        int y = (p->h - 2 * TITLE_STEP - (n > 2 ? WX_LAST : 0)) / 2;
        for (int i = 0; i < n; y += L[i++].step)
            say_line(c, p, x, WX_RIGHT, y, L[i].step, L[i].f, i > 1 && wide(L[i].f, L[i].t) > say_w(p, x, WX_RIGHT, y, L[i].step, L[i].f) ? less : L[i].t);
    } else two(c, p, x, WX_RIGHT, &FAT_ONE, w->title, w->sub, less, false);   // over the sun or the cloud (29 Dec)
    if (pic) for (uint32_t i = ic ? 1 : 0; i < lv_obj_get_child_count(c); i++) ui_backdrop_text_shadow(lv_obj_get_child(c, i));
}
static void event(lv_obj_t *page, const now_place_t *p, const now_event_words_t *e, bool split)   // a tap on it: its card in Messages
{
    lv_obj_t *c = row(page, p, T_EVENT, NULL, false), *l = lv_label_create(c);
    lv_obj_set_style_bg_color(c, lv_color_hex(EVENT_COL), 0);
    const lv_font_t *f = split ? &oswald_38_time : p->three ? &oswald_54_time : strchr(e->big, ':') ? &oswald_58_time : &oswald_74_time;
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_label_set_text(l, e->big);
    if (!split) {
        const int x = p->three ? 26 : 30;
        lv_obj_align(l, LV_ALIGN_LEFT_MID, x, 0);
        two(c, p, x + wide(f, e->big) + (p->three ? 14 : 18), 14, p->three ? &LOW : &FAT, e->title, e->sub, e->less, e->ends);
        return;
    }
    static const say_t UNDER = { &inter_semibold_17, &inter_semibold_17, NULL, 21, 20, 0, 0 };
    const int x = p->three ? 22 : 28, h = lv_font_get_line_height(f), y = (p->h - h - 2 * UNDER.h2) / 2;   // its time, and its name on up to two lines under it
    lv_obj_set_pos(l, x, y);
    now_place_t q = *p;
    q.y += y + h;
    q.h = 2 * UNDER.h2;
    lv_obj_t *u = flat(c, q.w, q.h, 0, 0);
    lv_obj_set_style_bg_opa(u, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(u, 0, y + h);
    two(u, &q, x, p->three ? 16 : 20, &UNDER, e->title, "", "", e->ends);
}
// The music card (30 Dec): what plays, is
// paused or played last, where, and the button for it. A tap anywhere else on it opens Music
static const say_t SONG = { &inter_semibold_26, &inter_semibold_24, &inter_semibold_17, 31, 27, 22, 22 };
static bool bars_may(void) { return app_screen_awake() && watch_now_up() && !watch_list_moving() && !ui_grow_up(); }
static void music_line(const model_t *m, char *out, size_t n)   // its second line, never a cut sentence
{
    char why[48] = "";
    if (!s_seed && m->b.state == AGAIN_FAILED && m->b.press == PRESS_AGAIN) music_again_why(why, sizeof(why));
    now_lines_t l;
    now_music_says(m->b.state, m->b.press, !m->music, m->music ? m->m_where : m->g_where, why, &l);
    int i = 0;
    while (i < l.n - 1 && wide(SONG.sub, l.t[i]) > s_card.w) i++;
    snprintf(out, n, "%s", l.t[i]);
}
static void music_look(void)      // the button's side of it, as s_shown says
{
    if (!s_card.hit) return;
    const model_t *m = &s_shown;
    const bool plays = m->music && !m->b.paused, pause = now_shows_pause(m->b.state, m->b.press, plays), bars = now_bars_on(m->b.state, m->b.press, plays);
    char t[72];
    music_line(m, t, sizeof(t));
    lv_label_set_text(s_card.line, t);
    lv_label_set_text(s_card.icon, pause ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_obj_align(s_card.icon, LV_ALIGN_CENTER, pause ? 0 : 2, 0);
    lv_obj_set_flag(s_card.bars, LV_OBJ_FLAG_HIDDEN, !bars);
    if (s_card.dim) lv_obj_set_flag(s_card.dim, LV_OBJ_FLAG_HIDDEN, !bars);
    if (s_card.note) lv_obj_set_flag(s_card.note, LV_OBJ_FLAG_HIDDEN, bars);
}
static void card_gone(lv_event_t *e) { if (lv_event_get_target(e) == s_card.hit) memset(&s_card, 0, sizeof(s_card)); }
static void music(lv_obj_t *page, const now_place_t *p, const model_t *m)
{
    pic_t *pic = m->music ? m->pic_music ? &s_song : NULL : m->pic_again ? &s_rec : NULL;
    lv_obj_t *c = row(page, p, T_MUSIC, pic, false);
    memset(&s_card, 0, sizeof(s_card));
    if (pic) {                    // 40% black over its cover while the bars are on it, inside the card's round corners
        lv_obj_t *in = flat(c, NOW_COVER_W, p->h, 0, 0);
        lv_obj_set_style_bg_opa(in, LV_OPA_TRANSP, 0);
        s_card.dim = flat(in, 2 * NOW_COVER_W, p->h, p->r, 0);
        lv_obj_set_style_bg_opa(s_card.dim, LV_OPA_40, 0);
    } else {                      // no cover yet: a note, then the picture once
        lv_obj_t *t = flat(c, TILE, TILE, 14, 0x30D158);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, (NOW_COVER_W - TILE) / 2, 0);
        s_card.note = lv_label_create(t);
        lv_obj_set_style_text_font(s_card.note, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(s_card.note, lv_color_white(), 0);
        lv_label_set_text(s_card.note, LV_SYMBOL_AUDIO);
        lv_obj_center(s_card.note);
    }
    s_card.bars = now_bars(c, (NOW_COVER_W - NOW_BARS_W) / 2, (p->h - NOW_BARS_H) / 2, bars_may);
    const int x = NOW_COVER_W + 14, right = PLAY_RIGHT + PLAY_D + 10;
    s_card.w = p->w - right - x;
    two(c, p, x, right, &SONG, m->music ? m->m_title : m->g_title, " ", "", false);
    s_card.line = lv_obj_get_child(c, -1);
    s_card.hit = flat(c, PLAY_HIT, p->h, 0, 0);
    lv_obj_set_style_bg_opa(s_card.hit, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(s_card.hit, p->w - PLAY_HIT, 0);
    lv_obj_add_flag(s_card.hit, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);   // (its touches stay its own: never the card's)
    lv_obj_add_event_cb(s_card.hit, tap_cb, LV_EVENT_ALL, (void *)(intptr_t)T_PLAY);
    lv_obj_add_event_cb(s_card.hit, card_gone, LV_EVENT_DELETE, NULL);
    s_card.disc = flat(s_card.hit, PLAY_D, PLAY_D, PLAY_D / 2, 0xFFFFFF);
    lv_obj_align(s_card.disc, LV_ALIGN_RIGHT_MID, -PLAY_RIGHT, 0);
    s_card.icon = lv_label_create(s_card.disc);
    lv_obj_set_style_text_font(s_card.icon, &lv_font_montserrat_22, 0);
    lv_obj_set_style_text_color(s_card.icon, lv_color_black(), 0);
    music_look();
}
static void page_still(void)      // a scroll begins: a pressed card or button is itself again, at once
{
    ui_grow_drop();
    nav_bright_still();
    if (s_card.disc) ui_press_reset(s_card.disc);
}
static void top(lv_obj_t *page, const now_place_t *p, const model_t *m)
{
    now_top_t k = now_top(m->event, m->alert);
    if (k == TOP_EVENT) { event(page, p, &m->e, false); return; }
    if (k == TOP_BOTH) {
        now_place_t l = *p, r = *p;
        static const say_t SIDE = { &inter_semibold_22, &inter_semibold_22, &inter_regular_17, 27, 26, 0, 0 }, SIDE_4 = { &inter_semibold_20, &inter_semibold_20, &inter_regular_17, 24, 23, 21, 21 };
        const int gap = p->three ? 8 : NOW_GAP;
        l.w = p->three ? NOW_SPLIT_3 : NOW_SPLIT;
        r.x += l.w + gap;
        r.w -= l.w + gap;
        event(page, &l, &m->e, true);
        two(row(page, &r, T_ALERT, NULL, false), &r, p->three ? 18 : 20, p->three ? 14 : 16, p->three ? &SIDE_4 : &SIDE, m->a.title, m->a.sub, "", false);
        return;
    }
    lv_obj_t *c = row(page, p, T_ALERT, NULL, false);
    lv_obj_align(watch_now_tile(c, &m->a), LV_ALIGN_LEFT_MID, p->three ? 24 : 36, 0);
    two(c, p, (p->three ? 24 : 36) + TILE + (p->three ? 12 : 16), 20, p->three ? &LOW : &FAT, m->a.title, m->a.sub, "", false);
}
void now_page(lv_obj_t *list)
{
    const bool at_end = s_up_next && s_at_end;   // made new while it's up: it stays where it was
    if (s_up_next) s_shown = s_next;       // now_changed's
    else {
        model_words(&s_shown);
        model_pics(&s_shown, true);
        s_swapped = 0;
    }
    s_up_next = false;
    const model_t *m = &s_shown;
    lv_obj_t *page = flat(list, 466, 466, 0, 0);   // the list behind it is black already: once is enough, each frame of a scroll
    lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(page, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    battery(page, m->pct, m->chg);
    now_place_t at[NOW_CELLS];
    int n = now_rows(now_top(m->event, m->alert), m->wx, now_bottom(m->music, m->again), at);
    for (int i = 0; i < n; i++) {
        if (at[i].what == NOW_TOP) top(page, &at[i], m);
        else if (at[i].what == NOW_WEATHER) weather(page, &at[i], &m->w);
        else if (at[i].what == NOW_BRIGHT) {
            lv_obj_t *o = nav_bright_cell(page, at[i].x, at[i].y, at[i].w, at[i].h);
            if (n > 1) now_scroll_page(page, o, at[i].y, now_scroll_full(n), at_end, page_still, nav_bright_at);   // else it's all there is
        } else music(page, &at[i], m);
    }
}

void now_opening(void) { music_now_cover_again(); }
void now_opened(void)             // it's all there already; only what the words inside a row may still say is asked
{
    event_map();
    if (s_seed) return;
    music_now_refresh(0);
    lt_forecast_ask();
}
void now_closed(void)
{
    if (s_again == AGAIN_FAILED) s_again = AGAIN_IDLE;
    if (!nav_chat_open()) place_cards_release();   // the event's map, made ahead: its card's if Messages came in
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= KEEP_ROOM) return;
    pic_free(&s_song);   // (nothing draws them: the page went first)
    pic_free(&s_rec);
    pic_free(&s_sky);
}
// Ready before the pull (29 Dec): on a quiet home, awake
// and on Wi-Fi, what the page will say is asked for and its pictures are made, so a pull asks for nothing and draws nothing new. The
// watch task's, between its jobs: its stack is PSRAM (main's spare was down to 1008 B, 29 Dec), and nothing waits for a picture
#define READY_START_MS 20000              // the start's own work first
#define READY_LOOK_MS  5000
#define READY_SOON_MS  1000              // ... while answers are on their way
#define READY_WAIT_MS  15000
#define READY_AGAIN_MS 60000              // a cover that didn't come is asked for again
void now_ready(void)
{
    static bool was_awake, was_music, began;
    static int64_t look_at, again_at, asked_at;
    static bool ask;
    const int64_t t = now_ms();
    const bool awake = app_screen_awake() && !app_alert_only(), up = music_app_up();
    if ((awake && !was_awake) || (was_music && !up)) ask = true;   // a wake, or Music just closed
    was_awake = awake;
    was_music = up;
    if (!awake || up || t < READY_START_MS || talk_busy() || live_busy()) return;
    if (!began) began = ask = true;
    const bool want = s_sky_want;         // Now is up, or was, without its sky
    if (!ask && !want && t - look_at < (asked_at && t - asked_at < READY_WAIT_MS ? READY_SOON_MS : READY_LOOK_MS)) return;
    if (!watch_home_quiet()) return;      // a finger, or something moves: next time round
    look_at = t;
    lt_forecast_card_sync();
    const bool room = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= (want ? KEEP_ROOM / 2 : KEEP_ROOM) + NOW_PIC_W * NOW_PIC_H * 2;
    bsp_display_lock(-1);
    const bool shown = watch_now_up();    // the pictures on the glass are its own
    if (!shown && !s_seed && sync_connected()) {
        if (ask) { asked_at = t; music_now_refresh(READY_AGAIN_MS); }
        ask = false;
        lt_forecast_ask();                // (only when the one it has is half an hour old)
        if (t - again_at > READY_AGAIN_MS) { again_at = t; music_now_cover_again(); }
    }
    model_t *m = shown ? &s_shown : &s_next;
    if (!shown) { model_words(m); model_pics(m, false); }   // (asks for a camera's still, too)
    if (!shown && !s_seed) pic_free(m->music ? &s_rec : &s_song);   // only one of the two is ever shown: 87 KB (31 Dec)
    now_sky_t k = m->wx ? now_sky(m->w.code, m->w.is_day) : SKY_NONE;
    if (s_sky.key == (uint32_t)k) k = SKY_NONE;
    char kind[sizeof(m->w.kind)] = "";
    if (m->wx) snprintf(kind, sizeof(kind), "%s", m->w.kind);
    s_sky_want = false;                   // (asked again by the next page made without it)
    cover_t v = room && !shown && !s_seed ? cover_in(m) : (cover_t){ 0 };
    bsp_display_unlock();
    if (kind[0]) weather_icon_ready(kind);
    if (!room || (k == SKY_NONE && !v.c)) return;
    uint16_t *sky = k != SKY_NONE ? card_px() : NULL, *px = v.c ? card_px() : NULL;
    if (sky) now_sky_draw(sky, k);        // (not under the lock)
    if (px) now_music_draw(px, v.c, NOW_COVER_W, v.col, v.flat);
    heap_caps_free(v.c);
    bsp_display_lock(-1);
    const bool on = watch_now_up();       // never the one on the glass: next time round
    if (sky && !(on && s_shown.pic_sky)) { pic_set(&s_sky, sky, NOW_PIC_W, NOW_PIC_H, k); sky = NULL; }
    if (px && !on) { pic_set(v.to, px, NOW_PIC_W, NOW_PIC_H, v.key); px = NULL; }
    bsp_display_unlock();
    heap_caps_free(sky);
    heap_caps_free(px);
    use_log("now ready:%s%s in %d ms", k != SKY_NONE ? " sky" : "", v.c ? " cover" : "", (int)(now_ms() - t));
}
static void event_more(const now_event_t *e, event_more_t *m)
{
    if (e->start == s_made_ev.start && e->end == s_made_ev.end) *m = s_made_more;
    else { mycal_more(e, m); mapbox_more(e, m); }
}
static void event_map(void)                 // display lock held: the event's map, ready before its cell is tapped
{
    const now_event_t *e = s_seed ? &s_made_ev : &s_shown.ev;
    if (!s_shown.event || !e->end || talk_busy() || live_busy()) return;
    event_more_t *m = heap_caps_calloc(1, sizeof(*m), MALLOC_CAP_SPIRAM);
    if (!m) return;
    event_more(e, m);
    place_map_ready(m->map);
    heap_caps_free(m);
}
static bool event_json(char *j, size_t n)   // its words for this moment; the map only when the Mac is there to send it (then it's in the card from the start)
{
    event_more_t *m = heap_caps_malloc(sizeof(*m), MALLOC_CAP_SPIRAM);
    if (!m) return false;
    event_more(&s_due_ev, m);
    const bool ok = event_card_json(j, n, &s_due_ev, m, time(NULL), m->map[0] == 'm' || sync_connected());
    heap_caps_free(m);
    return ok;
}
static char *card_words(void)               // the card's JSON, PSRAM, or NULL
{
    char *j = heap_caps_malloc(LT_CARD_MAX, MALLOC_CAP_SPIRAM);
    if (j && (s_due_ev.end ? event_json(j, LT_CARD_MAX) : lt_forecast_card(j, LT_CARD_MAX))) return j;
    heap_caps_free(j);
    return NULL;
}
void now_seed_event(int which, const char *map)   // display lock held
{
    static const struct { int in_min, min; const char *title, *place, *street, *notes; int drive; } E[] = {
        { 24 * 60, 180, "A made-up swim meet", "Made-Up Pool", "400 Example St", "Bring two towels, a cap and a made-up snack. Doors open half an hour before the first race.", 22 },   // tomorrow
        { 150, 95, "A made-up long lunch with quite a long name that runs past two lines", "The Made-Up Cafe", "12 Example Ave, Springfield", "", 41 },
        { -60, 130, "A made-up game", "Made-Up Field", "7 Sample Rd", "Blue shirts.", 18 },                  // it's on
        { 90, 120, "A made-up workshop", "", "", "", 0 },                                                      // a time and a title
        { 90, 120, "A made-up review", "Room 4", "", "Only words here: a room is never a place on a map. These notes run on for a good while so that they need every one of the four lines there are, and then some more after that, which is cut.", 0 },
        { 150, 120, "Museum day", "Sample Museum", "100 Cedar St, Sampton, NY 10000", "Meet at the front steps.", 22 } };
    which = LV_CLAMP(0, which, (int)(sizeof(E) / sizeof(E[0])) - 1);
    const int64_t t = time(NULL) / 1800 * 1800;
    memset(&s_made_ev, 0, sizeof(s_made_ev));
    memset(&s_made_more, 0, sizeof(s_made_more));
    snprintf(s_made_ev.title, sizeof(s_made_ev.title), "%s", E[which].title);
    s_made_ev.start = t + E[which].in_min * 60;
    s_made_ev.end = s_made_ev.start + E[which].min * 60;
    snprintf(s_made_more.title, sizeof(s_made_more.title), "%s", E[which].title);
    snprintf(s_made_more.place, sizeof(s_made_more.place), "%s", E[which].place);
    snprintf(s_made_more.street, sizeof(s_made_more.street), "%s", E[which].street);
    snprintf(s_made_more.notes, sizeof(s_made_more.notes), "%s", E[which].notes);
    snprintf(s_made_more.map, sizeof(s_made_more.map), "%s", *map == 'm' ? mapbox_demo() : *map == 'a' ? "m0000000001" : map);
    if (*map == 'a') (void)mapbox_place(s_made_more.map, s_made_more.street);   // "a": Mapbox's own map of it, asked for once; "m": a made-up picture
    s_made_more.drive_min = E[which].drive;
    if (!nav_chat_open()) return;
    s_due_ev = s_made_ev;
    char *j = card_words();
    if (j) nav_chat_card_now(j);
    heap_caps_free(j);
}
void now_seed(int k) { s_seed = k; s_again = AGAIN_IDLE; }
