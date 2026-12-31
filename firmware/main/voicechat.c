// Voice chat (beta): the record screen with the scrolling strip, the fold into Messages, Messages'
// mic and small pal. (No long-job chip, chevron or answer card: owner, 19 Dec 12:57 PM, every answer
// comes in Messages.)
// voicechat.h says what it is; voicechat_logic.c has the maths (host-tested).
//
// Speed (build spec, the person's rule: report fps): while you talk only the strip's band
// (246 x 56 px, ~6% of the screen) changes. The home face holds still behind the glass bar (its
// frames would make the bar blur again), and the strip is one picture repainted in place each frame
// (no 26 objects). The send fold moves one small picture and scales the pal's still,
// for 650 ms. Pal stills are made once per pal (rung 2), not per turn. Frames are counted while
// you talk ("vstrip: N fps") and while it folds ("vchat fold: N fps"), into battery.log too.
#include "voicechat.h"
#include "live.h"
#include "live_chat.h"   // live_chat_stop: the square means "I'm done"
#include "voicechat_logic.h"
#include "ui_motion_curve.h"
#include "voicechat_pal.h"
#include "cam_alert.h"
#include "draw.h"
#include "voicechat_face.h"
#include "home_picker.h"
#include "storage.h"
#include <unistd.h>
#include "freertos/idf_additions.h"
#include "nav.h"
#include "talk.h"
#include "audio.h"
#include "vc_icons.h"
#include "home_mic.h"
#include "fail_log.h"
#include "home_mic_logic.h"   // hm_bar_up
#include "sprites.h"
#include "app.h"
#include "voices.h"
#include "watch.h"
#include "avatar.h"
#include "use_log.h"
#include "ui_meas.h"   // the tear meter's lines (27 Dec)
#include "ui_press.h"
#include "ui_frost.h"
#include "bsp/esp-bsp.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "src/core/lv_obj_event_private.h"     // lv_cover_check_info_t: the band's cover
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(inter_regular_15);
LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_semibold_20);

static const char *TAG = "vchat";

#define VC_BLUE      0x0A84FF
#define VC_STOP      0xFF9F0A   // the button in a call: iOS' orange (owner, 21 Dec 12:15 PM: blue didn't read as stop)
#define VC_PULSE     0x3A3A3C
#define VC_STRIP_RGB 0xF5F5F7
#define VC_PUFFS_RGB VC_STRIP_RGB // white while Puffs speaks too (owner, 21 Dec 7:04 PM; warm 0xF2C894 from 11:14 AM)
#define VC_GREY      0x8E8E93
#define VC_HOLD      256          // sprites_hold bit: the home pal holds still under the record screen (128 is avatar's cover)
#define VC_CHIME_TAIL_MS 150      // after the start chime's last sample: still not your voice
#define VC_ARROW_X   HOME_MIC_CX  // the send arrow, on the strip's line: where home's mic is (home_mic.h)
// Messages' mic: the home mic's own spot (owner, 19 Dec 3:25 PM), so the mic, the send arrow and both
// screens share one position
#define VC_MSG_MIC_X HOME_MIC_CX
#define VC_MSG_MIC_Y HOME_MIC_CY
#define VC_RING_D    (HOME_BTN_D + 10)   // its hands-free pulse ring
// the talking bar: one clear glass bar, on home and over Messages alike (27 Dec), centred on the screen (
// 22 Dec 12:23 PM): x 51..415, its round ends exactly the two home buttons, Stop in its right end; the pills fill it
// from the left end to Stop (1:12 PM: "Waveform should stretch the whole screen", voicechat_logic.h)
#define VC_CAP_W     (2 * (VC_ARROW_X + VC_CAP_H / 2 - VC_MID_X))   // 364
#define VC_CAP_X     (VC_MID_X - VC_CAP_W / 2)                      // 51: the same margin both sides
_Static_assert(VC_CAP_X + VC_CAP_H / 2 == HOME_MUSIC_CX && VC_CAP_X + VC_CAP_W - VC_CAP_H / 2 == HOME_MIC_CX,
               "the bar's round ends are the two home buttons");
#define VC_STOP_D    68           // Stop: an orange 68 px circle in the bar's right end (27 Dec)
#define VC_STOP_SQ   22           // its white rounded square
#define VC_JOIN_MS   200          // the glass widens from the mic to the left as you start talking
#define VC_JOIN_FPS  30           // under this the join is dropped: the bar just appears from then on

static bool s_on;
static volatile bool s_asking, s_hf;

// ---------------------------------------------------------------- pictures
typedef struct { lv_image_dsc_t dsc; uint8_t *buf; } vpic_t;
static bool pic_alloc(vpic_t *p, int w, int h, bool alpha)
{
    size_t n = (size_t)w * h * (alpha ? 3 : 2);
    p->buf = heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM);
    if (!p->buf) return false;
    p->dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = alpha ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565,
                    .w = (uint32_t)w, .h = (uint32_t)h, .stride = (uint32_t)w * 2 },
        .data_size = (uint32_t)n,
        .data = p->buf,
    };
    return true;
}
static uint16_t *pic_rgb(vpic_t *p) { return (uint16_t *)p->buf; }
static uint8_t *pic_a(vpic_t *p) { return p->buf + (size_t)p->dsc.header.w * p->dsc.header.h * 2; }
static int pic_w(vpic_t *p) { return (int)p->dsc.header.w; }
static int pic_h(vpic_t *p) { return (int)p->dsc.header.h; }
static void pic_clear(vpic_t *p)
{
    memset(p->buf, 0, p->dsc.data_size);
}
static inline uint16_t c565(uint32_t rgb) { return lv_color_to_u16(lv_color_hex(rgb)); }

static void hide(lv_obj_t *o, bool h)
{
    if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == h) return;
    if (h) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static lv_obj_t *circle(lv_obj_t *parent, int d, uint32_t rgb)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, d, d);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *pic_obj(lv_obj_t *parent, vpic_t *p)
{
    lv_obj_t *im = lv_image_create(parent);
    lv_image_set_src(im, &p->dsc);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    return im;
}

