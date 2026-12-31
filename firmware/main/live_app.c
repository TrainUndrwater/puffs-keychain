// The Live app's one screen (live_app.h): what's going on, the newest words, the voice, and one
// button. A timer looks at live.h five times a second while it's open, and only changes what changed.
#include "live_app.h"
#include <string.h>
#include "audio.h"
#include "esp_attr.h"
#include "live.h"
#include "live_chat.h"
#include "nvs.h"
#include "ui_press.h"

#if CONFIG_PUFFS_LIVE_VOICE
LV_FONT_DECLARE(inter_semibold_26);
LV_FONT_DECLARE(inter_regular_26);
LV_FONT_DECLARE(inter_regular_22);

static const struct { const char *id, *name; } VOICES[] = {   // the owner's picks. The place in this list is what's saved: new ones go at the end
    { "marin", "Marin" }, { "gleam", "Gleam" }, { "meridian", "Meridian" }, { "pearl", "Pearl" }, { "cedar", "Cedar" } };
#define VOICES_N ((int)(sizeof(VOICES) / sizeof(VOICES[0])))   // Settings > Voice has room for 6 (nav.c, VOICE_ROWS)

static lv_obj_t *s_title, *s_text, *s_btn, *s_btn_l, *s_voice_b, *s_voice_l;
static lv_timer_t *s_timer;
static int s_voice = -1;
static live_state_t s_shown;
static bool s_shown_busy, s_open, s_begin;

static lv_obj_t *text(lv_obj_t *par, const lv_font_t *f, uint32_t c, int y, int w)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_label_set_text_static(l, "");
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

static lv_obj_t *pill(lv_obj_t *par, int w, int h, int y, uint32_t c, lv_obj_t **l, const lv_font_t *f, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(par);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(c), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    ui_press_add(b);
    *l = lv_label_create(b);
    lv_obj_set_style_text_font(*l, f, 0);
    lv_obj_set_style_text_color(*l, lv_color_white(), 0);
    lv_obj_center(*l);
    return b;
}

static void voice_load(void)
{
    nvs_handle_t n;
    uint8_t v = 0;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "livevoice", &v); nvs_close(n); }
    s_voice = v < VOICES_N ? v : 0;
}

int live_voice_count(void) { return VOICES_N; }
const char *live_voice_name(int i) { return i >= 0 && i < VOICES_N ? VOICES[i].name : ""; }
int live_voice_get(void) { if (s_voice < 0) voice_load(); return s_voice; }
const char *live_voice_id(void) { return VOICES[live_voice_get()].id; }
void live_voice_set(int i)
{
    if (i < 0 || i >= VOICES_N || i == live_voice_get()) return;
    s_voice = i;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "livevoice", i); nvs_commit(n); nvs_close(n); }
}

static void voice_cb(lv_event_t *e)      // the next voice; it's used from the next call
{
    if (live_busy()) return;
    live_voice_set((live_voice_get() + 1) % VOICES_N);
    lv_label_set_text_static(s_voice_l, VOICES[s_voice].name);
}

static void begin(void)
{
    lv_label_set_text_static(s_text, "");
    if (audio_incognito()) lv_label_set_text_static(s_text, "Silent is on. Turn it off to talk.");
    else if (!live_start(VOICES[s_voice].id, "app", NULL)) lv_label_set_text_static(s_text, "Couldn't start. Try again in a moment.");
}

static void draw(bool all)
{
    live_state_t st = live_state();
    bool busy = live_busy();
    if (all || st != s_shown || busy != s_shown_busy) {
        static const char *const T[] = { [LIVE_OFF] = "Live", [LIVE_CONNECTING] = "Connecting...", [LIVE_LISTENING] = "Listening",
                                         [LIVE_LOOKING] = "Looking that up...", [LIVE_ENDED] = "Call ended" };
        lv_label_set_text_static(s_title, T[st]);
        lv_label_set_text_static(s_btn_l, busy ? "End" : "Start");
        lv_obj_set_style_bg_color(s_btn, lv_color_hex(busy ? 0xE5334F : 0x2F9E5B), 0);
        lv_obj_set_flag(s_voice_b, LV_OBJ_FLAG_HIDDEN, busy);   // picked between calls
        if (!busy && st == LIVE_ENDED && (s_shown_busy || all)) {
            char w[160];
            live_why(w, sizeof(w));
            if (*w) { lv_obj_set_style_text_color(s_text, lv_color_hex(0xF2F2F2), 0); lv_label_set_text(s_text, w); }
        }
        s_shown = st;
        s_shown_busy = busy;
    }
    static EXT_RAM_BSS_ATTR char words[400];
    bool you;
    if (busy && live_words(words, sizeof(words), &you)) {
        // the end of a long answer is what's being said now
        size_t n = strlen(words), from = n > 150 ? n - 150 : 0;
        if (from) { while (words[from] && words[from] != ' ') from++; if (!words[from]) from = n - 150; }
        while ((words[from] & 0xC0) == 0x80) from++;   // never half a letter
        lv_obj_set_style_text_color(s_text, lv_color_hex(you ? 0x9A9AA0 : 0xF2F2F2), 0);
        lv_label_set_text(s_text, words + from);
    }
}

static void tick(lv_timer_t *t)
{
    if (s_begin && !live_busy() && !live_chat_on()) { s_begin = false; begin(); }   // the last call has given everything back
    draw(false);
}

static void btn_cb(lv_event_t *e)
{
    if (live_busy()) live_stop();
    else begin();
    draw(false);
}

void liveapp_build(lv_obj_t *panel)
{
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    voice_load();
    s_title = text(panel, &inter_semibold_26, 0xFFFFFF, 78, 340);
    s_text = text(panel, &inter_regular_26, 0xF2F2F2, 124, 390);
    lv_label_set_long_mode(s_text, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(s_text, 172);
    s_voice_b = pill(panel, 160, 48, 306, 0x2C2C2E, &s_voice_l, &inter_regular_22, voice_cb);
    lv_label_set_text_static(s_voice_l, VOICES[s_voice].name);
    s_btn = pill(panel, 180, 64, 366, 0x2F9E5B, &s_btn_l, &inter_semibold_26, btn_cb);
    s_timer = lv_timer_create(tick, 200, NULL);
    lv_timer_pause(s_timer);
}

void liveapp_shown(void)
{
    if (s_open) return;
    s_open = s_begin = true;
    lv_label_set_text_static(s_voice_l, live_voice_name(live_voice_get()));   // picked in Settings since
    draw(true);
    lv_label_set_text_static(s_text, "");
    lv_timer_resume(s_timer);
}

void liveapp_hidden(void)
{
    if (!s_open) return;
    s_open = s_begin = false;
    live_stop();
    lv_timer_pause(s_timer);
}
#endif