// The glyphs: Material Symbols at their exact size, made on the Mac (vc_icons.c, owner 19 Dec 11:32 AM:
// the mic looked pixelated). A8, recoloured white: LVGL's A8 fast path, 1:1, nothing made at boot.
static lv_obj_t *glyph_obj(lv_obj_t *parent, const lv_image_dsc_t *g)
{
    lv_obj_t *im = lv_image_create(parent);
    lv_image_set_src(im, g);
    lv_obj_set_style_image_recolor(im, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    return im;
}

// ---------------------------------------------------------------- the pal's stills
// The pal's first idle frame, read once per pal for the home face (vcface_bake: where it sits, the clock's tint).
// 28 Dec: no 250 px cut-out copy any more (s_big, ~183 KB of PSRAM, and its ~244 KB cut-out block): the big pal over
// the strip was never shown since 27 Dec. Read from the card only while nothing is talking (Wi-Fi has the card then).
#define FACE_PROFILES STORAGE_ROOT "/puffs/face-profiles.txt"
static bool s_have_pal;
static char s_baked_pal[40];
static volatile bool s_place_due;   // the face forgot its place: the tick runs till it has been tried once more
static int64_t s_bake_retry;
// A new upload under the same name (owner, 23 Dec 10:48 AM: reindeer5 swapped from 466 to 380 px drew
// shifted left, cut on the right and under the clock: the home face kept the old set's box and scale)
void voicechat_pal_files_changed(const char *pal)
{
    if (pal && !strcmp(pal, s_baked_pal)) s_baked_pal[0] = 0;
    if (pal && !strcmp(pal, vcface_placed())) vcface_forget();
    home_picker_forget();
    s_place_due = true;
    voicechat_wake();   // the tick places it again (it may be paused)
}

// Face profiles from the Mac (owner, 23 Dec 5:57 PM): the check-in carries the file's stamp ("fp"); a new one is
// fetched (/face/profiles, a few KB) onto the card, where the home face reads its line at each placement, and the
// face shown is placed again. The card's copy keeps working with the Mac off.
static char s_fp[20];
static volatile bool s_fp_busy;
static bool fp_same(const char *buf, int n)   // the card's copy already says this: nothing to place again
{
    FILE *f = fopen(FACE_PROFILES, "r");
    if (!f) return false;
    int i = 0, c;
    while ((c = fgetc(f)) != EOF && i < n && (char)c == buf[i]) i++;
    fclose(f);
    return c == EOF && i == n;
}
static void fp_task(void *arg)
{
    char *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    int n = buf ? watch_request("/face/profiles", false, buf, 4096, 8000) : -1;
    bool ok = false, same = n >= 0 && storage_ready() && fp_same(buf, n);   // (every restart asks once)
    if (n >= 0 && !same && storage_ready()) {
        FILE *f = fopen(FACE_PROFILES ".new", "w");
        ok = f && fwrite(buf, 1, n, f) == (size_t)n;
        if (f) ok = fclose(f) == 0 && ok;
        ok = ok && (unlink(FACE_PROFILES), rename(FACE_PROFILES ".new", FACE_PROFILES) == 0);
    }
    heap_caps_free(buf);
    if (ok) { vcface_forget(); home_picker_forget(); s_place_due = true; voicechat_wake(); }   // (29 Dec: the paused tick never placed it again)
    else if (!same) s_fp[0] = 0;   // tried again at the next check-in
    use_log("face profiles: %s (%d bytes)", ok ? "new from the Mac" : same ? "as the card has them" : "not fetched", n);
    s_fp_busy = false;
    vTaskDelete(NULL);
}
void voicechat_profiles_offer(const char *stamp)
{
    if (!stamp || !*stamp || !strcmp(stamp, s_fp) || s_fp_busy) return;
    static int64_t said;
    int64_t now = esp_timer_get_time() / 1000;
    if (!storage_ready()) {
        if (now - said > 60000) { use_log("face profiles: %s offered, no card yet", stamp); said = now; }
        return;
    }
    strlcpy(s_fp, stamp, sizeof(s_fp));
    s_fp_busy = true;
    use_log("face profiles: %s offered, fetching", stamp);
    // an internal stack: it reads the card and the network (a PSRAM one never started, 23 Dec 6:35 PM)
    if (xTaskCreate(fp_task, "faceprof", 4096, NULL, 2, NULL) != pdPASS) {
        s_fp_busy = false;
        s_fp[0] = 0;
        if (now - said > 60000) { use_log("face profiles: no room for the fetch (internal free %u KB)",
                                          (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024)); said = now; }
    }
}

// the face's profile line from the card's copy (voicechat_logic.h): false when it has none
static bool profile_for(const char *pal, char *line, size_t n) { return voicechat_face_profile(pal, line, n); }
bool voicechat_face_profile(const char *pal, char *line, size_t n)
{
    FILE *f = fopen(FACE_PROFILES, "r");
    if (!f) return false;
    char text[2048];
    size_t k = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[k] = 0;
    return vc_profile_line(text, pal, line, n);
}

// 27 Dec: the frame a picked face starts at (its profile's start=N, voicechat_logic.h): the sprites player, when a
// face is chosen. The file is read into PSRAM, not onto the player's 8 KB stack.
int voicechat_face_start(const char *pal, int frames)
{
    char *text = heap_caps_malloc(2048 + 160, MALLOC_CAP_SPIRAM);
    FILE *f = text ? fopen(FACE_PROFILES, "r") : NULL;
    int start = 0;
    if (f) {
        size_t k = fread(text, 1, 2047, f);
        fclose(f);
        text[k] = 0;
        if (vc_profile_line(text, pal, text + 2048, 160)) start = vc_profile_start(text + 2048, frames);
    }
    heap_caps_free(text);
    return start;
}

static void bake(int64_t now)
{
    if (!sprites_active() || talk_busy()) return;
    const char *pal = sprites_pal();
    if (!pal) return;
    s_place_due = false;   // (before it: a file changed meanwhile asks again)
    if (sprites_is_drawing(pal)) {   // a drawing fills home, always the same place: nothing to measure
        if (strcmp(pal, vcface_placed())) {
            vcf_look_t l;
            vcface_drawing_look(&l, pal);
            vcface_set_look(&l);
        }
        strlcpy(s_baked_pal, pal, sizeof(s_baked_pal));
        return;
    }
    if (strcmp(pal, vcface_placed())) {   // placed first, from its rows: needs no big block (23 Dec 5:56 PM)
        int w = 0, h = 0, box[4];
        char line[160];
        if (sprites_measure(pal, &w, &h, box)) vcface_place(pal, w, h, box, profile_for(pal, line, sizeof(line)) ? line : NULL);
    }
    if (now < s_bake_retry || !strcmp(pal, s_baked_pal)) return;
    if (sprites_face_settling()) return;   // 27 Dec: the still's card read waits for a picked face to show (the tick runs on till baked)
    int w = 0, h = 0;
    uint8_t *still = sprites_load_still(pal, &w, &h);
    if (!still || w <= 0 || h <= 0) {
        if (still) heap_caps_free(still);
        s_bake_retry = now + 30000;
        return;
    }
    vcface_bake((const uint16_t *)still, w, h);   // v2: where the pal sits in its frame, for the home face
    heap_caps_free(still);
    strlcpy(s_baked_pal, pal, sizeof(s_baked_pal));
    s_have_pal = true;
    ESP_LOGI(TAG, "pal still read for %s (%dx%d frame): home face placed", pal, w, h);
}

// ---------------------------------------------------------------- frame counting
static volatile uint32_t s_renders;
static int64_t s_m_t0, s_m_log;
static uint32_t s_m_r0;
static void render_cb(lv_event_t *e) { (void)e; s_renders++; }
static void refr_start_cb(lv_event_t *e);   // the strip with the face's frames (below)
static int s_bar_fps;          // the last bar's (gallery_talk.c's line)
int voicechat_bar_fps(void) { return s_bar_fps; }
static void meas_begin(int64_t now)
{
    s_bar_fps = 0;
    s_m_t0 = s_m_log = now;
    s_m_r0 = s_renders;
}
static void meas_end(const char *what, int64_t now)
{
    int ms = (int)(now - s_m_t0);
    if (ms < 200) return;
    uint32_t n = s_renders - s_m_r0;
    float fps = n * 1000.0f / ms;
    s_bar_fps = (int)(fps + 0.5f);
    ESP_LOGI(TAG, "%s: %.0f fps (%u frames in %.1f s)", what, fps, (unsigned)n, ms / 1000.0f);
    use_log("%s: %.0f fps (%u frames in %.1f s)", what, fps, (unsigned)n, ms / 1000.0f);   // battery.log
}

// ---------------------------------------------------------------- the record screen
typedef enum { VC_IDLE, VC_REC, VC_RISE, VC_LEAVE } vc_phase_t;   // RISE: the strip is up before the mic opens (voicechat_rise); LEAVE: a call is over, it slides away
static vc_phase_t s_phase;
static void timer_resume(void);
static int64_t s_t0;
bool voicechat_moving(void) { return s_phase != VC_IDLE; }
static vc_strip_t s_strip;
static bool s_built;
static lv_obj_t *s_ov, *s_strip_img, *s_send, *s_listen, *s_cap;
static volatile bool s_call;             // a live call is on
static bool s_rec_call;                  // the strip on screen is a call's
static lv_obj_t *s_send_go, *s_send_end;   // the button's arrow; its square, in a call: it hangs up
static bool s_in_chat;   // this recording is over Messages: the strip in a dark pill, Messages showing
// Talking from home (27 Dec): the face keeps playing under the bar until Messages covers it (VC_HOLD
// only then); a call from home shows the bar on home while it waits for words; "talkbar"/"talkdemo" draw it with a
// made-up voice and no mic
static volatile bool s_call_home, s_demo;
static bool s_vc_held;
static void vc_hold(bool on)
{
    if (on == s_vc_held) return;
    s_vc_held = on;
    sprites_hold(VC_HOLD, on);
}
// home's buttons stay away while the bar is up or a call from home / the demo waits for it (27 Dec: the note and the
// mic were drawn over the bar's ends in a call from home)
bool voicechat_bar_home(void) { return hm_bar_up(s_phase != VC_IDLE, s_on, s_call_home, s_demo); }
static vpic_t s_strip_pic;
// your voice message in a call
// : the fold restored as it was in 81e33c1f; see voicechat_wave_fold
#define VC_SEND_MS   UI_MOTION_FOLD_MS
#define VC_WORDS_MS  450
static lv_obj_t *s_fold_img, *s_wave, *s_hidden_row;
static vpic_t s_fold_pic;
static float s_bx, s_by;               // where the fold lands: your bubble's centre
static uint8_t s_fold_lv[VC_WAVE_PILLS];
static bool s_wave_sample;   // nav_show "livewave": no voice was heard, so a made-up shape
void voicechat_wave_sample(bool on) { s_wave_sample = on; }
static bool s_folding;
static int64_t s_fold_t0;
static uint32_t s_fold_r0;
static void fold_tick(int64_t now);     // (below, with the rest of it)

// your voice message's bubble in Messages, and its row while the record screen hides it

// The button acts on its own release, not LVGL's CLICKED (owner, 21 Dec 1:44 PM: it took a few taps to hang up). A
// finger that slides a few px while tapping a keychain turns a press into a scroll or a sheet's drag, and LVGL then
// sends no CLICKED; vc_tap_counts (host-tested) takes any release that stayed on the button. No global drag flag.
#define VC_SEND_HIT 13                      // past the 68 px circle on each side: a 94 px hit box, as before
static lv_point_t s_send_p0;
static bool s_send_down;
static bool s_hanging;                // stop tapped: the strip and the button go now, not when the line has closed
// Stop in a call: the bar and its square go at once, whatever the line does next (27 Dec: Stop had to be pressed
// several times in Messages: a Stop that sent your words kept the bar, the square and Puffs' voice for ~6 s)
void voicechat_hang(void)
{
    if (!s_call || s_hanging) return;
    s_hanging = true;
    bsp_display_lock(-1);
    if (s_send) hide(s_send, true);
    bsp_display_unlock();
    timer_resume();   // the strip leaves on this tick (raw goes false), not after the line closes
}
static void send_act(void)
{
    if (s_call) {   // the square: the call is over for you now; live_chat_stop sends what's unanswered out of sight, or hangs up
        if (s_hanging) return;   // a press while it closes changes nothing
        voicechat_hang();
        live_chat_stop("the stop square");
        return;
    }
    if (s_phase == VC_LEAVE) return;       // hung up already
    app_post(EV_PTT_START, 3);   // as a talk-button press: send now (or cancel if nothing was said)
}
static void send_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    // in a call the square acts on the press itself: no slide, scroll or release can lose it (27 Dec 7:06 PM)
    if (code == LV_EVENT_PRESSED && s_call) { s_send_down = false; ui_haptic_tap(); send_act(); return; }
    if (code == LV_EVENT_PRESSED) { s_send_p0 = p; s_send_down = true; return; }
    if (code != LV_EVENT_RELEASED || !s_send_down) return;
    s_send_down = false;
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_current_target(e), &a);
    if (!vc_tap_counts(s_send_p0.x, s_send_p0.y, p.x, p.y, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2,
                       VC_STOP_D / 2 + VC_SEND_HIT)) return;
    ui_haptic_tap();   // its own click, at once (ui_press only buzzes on CLICKED)
    send_act();
}

// Classic: the record screen, its pictures and the pal's still go, the face and its clock, the shared
// frost area (memory audit, 19 Dec: ~540 KB of PSRAM held after going back). UI v2 makes them again.
static void cover_drop(void);   // the band's cover (below)
static void release(void)
{
    if (s_built) {
        lv_obj_delete(s_ov);   // the strip, fold, pal, arrow and label with it
        s_send_go = s_send_end = NULL;
        s_ov = s_strip_img = s_send = s_listen = s_cap = NULL;
        s_fold_img = NULL;
        s_built = false;
        ESP_LOGI(TAG, "voice strip released");
    }
    vpic_t *pics[] = { &s_strip_pic, &s_fold_pic };
    for (int i = 0; i < 2; i++)
        if (pics[i]->buf) {
            lv_image_cache_drop(&pics[i]->dsc);
            heap_caps_free(pics[i]->buf);
            pics[i]->buf = NULL;
        }
    s_have_pal = false;
    s_baked_pal[0] = 0;
    cover_drop();
    vcface_release();
    ui_frost_release();
}

static void build(void)
{
    if (s_built) return;
    int64_t t0 = esp_timer_get_time();
    // the strip: see-through between the pills (frosted strip, 22 Dec; +14 KB PSRAM for its alpha)
    if (!pic_alloc(&s_strip_pic, VC_BAND_W, VC_BAND_H, true)) {
        ESP_LOGW(TAG, "no PSRAM for the voice strip: classic look this time");
        return;
    }
    // full screen, black, on the top layer (under anything else there: alerts, toasts); it takes
    // the touches while it's up, so nothing under it moves
    s_ov = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_ov);
    lv_obj_set_size(s_ov, 466, 466);
    lv_obj_set_pos(s_ov, 0, 0);
    lv_obj_set_style_bg_color(s_ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_ov, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_ov, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_ov, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_background(s_ov);

    // the strip and Stop on one clear glass bar, the face or Messages showing through it (22 Dec: frosted
    // glass, so Messages scrolls visibly behind it; the buttons' own glass since 27 Dec, ui_frost: its blur runs
    // at half size and only when what's behind it moved, so the waveform's frames over a still face don't blur)
    s_cap = ui_frost_bar(s_ov, VC_CAP_X, VC_CAP_TOP, VC_CAP_W, VC_CAP_H, &ui_frost_clear);
    hide(s_cap, true);

    s_strip_img = pic_obj(s_ov, &s_strip_pic);
    lv_obj_set_pos(s_strip_img, VC_BAND_X, VC_BAND_Y);

    _Static_assert(HOME_MIC_CY == VC_Y, "home_mic.h: the mic and the send arrow share one spot");
    s_send = circle(s_ov, VC_STOP_D, VC_STOP);   // inside the bar's right end (68 px since 27 Dec)
    lv_obj_set_pos(s_send, VC_ARROW_X - VC_STOP_D / 2, VC_Y - VC_STOP_D / 2);
    lv_obj_add_flag(s_send, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_send, VC_SEND_HIT);
    lv_obj_remove_flag(s_send, LV_OBJ_FLAG_SCROLL_CHAIN);   // a slide on it scrolls nothing under it either
    lv_obj_add_event_cb(s_send, send_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_send, send_cb, LV_EVENT_RELEASED, NULL);
    ui_press_add(s_send);         // pressed look: it squeezes while held
    ui_press_own_haptic(s_send);  // the buzz is send_cb's
    s_send_go = glyph_obj(s_send, &vc_icon_arrow);
    lv_obj_center(s_send_go);
    s_send_end = lv_obj_create(s_send);
    lv_obj_remove_style_all(s_send_end);
    lv_obj_set_size(s_send_end, VC_STOP_SQ, VC_STOP_SQ);
    lv_obj_set_style_radius(s_send_end, 5, 0);
    lv_obj_set_style_bg_color(s_send_end, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(s_send_end, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_send_end, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(s_send_end);
    hide(s_send_end, true);

    s_listen = lv_label_create(s_ov);
    lv_obj_set_style_text_font(s_listen, &inter_regular_15, 0);
    lv_obj_set_style_text_color(s_listen, lv_color_hex(VC_GREY), 0);
    lv_label_set_text(s_listen, "Listening");
    lv_obj_align(s_listen, LV_ALIGN_TOP_MID, 0, 425 - 12);


    static bool counting;   // once (a rebuild after Classic would count every frame twice)
    if (!counting) {
        lv_display_add_event_cb(lv_display_get_default(), render_cb, LV_EVENT_RENDER_READY, NULL);
        lv_display_add_event_cb(lv_display_get_default(), refr_start_cb, LV_EVENT_REFR_START, NULL);
    }
    counting = true;
    s_built = true;
    ESP_LOGI(TAG, "voice strip built");
    use_log("vchat: strip built at the first talk in %d us", (int)(esp_timer_get_time() - t0));
}

// v2: the pal's listening row while you talk (voicechat_pal.c), else its still
static const lv_image_dsc_t *s_pal_live;
static void pal_live_off(void)
{
    if (!s_pal_live) { vcpal_stop(); return; }
    s_pal_live = NULL;
    vcpal_stop();
}
// Out of sight it stops and its buffers go (s_buf 2 x 122 KB and the stage's 123 KB, freed by its task), the still
// first; back in sight it starts again, once (a failed start leaves the still)
static bool s_pal_held;          // stopped while hidden: started again when it shows
static int64_t s_pal_try;
static void pal_live_watch(int64_t now)
{
    bool shown = false;   // no big pal over the strip (27 Dec; its image object gone 28 Dec): never streamed
    bool due = vc_pal_live_due(s_phase == VC_REC, s_in_chat, s_have_pal, shown, cam_alert_showing(), s_call, draw_busy());
    if (!due && vcpal_streaming()) {
        pal_live_off();
        s_pal_held = true;
        use_log("vchat: moving pal stopped, out of sight (~367 KB PSRAM back)");
    } else if (due && s_pal_held && !vcpal_busy() && now - s_pal_try >= 250) {   // (its task has let go)
        s_pal_try = now;
        s_pal_held = false;
        bool on = vcpal_start();
        use_log("vchat: moving pal %s, in sight again", on ? "back" : "not back (the still)");
    }
}
static void pal_live_step(void)
{
    const lv_image_dsc_t *d = vcpal_frame();
    if (!d || !s_have_pal) return;
    s_pal_live = d;   // (nothing shows it since 27 Dec: pal_live_watch never starts it)
}

// the pills' box in the band last drawn (band coords, inclusive): a band-only refresh takes it and the new one
static int s_wave_rect[4] = { 0, 0, VC_BAND_W - 1, VC_BAND_H - 1 };
static void render_strip_at(int64_t now, bool part);
static void render_strip(int64_t now) { render_strip_at(now, false); }
static void render_strip_at(int64_t now, bool part)
{
    uint16_t *px = pic_rgb(&s_strip_pic);
    pic_clear(&s_strip_pic);   // colour and alpha: clear between the pills, the glass behind shows
    float frac = vc_strip_frac(&s_strip, now);
    uint16_t white = c565(s_call && live_speaking() ? VC_PUFFS_RGB : VC_STRIP_RGB);   // (held between two words)
    float r = VC_PILL_W / 2.0f;
    for (int i = 0; i < VC_HIST; i++) {
        float x = vc_pill_x(i, frac);
        if (!vc_pill_shown(x)) continue;
        float lv = s_strip.hist[i] / 255.0f;
        float half = vc_pill_h(lv, VC_PILL_W, VC_PILL_MAXH) / 2.0f - r;
        float bx = x - VC_BAND_X, by = VC_Y - VC_BAND_Y;
        vc_capsule(px, pic_a(&s_strip_pic), VC_BAND_W, VC_BAND_H, bx, by - half, bx, by + half, r, white, vc_pill_alpha(x, lv));
    }
    int nr[4];
    bool any = vc_strip_rect(s_strip.hist, frac, nr);
    // only the pills' box, the last one's and this one's (27 Dec evening; not while the bar slides: its translate)
    if (part && s_ov && lv_obj_get_style_translate_y(s_ov, LV_PART_MAIN) == 0) {
        lv_area_t c, a;
        lv_obj_get_coords(s_strip_img, &c);
        int u[4] = { s_wave_rect[0], s_wave_rect[1], s_wave_rect[2], s_wave_rect[3] };
        if (any) {
            if (nr[0] < u[0]) u[0] = nr[0];
            if (nr[1] < u[1]) u[1] = nr[1];
            if (nr[2] > u[2]) u[2] = nr[2];
            if (nr[3] > u[3]) u[3] = nr[3];
        }
        a = (lv_area_t){ c.x1 + u[0], c.y1 + u[1], c.x1 + u[2], c.y1 + u[3] };
        lv_obj_invalidate_area(s_strip_img, &a);
    } else {
        lv_obj_invalidate(s_strip_img);
        any = false;   // (the whole band went: the next box starts from all of it)
    }
    if (any) memcpy(s_wave_rect, nr, sizeof(nr));
    else s_wave_rect[0] = 0, s_wave_rect[1] = 0, s_wave_rect[2] = VC_BAND_W - 1, s_wave_rect[3] = VC_BAND_H - 1;
}

// The strip with the face (27 Dec, "talkbar 1": the face's loop 7.6 -> 10-15 s, its card reads 7 -> 36-98 ms a frame):
// redrawn at the 60 a second tick it was a refresh of its glass between every face frame, so it went with the face's
// frames alone (~15 a second; 27 Dec: the waveform had become less smooth). Since
// talkbar-te the bar's glass is a stored copy and face frames skip its middle: over a playing face on home the band
// has its own refreshes again (vc_wave_face_step, VC_STRIP_FACE_HZ), each only the pills' box, drawn at the refresh's
// start (its time, so the slide is even at any rate), no glass capture or blur (ui_frost), nothing under it drawn (the
// cover below); folded into a face frame's refresh when one is waiting or due. Otherwise at the tick, as before.
// "talkbar wave 0" holds it still (the screen pass splits the cost).
static bool s_strip_want, s_wave_frozen, s_wave_home;
static int64_t s_face_seen, s_wave_last, s_fold_ms, s_wave_t0;
static uint32_t s_wave_n[3], s_wave_cov, s_wave_q0;   // own refreshes, with face frames, at the tick; strips covered
static void refr_start_cb(lv_event_t *e)
{
    (void)e;
    bool face = sprites_face_frame_waiting();
    int64_t now = esp_timer_get_time() / 1000;
    if (face) s_face_seen = now;
    if (s_strip_want && s_phase == VC_REC && s_strip_img) {
        if (s_fold_ms || face) s_wave_last = now;   // (its own: timed from the tick that asked, even at 30)
        s_strip_want = false;
        s_fold_ms = 0;
        s_wave_n[face ? 1 : 0]++;
        vc_strip_tick(&s_strip, now);   // (its step may be due since the tick)
        render_strip_at(now, true);
    }
}
static void strip_step(int64_t now, bool on_home)
{
    if (s_wave_frozen) return;
    s_wave_home = on_home;
    if (!vc_strip_face_sync(on_home, now, s_face_seen)) {   // Messages, a still face: every tick
        s_strip_want = false;
        s_fold_ms = 0;
        s_wave_n[2]++;
        render_strip_at(now, true);   // (only the pills' box, as over a playing face: the rest of the band is clear)
        return;
    }
    switch (vc_wave_face_step(now, s_wave_last, s_face_seen, s_fold_ms, sprites_face_frame_waiting(), VC_STRIP_FACE_HZ)) {
    case VC_WAVE_NOW: {   // its own refresh: the last box asked for, drawn at that refresh's start
        s_fold_ms = 0;
        s_wave_last = now;
        s_strip_want = true;
        lv_area_t c;
        lv_obj_get_coords(s_strip_img, &c);
        lv_area_t a = { c.x1 + s_wave_rect[0], c.y1 + s_wave_rect[1], c.x1 + s_wave_rect[2], c.y1 + s_wave_rect[3] };
        lv_obj_invalidate_area(s_strip_img, &a);
        break;
    }
    case VC_WAVE_FOLD:   // with the face frame's refresh (any refresh that comes first)
        if (!s_fold_ms) s_fold_ms = now;
        s_strip_want = true;
        break;
    default:
        break;
    }
}

// The band's cover (27 Dec evening): the last child of home's screen, the band's size, drawing nothing. In the waveform's
// own refreshes over a playing face it answers "covered" (ui_frost_covers: the bar's stored glass is drawn whole over it),
// so LVGL draws nothing of the screen under the band: no face, no clock; only the bar's row copy and the pills.
static lv_obj_t *s_cover;
static uint32_t s_cover_r;
static void cover_cb(lv_event_t *e)
{
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res == LV_COVER_RES_MASKED || s_phase != VC_REC || s_in_chat || !s_wave_home) return;
    if (!ui_frost_covers(info->area)) return;
    info->res = LV_COVER_RES_COVER;
    if (s_cover_r != s_renders) { s_cover_r = s_renders; s_wave_cov++; }
}
static void cover_gone(lv_event_t *e) { (void)e; s_cover = NULL; }
static void cover_make(void)
{
    if (s_cover || !lv_screen_active()) return;
    s_cover = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_cover);
    lv_obj_add_flag(s_cover, LV_OBJ_FLAG_FLOATING);   // (no scroll, no layout)
    lv_obj_remove_flag(s_cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_cover, VC_BAND_W, VC_BAND_H);
    lv_obj_set_pos(s_cover, VC_BAND_X, VC_BAND_Y);
    lv_obj_add_event_cb(s_cover, cover_cb, LV_EVENT_COVER_CHECK, NULL);
    lv_obj_add_event_cb(s_cover, cover_gone, LV_EVENT_DELETE, NULL);
}
static void cover_drop(void)
{
    if (s_cover) lv_obj_delete(s_cover);   // (cover_gone clears it)
    s_cover = NULL;
}
static void wave_count_begin(int64_t now)
{
    memset(s_wave_n, 0, sizeof(s_wave_n));
    s_wave_cov = 0;
    s_wave_q0 = ui_frost_quiet_refreshes();
    s_wave_t0 = now;
}
// battery.log, every 5 s of a turn: the band's flushes a second (the device measure for VC_STRIP_FACE_HZ)
static void wave_count_log(int64_t now)
{
    int ms = (int)(now - s_wave_t0);
    if (ms < 5000) return;
    uint32_t n = s_wave_n[0] + s_wave_n[1] + s_wave_n[2];
    use_log("talk: wave %.0f/s (%u own, %u w/ face, %u tick; %u quiet, %u strips covered) %.1f s",
            n * 1000.0f / ms, (unsigned)s_wave_n[0], (unsigned)s_wave_n[1], (unsigned)s_wave_n[2],
            (unsigned)(ui_frost_quiet_refreshes() - s_wave_q0), (unsigned)s_wave_cov, ms / 1000.0f);
    wave_count_begin(now);
}
void voicechat_demo_wave(bool on) { s_wave_frozen = !on; if (on) timer_resume(); }

// in a call you can still scroll and put Messages away: touches go through to it, except on the button
// One look for every turn, Silent or not (owner, 22 Dec 9:23 PM: "chat on silent uses a different waveform and coloring
// ... vs on audio mode. this is confusing"): the call's square on its red circle; in a call it hangs up, in a turn it
// sends. Only whether touches go through differs.
static void call_look(bool on)
{
    if (!s_ov) return;
    hide(s_send_go, true);
    hide(s_send_end, false);
    lv_obj_set_style_bg_color(s_send, lv_color_hex(VC_STOP), 0);
    if (on) lv_obj_remove_flag(s_ov, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_add_flag(s_ov, LV_OBJ_FLAG_CLICKABLE);
}

static void rise_y(void *o, int32_t y);
static void join_w(void *o, int32_t w);
static void overlay_off(void)
{
    call_look(false);
    cover_drop();
    lv_anim_delete(s_cap, join_w);   // (cut short: the whole bar for a call's rise)
    ui_frost_bar_show(s_cap, VC_CAP_W);
    pal_live_off();
    s_pal_held = false;
    hide(s_ov, true);
    lv_anim_delete(s_ov, rise_y);
    if (s_ov) { rise_y(s_ov, 0); lv_obj_move_background(s_ov); }
    lv_obj_set_style_bg_opa(s_ov, LV_OPA_COVER, 0);
    hide(s_cap, true);
    s_in_chat = false;
    vc_hold(false);
    s_phase = VC_IDLE;
}

// The strip and its pill rise from the bottom over Messages, dots only, ahead of the mic (Tell Puffs on a video, owner
// 20 Dec 6:19 PM). The recording takes over in the same place; it never comes: gone after VC_RISE_WAIT_MS.
#define VC_RISE_MS      260
#define VC_RISE_PX      140
#define VC_RISE_WAIT_MS 3000
static void rise_y(void *o, int32_t y) { lv_obj_set_style_translate_y(o, y, 0); }
static void rise_begin(int64_t now)
{
    vc_strip_reset(&s_strip, now);
    render_strip(now);
    s_in_chat = true;
    lv_obj_set_style_bg_opa(s_ov, LV_OPA_TRANSP, 0);
    hide(s_cap, false);
    hide(s_strip_img, false);
    hide(s_send, false);
    hide(s_listen, true);   // it says so once it is
    lv_obj_move_foreground(s_ov);   // over the video on its way down
    hide(s_ov, false);
    call_look(s_call);
    s_phase = VC_RISE;
    s_t0 = now;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_ov);
    lv_anim_set_exec_cb(&a, rise_y);
    lv_anim_set_values(&a, VC_RISE_PX, 0);
    lv_anim_set_duration(&a, VC_RISE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    rise_y(s_ov, VC_RISE_PX);
}
void voicechat_rise(void)   // display lock held
{
    if (!s_on || s_phase != VC_IDLE) return;
    build();   // (made at the first talk, 28 Dec)
    if (!s_built) return;
    rise_begin(esp_timer_get_time() / 1000);
    timer_resume();
}

// The join (27 Dec): the glass widens from the mic to the left over VC_JOIN_MS, the strip in once it's there. Its
// frames are counted; under VC_JOIN_FPS the bar just appears from then on (until a restart).
static bool s_join_plain;
static int64_t s_join_t0;
static uint32_t s_join_r0;
static void join_w(void *o, int32_t w) { ui_frost_bar_show(o, (int)w); }
static void join_done(lv_anim_t *a)
{
    (void)a;
    hide(s_strip_img, false);
    int ms = (int)(esp_timer_get_time() / 1000 - s_join_t0);
    float fps = ms > 0 ? (s_renders - s_join_r0) * 1000.0f / ms : 0;
    if (fps < VC_JOIN_FPS) s_join_plain = true;
    use_log("vchat join: %.0f fps%s", fps, s_join_plain ? ", the bar appears plainly from now on" : "");
}
static void join_begin(bool risen)
{
    lv_anim_delete(s_cap, join_w);
    ui_frost_bar_show(s_cap, VC_CAP_W);
    if (risen || s_join_plain) return;   // (over a call's rise it's already there)
    hide(s_strip_img, true);
    s_join_t0 = esp_timer_get_time() / 1000;
    s_join_r0 = s_renders;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_cap);
    lv_anim_set_exec_cb(&a, join_w);
    lv_anim_set_values(&a, VC_CAP_H, VC_CAP_W);
    lv_anim_set_duration(&a, VC_JOIN_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, join_done);
    lv_anim_start(&a);
    join_w(s_cap, VC_CAP_H);
}

static volatile bool s_take;   // a recording made while an earlier question is worked on (voicechat_take)
static volatile int s_took;     // how it ended: 1 kept, -1 not
static void rec_begin(bool from_chat, int64_t now)
{
    build();
    if (!s_built) return;
    bool risen = s_phase == VC_RISE;   // already up (and maybe still coming): it goes on from there
    lv_obj_move_background(s_ov);
    vc_strip_reset(&s_strip, now);
    render_strip(now);
    // one look from home and from Messages (27 Dec): the glass bar over the face or the chat, no black record screen
    // and no big pal; the face behind keeps playing on home (27 Dec), held only under Messages (vc_hold below)
    s_in_chat = from_chat;
    s_rec_call = s_call;
    call_look(s_call);
    lv_obj_set_style_bg_opa(s_ov, LV_OPA_TRANSP, 0);
    hide(s_cap, false);
    hide(s_strip_img, false);
    join_begin(risen);
    hide(s_send, false);   // (the mic's one spot, from home and from Messages alike)
    if (!risen) lv_obj_fade_in(s_send, 150, 0);   // the mic becomes the arrow in the same spot: a short crossfade
    hide(s_listen, true);   // no "Listening" in either: Messages says so (one look, 22 Dec 9:23 PM)
    hide(s_ov, false);
    if (!from_chat) home_mic_hide_now();   // the note and the mic go the frame the bar comes (27 Dec), both presses
    if (!from_chat) cover_make();          // the band's cover on home (27 Dec evening)
    wave_count_begin(now);
    vc_hold(from_chat);   // over Messages the face is covered: held. On home it keeps playing behind the glass (27 Dec)
    s_t0 = now;
    // no big pal: the face itself is behind the glass
    s_phase = VC_REC;
    s_pal_held = false;
    meas_begin(now);
    ui_meas_begin("talk bar");   // its join and the whole recording, over home or Messages (tear meter, 27 Dec)
    ui_meas_tag(from_chat ? "over messages" : "over home", NULL);
    ESP_LOGI(TAG, "record screen (%s)", from_chat ? "from Messages" : "from home");
    use_log("vchat: record screen (%s)", from_chat ? "from Messages" : "from home");   // where the new UI is
}

static void leave_begin(int64_t now)   // hung up: the strip goes down the way it came
{
    s_phase = VC_LEAVE;
    s_t0 = now;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_ov);
    lv_anim_set_exec_cb(&a, rise_y);
    lv_anim_set_values(&a, 0, VC_RISE_PX);
    lv_anim_set_duration(&a, VC_RISE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_start(&a);
}

static void rec_end(int64_t now)
{
    if (s_rec_call) meas_end("live call screen", now);   // fps_report.py lists it with the other screens
    else meas_end("vstrip", now);
    ui_meas_end("talk bar");
    if (s_strip.n) {   // one line per recording: how the real mic placed the bars (tuning, 3:22 PM)
        vc_strip_t *t = &s_strip;
        use_log("vstrip levels: %u pills, %u voiced, %u dots, %u over 80%%; voiced mean %.0f%% at %.0f dBFS, peak %.0f, floor %.0f, speech %.0f",
                (unsigned)t->n, (unsigned)t->n_voiced, (unsigned)t->n_dot, (unsigned)t->n_hi,
                t->n_voiced ? 100.0f * t->sum_lvl / t->n_voiced : 0.0f, t->n_voiced ? t->sum_db / t->n_voiced : -90.0f,
                t->max_db, t->floor_db, t->speech_db);
    }
    if (s_rec_call) { s_rec_call = false; leave_begin(now); return; }
    pal_live_off();
    s_pal_held = false;
    bool sent = s_took ? s_took > 0 : talk_busy() && talk_sent_samples() > 0;
    s_took = 0;
    if (!sent || !voices_chat_replies()) {
        overlay_off();
        ESP_LOGI(TAG, "record screen closed (%s)", sent ? "the answer comes on home" : "nothing sent");
        return;
    }
    // as a call's turn ends (one look, 22 Dec 9:23 PM): Messages in place under us, the strip goes down the way it came,
    // and your words come in your bubble as they're heard (no voice message)
    nav_chat_open_now();
    nav_chat_mid_end();
    nav_chat_newest();
    lv_obj_set_style_bg_opa(s_ov, LV_OPA_TRANSP, 0);
    hide(s_send, true);
    hide(s_listen, true);
    leave_begin(now);
}

// ---------------------------------------------------------------- Messages' own bits
static lv_obj_t *s_sheet, *s_mic, *s_mic_ring;
static bool s_chat_built;
static void mic_cb(lv_event_t *e)
{
    (void)e;
    app_post(EV_PTT_START, 3);   // as the talk button: record (or, mid-answer, cut in)
}
static void ring_exec(void *o, int32_t v) { lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0); }
// Messages' mic: the home mic's own glass, spot and size (3:25 PM: "the same position as the microphone on the home
// screen"; one clear look since 27 Dec, ui_frost_clear)

static void chat_build(void)
{
    if (s_chat_built || !s_sheet) return;   // (not waiting for the strip: that's made at the first talk, 28 Dec)
    s_mic_ring = circle(s_sheet, VC_RING_D, VC_PULSE);   // (+10, not +14, since the 84 px glass: inside the round rim)
    lv_obj_set_pos(s_mic_ring, VC_MSG_MIC_X - VC_RING_D / 2, VC_MSG_MIC_Y - VC_RING_D / 2);
    lv_obj_set_style_bg_opa(s_mic_ring, LV_OPA_TRANSP, 0);
    s_mic = ui_frost_button(s_sheet, HOME_BTN_D, VC_MSG_MIC_X, VC_MSG_MIC_Y, &vc_icon_mic, &ui_frost_clear);
    lv_obj_add_flag(s_mic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_mic, 12);
    lv_obj_add_event_cb(s_mic, mic_cb, LV_EVENT_CLICKED, NULL);
    ui_press_add(s_mic);
    ui_frost_press_white(s_mic);
    hide(s_mic_ring, true);
    hide(s_mic, true);
    s_chat_built = true;
}

static bool bar_shown(void) { return s_ov && !lv_obj_has_flag(s_ov, LV_OBJ_FLAG_HIDDEN); }
static void chat_tick(int64_t now, bool chat_open)
{
    if (!s_chat_built) return;
    bool on = s_on;
    hide(s_mic, !on || bar_shown());   // while you talk the bar's end takes its place (27 Dec); never neither (29 Dec)
    // the mic pulses while Messages listens for your next turn by itself (hands-free)
    bool pulse = on && s_hf && chat_open && s_phase == VC_IDLE;
    if (pulse == lv_obj_has_flag(s_mic_ring, LV_OBJ_FLAG_HIDDEN)) {
        hide(s_mic_ring, !pulse);
        lv_anim_delete(s_mic_ring, ring_exec);
        lv_obj_set_style_bg_opa(s_mic_ring, LV_OPA_TRANSP, 0);
        if (pulse) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, s_mic_ring);
            lv_anim_set_exec_cb(&a, ring_exec);
            lv_anim_set_values(&a, 0, 90);
            lv_anim_set_duration(&a, 1000);
            lv_anim_set_reverse_duration(&a, 1000);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
            lv_anim_start(&a);
        }
    }
}

// ---------------------------------------------------------------- the tick, and its idle pause
static lv_timer_t *s_timer;
static volatile bool s_paused, s_wake_req;   // a wake asked for since the tick began: no pause this time
// Nothing moving: the tick stops (no 60 a second wake-ups at rest). Lock held (a timer callback).
static void timer_pause(void)
{
    if (!s_timer || s_paused || s_wake_req) return;
    s_paused = true;   // first, then a last look: a wake in between either sees this or is seen here
    __sync_synchronize();
    if (s_wake_req) { s_paused = false; return; }
    lv_timer_pause(s_timer);
}
// Something may move: the tick runs again at once. Any task; the lock only when it's paused.
static void timer_resume(void)
{
    s_wake_req = true;   // (a tick deciding to pause right now sees it)
    __sync_synchronize();
    if (!s_timer || !s_paused) return;
    bsp_display_lock(-1);
    if (s_paused) {
        s_paused = false;
        lv_timer_resume(s_timer);
        lv_timer_ready(s_timer);
    }
    bsp_display_unlock();
}
void voicechat_wake(void) { timer_resume(); }

static void tick(lv_timer_t *tm)
{
    (void)tm;
    s_wake_req = false;   // what woke us is looked at below; a wake from here on keeps the next tick
    int64_t now = esp_timer_get_time() / 1000;
    if (!s_on) {   // switched off: everything goes (nothing of this stays on screen in Classic)
        if (s_phase != VC_IDLE) overlay_off();
        chat_tick(now, false);
        vcface_tick(now, false, false);   // Pals home (or Watch) back
        release();                        // and its memory (Classic holds no UI v2 buffers)
        if (vc_can_pause(false, s_phase == VC_IDLE, false, false, false, false, true))
            timer_pause();
        return;
    }
    // the strip and its overlay (~41 KB of picture, ~12 objects) are made at the first talk (rec_begin, voicechat_rise),
    // not at boot (28 Dec)
    chat_build();
    vcface_tick(now, true, s_phase != VC_IDLE);   // v2: the playground's home face
    if (s_phase == VC_IDLE) {
        bake(now);
        // (28 Dec: no moving copy made here any more. A new face's first show read its whole file and wrote ~7.5 MB
        // beside it for ~17 s, home at ~13 fps meanwhile, and nothing has shown that copy since 27 Dec)
    }
    bool chat = nav_chat_open();
    // Messages going down with the strip over it: the strip goes this tick, before the sheet uncovers home (owner,
    // 21 Dec 2:09 PM: it showed on home for a moment). The rest ends as before, out of sight; Messages springs back up
    // instead: the strip is back with it (vc_bar_away, 29 Dec)
    if (s_phase != VC_IDLE && s_ov) {
        bool was = !bar_shown();
        bool away = vc_bar_away(was, s_in_chat, nav_chat_leaving(), chat && nav_sheet_covers_home(), s_phase == VC_LEAVE);
        hide(s_ov, away);
        if (away != was) use_log(away ? "vchat: strip hidden as Messages went down" : "vchat: strip back, Messages is up again");
    }
    // listening for two ticks running: a tapped answer (talk_start_text) opens and closes the mic
    // in the same breath, and must never flash the record screen
    static int seen;
    // (a call from home: on home too, until its first words open Messages, 27 Dec)
    bool raw = talk_listening() || s_asking || s_take || s_demo ||
               (s_call && !s_hanging && (chat || s_call_home));   // the follow-up window too, on home and in Messages (3:37 PM)
    seen = raw ? seen + 1 : 0;
    bool listening = seen >= 2 || (raw && s_phase != VC_IDLE);
    if (s_phase == VC_LEAVE && (listening || now - s_t0 > VC_RISE_MS)) overlay_off();
    if (s_phase == VC_RISE && !listening && now - s_t0 > VC_RISE_WAIT_MS) overlay_off();
    if (listening && (s_phase == VC_IDLE || s_phase == VC_RISE)) rec_begin(chat, now);   // (it builds the strip the first time)
    else if (!listening && s_phase == VC_REC) rec_end(now);

    if (s_phase == VC_REC) {
        if (chat) s_in_chat = true;   // Messages opened under the bar (your first words): it goes with Messages from here
        vc_hold(chat);                // the face holds still only once Messages covers it
        // the start chime isn't you (owner photo, 19 Dec 11:24 AM: full-height bars from it): while a chime
        // is asked for or playing, and 150 ms after its real end (audio.c), the strip gets quiet dots
        // (12:53 PM: the RMS of each 85 ms, placed between the tracked floor and speech level, vc_strip_level)
        float puffs;
        bool speaks = s_call && vc_puffs_speaks(live_puffs_level(&puffs), puffs);   // in a call: Puffs while it's heard, else you
        vc_strip_who(&s_strip, speaks);
        float db = speaks ? puffs : audio_chime_done(VC_CHIME_TAIL_MS) ? audio_level_dbfs() : -90.0f;
        if (s_demo) db = (now % 900) < 560 ? -30.0f + 9.0f * sinf(now / 41.0f) : -64.0f;   // a made-up voice: syllables, gaps
        vc_strip_feed_db(&s_strip, db);
        vc_strip_tick(&s_strip, now);
        // in a call the messages move while it runs: both together were 10-11 fps (21 Dec), so it holds still for those 0.4 s
        if ((!s_call || !nav_chat_glide_off()) && !s_folding) strip_step(now, !chat && !s_in_chat);   // (and while your voice message folds)
        pal_live_watch(now);   // out of sight: stopped and freed; back in sight: again
        wave_count_log(now);
        pal_live_step();
        if (now - s_m_log >= 3000) {   // a long turn: a line every 3 s too (serial only)
            uint32_t n = s_renders - s_m_r0;
            ESP_LOGI(TAG, "vstrip: %.0f fps so far", n * 1000.0f / (now - s_m_t0));
            s_m_log = now;
        }
    }
    fold_tick(now);
    chat_tick(now, chat);
    static fail_neither_t neither;   // as it is on the screen, whatever hid them (7:20 AM, 29 Dec)
    bool up = chat && nav_sheet_covers_home() && !nav_chat_leaving();
    if (fail_neither(&neither, up, s_ov && lv_obj_is_visible(s_ov), s_mic && lv_obj_is_visible(s_mic), now))
        use_log("vchat: fault: Messages is up with no talking bar and no microphone (phase %d, call %d)", (int)s_phase, s_call);
    const char *pal = sprites_pal();
    bool pal_settled = !sprites_active() || !pal || (!s_place_due && (!strcmp(pal, s_baked_pal) || now < s_bake_retry));
    if (vc_can_pause(true, s_phase == VC_IDLE, talk_busy(), raw, s_hf,
                     nav_talking_hook && nav_talking_hook(), pal_settled) && !fail_looking(&neither, now))
        timer_pause();
}

// ---------------------------------------------------------------- your voice message in a call
// As in 81e33c1f: the 24 newest pills fold out of the strip into your blue bubble (vc_fold_at, UI_MOTION_FOLD_MS,
// vc_ease); the bubble holds them as a 118x28 wave until your words fade in over it as it grows to their size. New
//: it happens in a live call when your voice ends with no words yet (live_chat.c, live_wave_step); the strip
// stays up and holds still while the fold flies. Its 252x52 picture is taken at the first fold of a call and given back
// after; without the memory the bubble is just there.
static void row_del_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == s_hidden_row) s_hidden_row = NULL;
}
static void row_show(void)
{
    if (!s_hidden_row) return;
    lv_obj_remove_event_cb_with_user_data(s_hidden_row, row_del_cb, NULL);
    lv_obj_remove_local_style_prop(s_hidden_row, LV_STYLE_OPA, 0);
    s_hidden_row = NULL;
}
static void row_hide(lv_obj_t *row)
{
    if (!row || row == s_hidden_row) return;
    row_show();
    s_hidden_row = row;
    lv_obj_set_style_opa(row, LV_OPA_TRANSP, 0);   // see-through: the row cache leaves it alone too
    lv_obj_add_event_cb(row, row_del_cb, LV_EVENT_DELETE, NULL);
}
static void wave_render(vpic_t *p, const uint8_t *lv)
{
    pic_clear(p);
    vc_pills(pic_rgb(p), pic_a(p), pic_w(p), pic_h(p), lv, VC_WAVE_PILLS, pic_w(p) / 2.0f, pic_h(p) / 2.0f,
             VC_FOLD_PITCH, VC_FOLD_PILL_W, VC_FOLD_MAXH, 0xFFFF);
    lv_image_cache_drop(&p->dsc);
}
static void fold_frame(float e)
{
    vc_fold_t f;
    vc_fold_at(e, s_bx, s_by, &f);
    vpic_t *p = &s_fold_pic;
    pic_clear(p);
    float W = pic_w(p), H = pic_h(p), r = f.box_h / 2.0f, half = f.box_w / 2.0f - r;
    vc_capsule(pic_rgb(p), pic_a(p), (int)W, (int)H, W / 2 - half, H / 2, W / 2 + half, H / 2, r, c565(VC_BLUE), f.box_a);
    vc_pills(pic_rgb(p), pic_a(p), (int)W, (int)H, s_fold_lv, VC_WAVE_PILLS, W / 2, H / 2, f.pitch, f.pill_w, f.maxh, 0xFFFF);
    lv_obj_set_pos(s_fold_img, (int32_t)lroundf(f.cx - W / 2), (int32_t)lroundf(f.cy - H / 2));
    lv_obj_invalidate(s_fold_img);
}
static void fold_end(int64_t now)
{
    int ms = (int)(now - s_fold_t0);
    uint32_t n = s_renders - s_fold_r0;
    if (ms >= 200) use_log("vchat fold: %.0f fps (%u frames in %.1f s)", n * 1000.0f / ms, (unsigned)n, ms / 1000.0f);
    ui_meas_end("talk bar fold");
    s_folding = false;
    if (s_fold_img) hide(s_fold_img, true);
    row_show();   // your bubble takes over
}
static void fold_tick(int64_t now)
{
    if (s_folding) {
        float t = (now - s_fold_t0) / (float)VC_SEND_MS;
        if (t >= 1 || s_phase != VC_REC || !s_ov || lv_obj_has_flag(s_ov, LV_OBJ_FLAG_HIDDEN)) fold_end(now);
        else fold_frame(vc_ease(t));
    } else if (!s_call && s_fold_pic.buf) {   // the call is over: its picture goes back
        if (s_fold_img) { lv_obj_delete(s_fold_img); s_fold_img = NULL; }
        lv_image_cache_drop(&s_fold_pic.dsc);
        heap_caps_free(s_fold_pic.buf);
        s_fold_pic.buf = NULL;
    }
}
static void wave_del_cb(lv_event_t *e)
{
    vpic_t *p = lv_event_get_user_data(e);
    if (lv_event_get_target(e) == s_wave) s_wave = NULL;
    if (p) {
        lv_image_cache_drop(&p->dsc);
        heap_caps_free(p->buf);
        free(p);
    }
}
lv_obj_t *voicechat_wave_bubble(lv_obj_t *bubble)
{
    vpic_t *p = calloc(1, sizeof(*p));
    if (!p || !pic_alloc(p, VC_WAVE_W, VC_WAVE_H, true)) { free(p); return NULL; }   // the typing dots then
    vc_wave_from_strip(&s_strip, s_fold_lv);   // the 24 newest pills: the voice just heard
    if (s_wave_sample)                          // the screen pass (no voice): a spoken-looking shape
        for (int i = 0; i < VC_WAVE_PILLS; i++) s_fold_lv[i] = (uint8_t)(60 + 150 * (i % 7 < 4 ? i % 7 : 7 - i % 7) / 3 % 196);
    wave_render(p, s_fold_lv);
    lv_obj_t *im = pic_obj(bubble, p);
    lv_obj_set_user_data(im, p);
    lv_obj_add_event_cb(im, wave_del_cb, LV_EVENT_DELETE, p);
    s_wave = im;
    return im;
}
bool voicechat_wave_fold(void)
{
    if (!s_wave || !s_call || !s_ov || s_phase != VC_REC || s_folding || lv_obj_has_flag(s_ov, LV_OBJ_FLAG_HIDDEN) ||
        !nav_chat_open())
        return false;   // Messages isn't showing: the bubble is just there
    if (!s_fold_pic.buf && !pic_alloc(&s_fold_pic, VC_FOLD_IMG_W, VC_FOLD_IMG_H, true)) {
        use_log("vchat fold: no PSRAM for its picture (%u KB largest), the bubble without it",
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return false;
    }
    if (!s_fold_img) s_fold_img = pic_obj(s_ov, &s_fold_pic);
    lv_obj_t *bub = lv_obj_get_parent(s_wave);
    lv_obj_update_layout(bub);
    lv_area_t a;
    lv_obj_get_coords(bub, &a);
    s_bx = (a.x1 + a.x2 + 1) / 2.0f;
    s_by = (a.y1 + a.y2 + 1) / 2.0f - nav_chat_glide_off();   // where it will rest
    if (s_by < 0 || s_by > 466 || s_bx < 0 || s_bx > 466) {   // not on screen (scrolled): where it would rest
        s_bx = 426 - (VC_WAVE_W + 2 * VC_BUB_PAD_X) / 2.0f;
        s_by = 466 - VC_CHAT_PAD_BOTTOM - VC_BUB_H / 2.0f;
    }
    row_hide(lv_obj_get_parent(bub));   // it lands with the fold
    hide(s_fold_img, false);
    lv_obj_move_foreground(s_fold_img);
    s_folding = true;
    ui_meas_begin("talk bar fold");   // into your bubble (tear meter, 27 Dec)
    s_fold_t0 = esp_timer_get_time() / 1000;
    s_fold_r0 = s_renders;
    fold_frame(0);
    timer_resume();
    return true;
}
static void words_exec(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }
static void words_done(lv_anim_t *a) { lv_obj_remove_local_style_prop(a->var, LV_STYLE_OPA, 0); }
// the bubble grows from the voice message's size to the words' (450 ms) as they fade in, instead of jumping. Its old
// size is held now; once the words are set (the next LVGL pass) its new size is measured and it eases there, then goes
// back to fitting its content.
static lv_obj_t *s_grow;
static int32_t s_gw0, s_gh0, s_gw1, s_gh1;
static void grow_exec(void *o, int32_t v)
{
    lv_obj_set_size(o, s_gw0 + (s_gw1 - s_gw0) * v / 1000, s_gh0 + (s_gh1 - s_gh0) * v / 1000);
}
static void grow_done(lv_anim_t *a)
{
    lv_obj_set_size(a->var, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    if (a->var == s_grow) s_grow = NULL;
}
static void grow_del_cb(lv_event_t *e)
{
    if (lv_event_get_target(e) == s_grow) s_grow = NULL;
}
static void grow_start(void *bub)
{
    if (bub != s_grow || !lv_obj_is_valid(bub)) return;
    lv_obj_set_size(bub, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_update_layout(bub);
    s_gw1 = lv_obj_get_width(bub);
    s_gh1 = lv_obj_get_height(bub);
    lv_obj_set_size(bub, s_gw0, s_gh0);   // (no frame drawn in between)
    if (s_gw1 == s_gw0 && s_gh1 == s_gh0) { lv_obj_set_size(bub, LV_SIZE_CONTENT, LV_SIZE_CONTENT); s_grow = NULL; return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bub);
    lv_anim_set_exec_cb(&a, grow_exec);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, VC_WORDS_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_completed_cb(&a, grow_done);
    lv_anim_start(&a);
}
static void bubble_grow(lv_obj_t *bub)
{
    if (!bub || s_grow == bub) return;
    if (s_grow && lv_obj_is_valid(s_grow)) { lv_anim_delete(s_grow, grow_exec); lv_obj_set_size(s_grow, LV_SIZE_CONTENT, LV_SIZE_CONTENT); }
    s_gw0 = lv_obj_get_width(bub);   // as last drawn: the voice message's size
    s_gh0 = lv_obj_get_height(bub);
    if (s_gw0 <= 0 || s_gh0 <= 0) { s_grow = NULL; return; }
    s_grow = bub;
    lv_obj_set_size(bub, s_gw0, s_gh0);   // the words go in, the bubble keeps its size (they're clipped)
    lv_obj_remove_event_cb(bub, grow_del_cb);
    lv_obj_add_event_cb(bub, grow_del_cb, LV_EVENT_DELETE, NULL);
    lv_async_call(grow_start, bub);
}
void voicechat_words_in(lv_obj_t *label)
{
    bubble_grow(lv_obj_get_parent(label));
    if (!s_folding) row_show();   // (the fold shows it when it lands)
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, label);
    lv_anim_set_exec_cb(&a, words_exec);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_duration(&a, VC_WORDS_MS);
    lv_anim_set_completed_cb(&a, words_done);
    words_exec(label, 0);
    lv_anim_start(&a);
}

// ---------------------------------------------------------------- hooks
void voicechat_set_asking(bool asking)
{
    bool was = s_asking;
    s_asking = asking;
    if (asking && !was) timer_resume();
}
void voicechat_take(bool on, bool sent)
{
    s_took = on ? 0 : sent ? 1 : -1;
    s_take = on;
    timer_resume();
}
void voicechat_call_home(bool on) { s_call_home = on; timer_resume(); }
void voicechat_demo(bool on) { s_demo = on; if (!on) s_wave_frozen = false; timer_resume(); }
void voicechat_live(bool on)
{
    s_call = on;
    s_hanging = false;
    if (!on) s_call_home = false;
    timer_resume();
    if (!on || s_call_home) return;   // from home: the bar joins from the mic as for any press, no rise (27 Dec)
    bsp_display_lock(-1);
    voicechat_rise();   // up from the bottom at once; it moves with your voice as soon as Messages is there
    bsp_display_unlock();
}
void voicechat_handsfree(bool armed)
{
    bool was = s_hf;
    s_hf = armed;
    if (armed != was) timer_resume();
}
void voicechat_chat_attach(lv_obj_t *sheet) { s_sheet = sheet; timer_resume(); }

// ---------------------------------------------------------------- the setting
bool voicechat_on(void) { return s_on; }

static void start(void)
{
    if (s_timer) { timer_resume(); return; }
    s_timer = lv_timer_create(tick, 16, NULL);   // ~60 a second: the strip slides a pixel or two each
}

void voicechat_set(bool on)
{
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_u8(n, "chat_style", on ? 1 : 0);
        nvs_commit(n);
        nvs_close(n);
    }
    if (s_on == on) return;
    s_on = on;
    ESP_LOGI(TAG, "UI: %s", on ? "UI v2" : "Classic");
    use_log("voice chat: %s", on ? "voice strip" : "classic");
    if (on) start();   // the tick builds what it needs; off, it takes it all down (and then pauses)
    else timer_resume();
}

void voicechat_init(void)
{
    // UI v2 always: Classic is gone (owner, 21 Dec 7:13 PM: "Get rid of the classic homepage experience"), whatever
    // NVS chat_style still says from before
    s_on = true;
    start();
    ESP_LOGI(TAG, "UI: %s", s_on ? "UI v2" : "Classic");
}
