// nav.c: Screens beyond the home critter, and swipe gestures between them.
// (the header, nav.h, describes how it is used)
#include "ui_gone.h"
#include "ui_touch_tick.h"
#include "montserrat_cut.h"
#include "ui_drain.h"   // what's under it, drawn first: at most 1 s (27 Dec freezes)
#include "nav.h"
#include "psram_top.h"
#include "lockwatch.h"
#include "take_queue.h"
#include "ui_status.h"
#include "ui_press.h"
#include "ui_drag.h"
#include "ui_pager.h"
#include "drag_logic.h"
#include "pals_logic.h"
#include "pal_fast_logic.h"   // the sheet's pictures drawn scaled while it moves: plain rows, no transform (27 Dec)
#include "face_show_logic.h"   // "face <name>": a face shown on home, never saved
#include "fbtrace.h"
#include "ui_fps.h"
#include "ui_arcbar.h"
#include "ui_meas.h"
#include "perf.h"
#include "ui_backdrop.h"
void mem_mark(const char *what);   // main.c: PSRAM audit line
#include "cJSON.h"
#include "wake.h"
#include "voices.h"
#include "watch.h"
#include "music.h"
#include "cam_alert.h"   // cam_alert_showing: the player over an app has its own swipes
#include "draw.h"
#include "draw_logic.h"
#include "draw_wait.h"
#include "draw_wait_logic.h"
#include "music_logic.h"
#include "esp_attr.h"   // EXT_RAM_BSS_ATTR (s_de in PSRAM)
#include "esp_memory_utils.h"   // esp_ptr_external_ram
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "avatar.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <sys/stat.h>
#include "bsp/esp-bsp.h"
#include "app.h"
#include "audio.h"
#include "haptic.h"
#include "haptic_lab.h"
#include "ui_motion.h"
#include "ui_shot.h"
#include "ui_slide.h"
#include "speaker_tiles.h"
#include "cameras_app.h"
#include "gallery.h"
#include "gallery_talk.h"
#include "gallery_menu.h"
#include "force_app.h"
#include "music_ask_card.h"
#include "touch_note.h"
#include "touch_sig.h"
#include "touch_note_logic.h"   // TN_*
#include "vnotes_app.h"
#include "live_app.h"
#include "bell_anim.h"
#include "ui_micro.h"
#include "sprites.h"
#include "arena.h"   // arena_lend: the face's frame blocks lent while an app covers home (logged)
#include "icons_inflate.h"   // the drawer's icons, inflated while it shows
#include "gesture_physics.h"
#include "ui_grow.h"
#include "icon_sun.h"
#include "bright_learn.h"
#include "rest_level.h"
#include "first_room.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <ctype.h>
#include <dirent.h>
#include "power.h"
#include "storage.h"
#include "remind.h"
#include "sync.h"
#include "wifi_roam_logic.h"
#include "mac_status.h"
#include "mailcal.h"
#include "live.h"
#include "sheet_split_logic.h"   // "sheet messages: first frame N ms, then F fps" (28 Dec)
#include "calm_call_logic.h"   // the Tell Puffs fold settling: the face's return and the older rows wait (28 Dec)
#include "sonos_find.h"
#include "talk.h"
#include "weather_card.h"
#include "place_card.h"
#include "event_logic.h"
#include "place_logic.h"
#include "sheet_rest.h"
#include "panel_logic.h"   // the open app and the one under it (no panel left showing unowned)
#include "home_mic.h"
#include "weather_turn_logic.h"   // a weather turn: the card alone, the 300 ms word hold
#include "esp_attr.h"
#include "voicechat.h"
#include "ui_frost.h"   // talkbar blur 0/1
#include "home_picker_logic.h"
#include "home_picker.h"   // hold home: the faces as cards (29 Dec)
#include "press_force.h"
#include "sheet_hold_logic.h"   // Messages quiet (27 Dec evening)
#include "display/lv_display_private.h"   // inv_areas: the area a Messages motion really draws
#include "mycal.h"
#include "now.h"
#include "now_scroll.h"
#include "talk_home_logic.h"
#include "use_log.h"
#include "chat_bands_logic.h"   // the shared gradient held only while a view of it shows (27 Dec)
#include "mem_note.h"
#include "mem_rescue.h"
#include "bigbuf.h"
#include "esp_app_desc.h"   // Settings > General > Version
#include "ui_status_logic.h"   // the low-battery rule, shared with the status strip
#include "camplay.h"
#include "cam_alert_logic.h"
#include "nvs.h"
#include "board.h"
#include "te_pace_logic.h"   // TE_K_PALS_MOVE: the Pals sheet's moves' TE counts (27 Dec)
#include "esp_wifi.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include "src/core/lv_obj_private.h"
#include "src/core/lv_obj_event_private.h"   // lv_cover_check_info_t: an opaque box says COVER over the base class
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include "test.h"
#include "chat_fmt_logic.h"
#include "drawer_edit_logic.h"
#include "esp_random.h"
#include "screen_pass.h"
#include "toast_logic.h"

// Inter (rsms/inter v4.1, SIL OFL): iOS-like bold titles and semibold labels
LV_FONT_DECLARE(inter_bold_28);
LV_FONT_DECLARE(inter_semibold_22);
LV_FONT_DECLARE(inter_regular_22);
LV_FONT_DECLARE(inter_regular_26);
LV_FONT_DECLARE(inter_regular_28);
LV_FONT_DECLARE(inter_semibold_16);
LV_FONT_DECLARE(inter_semibold_20);
LV_FONT_DECLARE(inter_semibold_26);   // big, readable chat text
LV_FONT_DECLARE(inter_semibold_27);   // Settings: the character's name

// palette from the avatar mocks (avatar/nav/)
#define COL_PANEL    0x1C1A18
#define COL_CHIP     0x3A3632
#define COL_TEXT     0xF3EDE4
#define COL_MUTED    0xBDB3A6
#define COL_GREEN    0x2FA764
#define COL_RED      0xFF5A4E
#define COL_GRABBER  0x4A4540
#define COL_CLAUDE   0x1F3D2E
#define COL_TILE     0x34312E
#define COL_TILE_SEL 0x5C5650
#define COL_SEP      0x2A2724
// tray: light grey inset card
#define T_CARD       0xD6D2CD
#define T_GRAB       0xA7A29C
#define T_TILE       0x86817B
#define T_TILE_SEL   0x4E4945
#define T_INK        0x2A2724
#define T_SOON       0x6E6963
#define CHAT_MAX     CONFIG_PUFFS_CHAT_MAX
#define CHAT_LIST_H  466      // the chat runs to the very bottom edge (10 Dec): content scrolls under the round glass
#define CHAT_GRAB_Y  400      // the grabber's swipe zone floats over the bottom of it

static lv_obj_t *s_home, *s_apps, *s_pals, *s_notes, *s_chat_list, *s_settings;
static bool drawer_editing(void);
static void drawer_edit_end(void);   // the drawer's wiggle (after build_apps)
static void drawer_edit_begin(void);

#define CHAT_PAD_TOP_MIN 66
// Voice chat (beta): higher, over its mic and small pal (voicechat.h); Classic keeps the line above
// In a live call the waveform's pill stays up and Messages ends just above it, as far as two bubbles are apart: nothing
// is ever behind it (21 Dec). Your words wait a little lower while you speak: once you pause they
// float up by that much, on the shared curve (ui_motion.c)
#define CHAT_GAP_GROUP  14                               // between senders
#define LIVE_LIST_H (VC_CAP_TOP - CHAT_GAP_GROUP)
#define LIVE_FLOAT_PX 18
static bool s_live_call;
static lv_obj_t *s_faint;               // the label of your words while you speak them
// Messages runs the full height in a call too, under the frosted strip (22 Dec):
// the strip's
// height goes in the bottom pad instead, so the newest words still rest just above it.
#define LIVE_UNDER (CHAT_LIST_H - LIVE_LIST_H)
static inline int chat_pad_bottom_min(void)
{
    if (s_live_call) return LIVE_UNDER + (s_faint ? 0 : LIVE_FLOAT_PX);
    return VC_CHAT_PAD_BOTTOM;
}
#define CHAT_PAD_BOTTOM_MIN chat_pad_bottom_min()
static int kind_of(lv_obj_t *o);
// Anchored at the bottom, like iOS Messages (19 Dec, mockup chat-bottom.png;
// replaces the 10 Dec top-aligned chat and the 17 Dec newest-at-the-middle opening): the
// newest row rests just above the grabber and older ones stack upward, a scroll away. A chat
// shorter than the screen sits low too (the room goes above it). Only a newest row taller than the
// screen (a long weather card) shows its top first, the rest a scroll away.
static int chat_span(void)   // first row's top to the last row's bottom, px (layout up to date)
{
    uint32_t nc = lv_obj_get_child_count(s_chat_list);
    if (!nc) return 0;
    lv_area_t a, z;
    lv_obj_get_coords(lv_obj_get_child(s_chat_list, 0), &a);
    lv_obj_get_coords(lv_obj_get_child(s_chat_list, nc - 1), &z);
    return z.y2 - a.y1;
}
// the pads that put the end of the chat above the grabber, a short chat at the bottom too
// Only what changed (real use, 19 Dec: Messages on the Pals home 21-39 fps): the span doesn't
// depend on the pads, so they are worked out from the rows as laid out and set only when they
// differ. Every open used to set both pads and lay out every row once or twice, in the first frame.
static void chat_pads_bottom(void)
{
    lv_obj_update_layout(s_chat_list);   // nothing to do unless rows changed
    int H = lv_obj_get_height(s_chat_list);
    int room = H - CHAT_PAD_BOTTOM_MIN - chat_span();
    int top = room > CHAT_PAD_TOP_MIN ? room : CHAT_PAD_TOP_MIN;   // short: the room goes above it (and it still follows the finger and bounces)
    bool moved = false;
    if (lv_obj_get_style_pad_top(s_chat_list, 0) != top) { lv_obj_set_style_pad_top(s_chat_list, top, 0); moved = true; }
    if (lv_obj_get_style_pad_bottom(s_chat_list, 0) != CHAT_PAD_BOTTOM_MIN) { lv_obj_set_style_pad_bottom(s_chat_list, CHAT_PAD_BOTTOM_MIN, 0); moved = true; }
    if (moved) lv_obj_update_layout(s_chat_list);
}
// A card taller than the free space in a talk (a place, the calendar, the weather) shows its top, under the status bar, and stays there: more words
// of that answer, "Call ended" and the talk's end don't move it. Your next words, a newer card or your finger do (31 Dec)
static lv_obj_t *s_talk_card;    // this talk's newest card: its row
static lv_obj_t *s_card_row;     // the one held at its top
static bool s_talk_place;        // and it is a place: back in view as the talk ends
static bool s_card_held;
static bool s_card_first;        // it came below your words, before Puffs' answer: that answer lets go of it
// a row in view: its bottom just above the grabber, or its top at the top if it can't fit
static void glide_rest(void);
static void chat_show_row(lv_obj_t *row)
{
    ui_glide_lift(s_chat_list);
    int H = lv_obj_get_height(s_chat_list);
    lv_area_t a, L;
    lv_obj_get_coords(row, &a);
    lv_obj_get_coords(s_chat_list, &L);
    const bool tall = (a.y2 - a.y1) > H - CHAT_PAD_TOP_MIN - CHAT_PAD_BOTTOM_MIN && (!s_live_call || row == s_talk_card);   // (a call follows the words being said; a place's map shows whole, 31 Dec)
    s_card_held = tall && s_live_call;
    if (s_card_held) s_card_row = row;
    int dy = tall
           ? (a.y1 - L.y1) - CHAT_PAD_TOP_MIN               // too tall: from its top
           : (a.y2 - L.y1) - (H - CHAT_PAD_BOTTOM_MIN);     // its bottom above the grabber
    int below = lv_obj_get_scroll_bottom(s_chat_list);
    if (dy > below) dy = below;   // never past the end of the chat
    int above = lv_obj_get_scroll_top(s_chat_list);
    if (dy < -above) dy = -above;   // nor above its start (an older card near the top)
    lv_obj_scroll_by(s_chat_list, 0, -dy, LV_ANIM_OFF);
}
// Whatever was there slides up to make room, on the voice message's curve (20 Dec); only with
// Messages fully out: on its way in it's already moving
static bool chat_fully_out(void);
static const char *s_scroll_why = "";   // what the last scroll_newest did, for the drawing's log line
static void scroll_newest_ms(int ms)
{
    ui_glide_lift(s_chat_list);
    chat_pads_bottom();
    uint32_t nc = lv_obj_get_child_count(s_chat_list);
    if (nc) chat_show_row(lv_obj_get_child(s_chat_list, nc - 1));   // in view at once, glide or not
    s_scroll_why = !ms ? "scrolled (at once)"
                 : !chat_fully_out() ? "not scrolled (Messages not out: at the bottom when it opens)"
                 : voicechat_moving() && !live_busy() ? "not scrolled (voice chat moving: at the bottom)" : "scrolled";
    if (!ms || !chat_fully_out() || (voicechat_moving() && !live_busy())) return;
    if (s_live_call && !s_card_held) ui_glide_go_newest(s_chat_list, ms, LIVE_FLOAT_PX);   // the older ones are there at once
    else ui_glide_go(s_chat_list, ms);
}
static void scroll_newest(void) { scroll_newest_ms(UI_MOTION_GLIDE_MS); }
int nav_chat_glide_off(void) { return ui_glide_off(s_chat_list); }
// Opening Messages: the same, the newest above the grabber (19 Dec: all of Messages)
static void scroll_open_mid(void) { scroll_newest(); }
static int s_chat_count;
// The waiting bubble: a drawing's card is in Messages from the moment it's asked for, the newest
// row at the bottom while it draws (chat_row moves it under anything added), its picture filling it in place
static lv_obj_t *s_wait_clip;   // that card's bubble while it draws, NULL: none

static void pal_live_stop(void);
static void pal_live_arm(void);
static bool s_pals_up;   // the switcher is fully open (its pal may play)
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *box(lv_obj_t *parent, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

// place by centre point, as the mocks give them
static void at(lv_obj_t *o, int cx, int cy)
{
    lv_obj_align(o, LV_ALIGN_CENTER, cx - 233, cy - 233);
}

// Profile slides: animation steps and wall time per slide (the log shows ms/step).
static int64_t s_anim_t0;
static int s_anim_steps;
static void anim_clock_start(void) { s_anim_t0 = esp_timer_get_time(); s_anim_steps = 0; }
static void anim_clock_log(const char *what)
{
    int ms = (int)((esp_timer_get_time() - s_anim_t0) / 1000);
    if (s_anim_steps) ESP_LOGI("nav", "%s: %d steps in %d ms (%d ms/step)", what, s_anim_steps, ms, ms / s_anim_steps);
}
enum { HOLD_SHEET = 1, HOLD_DRAG = 2, HOLD_PANEL = 4, HOLD_CHAT = 16, HOLD_NEAR = 128 };

// Notetaker and Settings are full-screen panels on the home screen that
// slide in and out (like the chat sheet), not separate LVGL screens: a screen
// swap redraws everything at once and stutters. While a panel covers home,
// the fox underneath is hidden so its frames don't cost redraws.
// The open panel and the one it slides in over: kept by panel_logic.c (pl_go, pl_leave, pl_landed, pl_take), read here
// as s_panel and s_prev_panel. Never assigned directly: every change goes through those, so none is left showing unowned
static pl_t s_pl;
#define s_panel      ((lv_obj_t *)s_pl.open)       // the open panel, or NULL on home
#define s_prev_panel ((lv_obj_t *)s_pl.under)      // stays up under a panel sliding over it, then hides

static lv_obj_t *new_screen(void)
{
    lv_obj_t *s = box(s_home, 466, 466, 0, 0x000000);
    lv_obj_center(s);
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);   // touches stop here, not on home
    lv_obj_remove_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s, LV_OBJ_FLAG_HIDDEN);
    return s;
}

static void panel_exec(void *o, int32_t v) { s_anim_steps++; lv_obj_set_style_translate_y(o, v, 0); }
static float s_release_v;   // px/ms of the finger that let a panel go (0 for taps)
enum { HOLD_COVER = 8 };      // a full-screen app is over the pal: no decoding at all
static lv_obj_t *s_cams;        // the Cameras app's panel (cameras_app.c), made on first open
static lv_obj_t *s_music;   // (tentative: set further down)
static lv_obj_t *s_hlab, *s_guide;   // (tentative: Haptics and the Guide, made at their first open)
static lv_obj_t *s_gallery;   // the Gallery app (gallery.c), made on first open
static lv_obj_t *s_force;     // Force (force_app.c), the same
static lv_obj_t *s_alerts;    // Now, Alerts and Watching: one sheet, watch.c's, which makes it at an open
void nav_alerts_made(lv_obj_t *sheet) { s_alerts = sheet; }
static void panel_closed(lv_anim_t *a);
// every app panel on home, for the books' sweep (panels_tidy) and home's buttons (nav_home_settled)
static lv_obj_t *s_pick;      // the faces as cards, from a hold on home (home_picker.c), made at its first open
// One line per app: its panel, its name, and what it wants told. The ones that have a build are opened, filled and told by
// this table alone (app_open, app_hidden); the others still by their own functions, until they move here too (30 Dec).
static void guide_build(lv_obj_t *panel), guide_freed(void);
static void gallery_up(void);
static void settings_build(lv_obj_t *panel), settings_up(void), settings_tick(void), settings_freed(void);
static void pals_build(lv_obj_t *panel), pals_up(void), pals_landed(void), pals_closed(void), pals_freed(void), pal_live_stop(void);
typedef struct {
    lv_obj_t **panel;                // made at its open, deleted once it has closed (apps_free)
    const char *name;                // the use log's
    void (*build)(lv_obj_t *panel);  // at an open that finds it not built
    void (*shown)(void);             // every open
    void (*hidden)(void);            // gone from the screen, or covered by another app: its pictures go back
    void (*tick)(void);              // nav's tick, while it's the open one
    void (*landed)(void);            // up, its slide over
    void (*leaving)(void);           // about to move off: its close, or a finger pulling it
    void (*closed)(void);            // gone from the screen by its own close, not covered
    void (*freed)(void);             // closed, and its objects deleted (apps_free): what pointed into them is forgotten
    bool (*busy)(void);              // closed, but its screen is still needed: not freed yet
    unsigned lend;                   // over home and still: the pal's frames are lent for its pictures (SPR_LEND_*), 0: not
    bool sheet;                      // no panel of the books: it shows, moves and hides itself (watch.c), and is only freed here
    bool live;                       // slides drawn live, not as one picture of itself (panel_pic_begin)
} app_panel_t;
static const app_panel_t APPS[] = {
    { &s_settings, "Settings", settings_build, settings_up, .tick = settings_tick, .freed = settings_freed },
    { &s_hlab, "Haptics", hlab_build, hlab_shown, .freed = hlab_freed },
    { &s_cams, "Cameras", camapp_build, camapp_shown, camapp_hidden, .freed = camapp_freed },
    { &s_guide, "Guide", guide_build, .freed = guide_freed },
    { &s_pals, "Pals", pals_build, pals_up, .landed = pals_landed, .leaving = pal_live_stop, .closed = pals_closed, .freed = pals_freed },   // (home's own frame first)
    { &s_music, "Music", music_build, .closed = music_hidden, .freed = music_freed, .busy = music_btn_held, .lend = SPR_LEND_MUSIC },   // (opened by music_open_panel)
    { &s_notes, "Notes", vnapp_build, vnapp_shown, vnapp_hidden, .freed = vnapp_freed, .busy = vnapp_busy },   // (a recording goes on)
    { &s_gallery, "Gallery", gallery_build, gallery_up, gallery_hidden, gallery_tick, .freed = gallery_freed, .lend = SPR_LEND_GALLERY },
    { &s_pick, "Picker", home_picker_build, .landed = home_picker_settled, .leaving = home_picker_pull, .closed = home_picker_closed, .freed = home_picker_freed, .live = true },   // (its cards go; home's own frame comes back. It draws its own moving pictures)
    { &s_force, "Force", forceapp_build, forceapp_shown, forceapp_hidden, .freed = forceapp_freed, .live = true },   // (nearly nothing on it, 37-45 fps live)
    { &s_alerts, "Alerts", .sheet = true, .freed = watch_freed, .busy = watch_sheet_busy },   // (made by watch.c list_open)
};
#define APPS_N (sizeof(APPS) / sizeof(APPS[0]))
static const app_panel_t *app_of(const lv_obj_t *o)
{
    for (size_t i = 0; o && i < APPS_N; i++) if (*APPS[i].panel == o) return &APPS[i];
    return NULL;
}
static const char *panel_name(const lv_obj_t *o)
{
    const app_panel_t *a = app_of(o);
    return a ? a->name : o && o == s_apps ? "drawer" : "panel";
}
static void drawer_hidden(void);
static void app_hidden(const lv_obj_t *o)
{
    if (o && o == s_apps) drawer_hidden();
    const app_panel_t *a = app_of(o);
    if (a && a->hidden) a->hidden();
}
static void app_leaving(const lv_obj_t *o)
{
    const app_panel_t *a = app_of(o);
    if (a && a->leaving) a->leaving();
}
static void panel_drop(lv_obj_t *o, const char *why)   // one the books let go of: hidden now, as its close would
{
    if (!o) return;
    gp_spring_stop(o);
    use_log("panel: %s hidden (%s)", panel_name(o), why);
    panel_closed(&(lv_anim_t){ .var = o });
}
// Real-use fps of a panel sliding open (19 Dec: the first tap on Settings stuttered, the second didn't):
// frames from the tap to the settle, the slowest frame and the first one, and which open
// of that panel since boot it was. One line to battery.log (use_log), no serial.
static int64_t s_pm_t0, s_pm_r0;
static int s_pm_frames, s_pm_max, s_pm_first = -1;
static lv_obj_t *s_pm_obj;
static void panel_meas_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_pm_r0 = now; return; }
    if (!s_pm_r0 || !s_pm_obj) return;
    int ms = (int)((now - s_pm_r0) / 1000);
    s_pm_r0 = 0;
    if (s_pm_first < 0) s_pm_first = ms;
    s_pm_frames++;
    if (ms > s_pm_max) s_pm_max = ms;
}
static void panel_meas_begin(lv_obj_t *o)
{
    static bool hooked;
    if (!hooked) {
        lv_display_add_event_cb(lv_display_get_default(), panel_meas_cb, LV_EVENT_RENDER_START, NULL);
        lv_display_add_event_cb(lv_display_get_default(), panel_meas_cb, LV_EVENT_RENDER_READY, NULL);
        hooked = true;
    }
    s_pm_obj = o;
    s_pm_t0 = esp_timer_get_time();
    s_pm_frames = s_pm_max = 0;
    s_pm_first = -1;
}
static int s_settings_opens;
// "open <app>: first frame, complete, PSRAM, cold|warm" (nav.h): from the start of the open to the first frame drawn
// after it and to the settle; PSRAM free at the start less free at the settle (- = taken)
static const char *const s_open_names[NAV_OPEN_N] = { "now", "messages", "settings" };
static struct { int64_t t0; long free0; int first_ms, rows_ms; bool on, warm, opened, rows; } s_open[NAV_OPEN_N];
static bool s_chat_restored;   // Messages' rows made (chat_restore_once): from then on an open shows them at once
static void open_log_cb(lv_event_t *e)
{
    (void)e;
    int64_t now = esp_timer_get_time();
    for (int i = 0; i < NAV_OPEN_N; i++) {
        if (s_open[i].on && s_open[i].first_ms < 0) s_open[i].first_ms = (int)((now - s_open[i].t0) / 1000);
        if (s_open[i].on && s_open[i].rows && s_open[i].rows_ms < 0) s_open[i].rows_ms = (int)((now - s_open[i].t0) / 1000);
    }
}
void nav_open_log_begin(int which)
{
    static bool hooked;
    if (which < 0 || which >= NAV_OPEN_N) return;
    if (!hooked) {
        lv_display_add_event_cb(lv_display_get_default(), open_log_cb, LV_EVENT_RENDER_READY, NULL);
        hooked = true;
    }
    s_open[which].on = true;
    s_open[which].warm = s_open[which].opened;
    s_open[which].first_ms = -1;
    s_open[which].rows_ms = -1;
    s_open[which].rows = which != NAV_OPEN_MESSAGES || s_chat_restored;   // Messages: once its newest rows are made
    s_open[which].free0 = (long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    s_open[which].t0 = esp_timer_get_time();
}
// Messages' rows made: the next frame drawn is "rows visible"
static void open_log_rows(int which)
{
    if (which >= 0 && which < NAV_OPEN_N && s_open[which].on) s_open[which].rows = true;
}
void nav_open_log_warm(int which, bool warm)
{
    if (which >= 0 && which < NAV_OPEN_N && s_open[which].on) s_open[which].warm = warm;
}
void nav_open_log_end(int which, bool opened)
{
    if (which < 0 || which >= NAV_OPEN_N || !s_open[which].on) return;
    s_open[which].on = false;
    if (!opened) return;
    long d = (long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM) - s_open[which].free0;
    char rows[32] = "";
    if (which == NAV_OPEN_MESSAGES) snprintf(rows, sizeof(rows), "rows visible %d ms, ", s_open[which].rows_ms);
    use_log("open %s: first frame %d ms, %scomplete %d ms, PSRAM %+ld KB, %s", s_open_names[which], s_open[which].first_ms, rows,
            (int)((esp_timer_get_time() - s_open[which].t0) / 1000), d / 1024, s_open[which].warm ? "warm" : "cold");
    s_open[which].opened = true;
}
static void panel_meas_end(lv_obj_t *o)
{
    if (o && o == s_settings) nav_open_log_end(NAV_OPEN_SETTINGS, true);
    if (o != s_pm_obj) return;
    s_pm_obj = NULL;
    int ms = (int)((esp_timer_get_time() - s_pm_t0) / 1000);
    if (ms >= 60 && s_gallery && o == s_gallery) {   // the Gallery opening: an fps line as the other gestures have
        use_log("panel gallery: %.1f fps (%d frames in %d ms, max %d ms, first %d ms)",
                s_pm_frames * 1000.0f / ms, s_pm_frames, ms, s_pm_max, s_pm_first);
        return;
    }
    if (ms < 60 || !o || o != s_settings) return;   // Settings for now (the reported one)
    use_log("panel settings: %.1f fps (%d frames in %d ms, max %d ms, first %d ms; open %d since boot)",
            s_pm_frames * 1000.0f / ms, s_pm_frames, ms, s_pm_max, s_pm_first, ++s_settings_opens);
}
// Every app opens and closes as one still picture of itself (ui_slide.h; Music first, 29 Dec: drawn live it was 23-30 fps, its
// ring and gradient made again on every frame). The picture is a child over all of the panel, so whatever moves the panel
// moves it, and LVGL draws nothing under it. A new app gets this by being a panel; the ones that stay live say so in APPS, and
// the drawer does: its icons are still being unpacked as it rises, a picture would have gaps
static bool panel_live(const lv_obj_t *o)
{
    const app_panel_t *a = app_of(o);
    return a ? a->live : o == s_apps;
}
static EXT_RAM_BSS_ATTR ui_slide_t s_pp;
static lv_obj_t *s_pp_of;         // the panel it is of; NULL: none
static void panel_pic_begin(lv_obj_t *o);   // just before its first step, in or out
// What draws a whole screen (an app's or Messages' picture as it closes, Music built) runs on the screen's own task, 12 KB of
// stack, and the main loop (7 KB) waits for it: on the loop's own, Music left 1,000 bytes (30 Dec) and Messages with a place
// card 224 (31 Dec). Not taken in a second (it can't be drawing then): here, as before. The caller holds no display lock
static struct { void (*fn)(void *); void *arg; SemaphoreHandle_t done; } s_on_screen;   // the main loop's only
static void on_screen_cb(void *u) { (void)u; s_on_screen.fn(s_on_screen.arg); xSemaphoreGive(s_on_screen.done); }
void nav_on_screen_task(void (*fn)(void *), void *arg)
{
    static StaticSemaphore_t mem;
    if (!strcmp(pcTaskGetName(NULL), "main")) {
        if (!s_on_screen.done) s_on_screen.done = xSemaphoreCreateBinaryStatic(&mem);
        xSemaphoreTake(s_on_screen.done, 0);
        s_on_screen.fn = fn;
        s_on_screen.arg = arg;
        bsp_display_lock(-1);
        const bool sent = lv_async_call(on_screen_cb, NULL) == LV_RESULT_OK;
        bsp_display_unlock();
        if (sent && xSemaphoreTake(s_on_screen.done, pdMS_TO_TICKS(1000))) return;
        bsp_display_lock(-1);
        const bool late = sent && lv_async_call_cancel(on_screen_cb, NULL) != LV_RESULT_OK;   // it got to it in between
        bsp_display_unlock();
        if (late) return;
    }
    fn(arg);
}
static void panel_pic_end(void);            // landed, or gone: the live screen shows
// Music, opened from Messages, the chat stays where it was till Music has covered it
// (it used to go at once: home showed for the slide), and a talk ended by the tap ends once Music is up.
static bool s_ms_chat;            // Messages left showing under Music, though it is closed
static atomic_bool s_ms_on;       // from the open to its end (live_chat.c and the main loop read it)
bool nav_music_sliding(void) { return atomic_load(&s_ms_on); }
static void ms_chat_away(void);
static void music_slide_begin(void);
static void music_slide_end(void);
static void pals_move_end(const char *what);
static void drawer_icons_pump(float v);   // (the drawer's icons, after build_apps)
static void drawer_icons_off(void);
static void panel_opened(lv_anim_t *a)
{
    panel_meas_end(a->var);
    ui_meas_end("panel slide");
    if (s_music && a->var == s_music) music_slide_end();
    panel_pic_end();
    avatar_cover(true);
    sprites_hold(HOLD_PANEL, false);
    sprites_hold(HOLD_COVER, true);   // apps are opaque: they hide the pal completely
    // Landed over home: the pal's frames are lent for its pictures (26 Dec: Gallery's grow didn't fit beside them, 11-17 fps
    // instead of 21-27; with Music playing an install's 128 KB piece failed); back in pal_uncover, or when it closes
    const app_panel_t *up = app_of(s_panel);
    if (up && up->lend) arena_lend(up->lend, true);
    lv_obj_t *under = pl_landed(&s_pl);
    if (under) {
        app_hidden(under);
        lv_obj_add_flag(under, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_translate_y(under, 0, 0);
    }
    if (up && up->landed) up->landed();
    anim_clock_log("panel slide");
    mem_mark(s_pals && s_panel == s_pals ? "Pals open" : (s_music && s_panel == s_music) ? "Music open" : "panel open");
}
static lv_obj_t *s_music;   // the Music app's panel (music.c fills it), made on first open
static void panel_closed(lv_anim_t *a)
{
    app_hidden(a->var);
    const app_panel_t *app = app_of(a->var);
    if (app && app->closed) app->closed();
    if (a->var == s_pals && a->exec_cb) pals_move_end("slide down");   // its fps and TE line (27 Dec)
    if (s_music && a->var == s_music) music_slide_end();
    if (a->var == s_pp_of) panel_pic_end();
    if (s_music && a->var == s_music) music_hidden();   // its pictures go back to PSRAM
    if (app && app->lend) arena_lend(app->lend, false);   // its hold: back unless another holds
    lv_obj_add_flag(a->var, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_translate_y(a->var, 0, 0);
    sprites_hold(HOLD_PANEL, false);
    if (a->exec_cb) anim_clock_log("panel slide");
    ui_meas_end("panel slide");
    mem_mark(a->var == s_pals ? "Pals closed" : (s_music && a->var == s_music) ? "Music closed" : "panel closed");
}
static void panel_opened_cb(void *o) { panel_opened(&(lv_anim_t){ .var = o, .exec_cb = (lv_anim_exec_xcb_t)panel_exec }); }
static void panel_closed_cb(void *o) { panel_closed(&(lv_anim_t){ .var = o, .exec_cb = (lv_anim_exec_xcb_t)panel_exec }); }
static void panel_slide(lv_obj_t *o, int32_t to, bool closing)
{
    if (closing) app_leaving(o);
    sprites_hold(HOLD_PANEL, true);
    anim_clock_start();
    ui_meas_begin("panel slide");   // each app's open and close, with the tear meter's line (27 Dec)
    ui_meas_tag(panel_name(o), closing ? "close" : "open");
    gp_spring(o, panel_exec, closing ? panel_closed_cb : panel_opened_cb,
              lv_obj_get_style_translate_y(o, 0), to, s_release_v, 0.40f, 0.92f);
    if (closing) gp_spring_leaves(o);   // off the glass is closed: it ran on ~0.4 s below it with nothing to see (29 Dec)
    s_release_v = 0;
}

static void log_ram(const char *what)
{
    ESP_LOGI("nav", "%s: internal RAM free %u KB (largest %u KB)", what,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
}

// the pal shows underneath again (a drag starts, a panel leaves): an app's hold on its frames ends first, so they're
// rebuilt as it comes into view, never an empty home behind a dropping app (26 Dec)
static void pal_uncover(void)
{
    for (size_t i = 0; i < APPS_N; i++) if (APPS[i].lend) arena_lend(APPS[i].lend, false);
    avatar_cover(false);
    sprites_in_sight();   // (its cover hold stays till the finger lets go)
}
// the open panel slides away to `to` (466 down, -466 up) on the panel spring, and the pal shows
static void panel_leave(int32_t to)
{
    lv_obj_t *p = s_panel;
    if (s_music && p == s_music) music_slide_end();
    // the app it was sliding in over goes too: it never landed, so nothing else would hide that one (22 Dec)
    panel_drop(pl_leave(&s_pl), "the app over it left before it landed");
    panel_pic_begin(p);              // (a pull has it already). Before home's frames come back for the room
    pal_uncover();
    sprites_hold(HOLD_COVER, false);
    panel_slide(p, to, true);
    log_ram("panel closing");
}

#define sheet_grabber(o) ui_sheet_grabber((o), UI_SHEET_GRAB_Y)   // the grab bar (ui_drag.c): every bottom sheet

// slide a panel in from the bottom, or (target = home) slide the open one away:
// both leave upward, like closing an app on a phone
static void go(lv_obj_t *target, lv_screen_load_anim_t anim)
{
    (void)anim;
    if (target == s_home) {
        if (!s_panel) return;
        panel_leave(466);   // every app drops down and away, as a pull down takes it (20 Dec)
        return;
    }
    if (s_panel == target) return;
    if (s_music && s_panel == s_music) music_slide_end();   // another app over a Music still on its way
    watch_backdrop_lift();   // an app slides in on the screen: Alerts' gradient never over it
    watch_give_way("an app opened");
    if (target != s_music) music_drop_pictures();   // Pals and the rest need Music's kept art's room
    // the one it covers is hidden once this has slid over it; one still under an app that never landed goes now
    panel_drop(pl_go(&s_pl, target), "under two apps");
    home_mic_hide_now();   // home's buttons never over an app, not for a frame
    use_log("panel: %s open%s%s", panel_name(target), s_prev_panel ? " over " : "", s_prev_panel ? panel_name(s_prev_panel) : "");
    lv_obj_move_foreground(target);
    ui_sheet_grabber(target, target == s_music ? -1 : UI_SHEET_GRAB_Y);   // the grab bar, made once (every app pulls down home; Music: its ring is the top edge, no bar)
    lv_obj_set_style_translate_y(target, 466, 0);
    lv_obj_remove_flag(target, LV_OBJ_FLAG_HIDDEN);
    if (target == s_settings) nav_open_log_begin(NAV_OPEN_SETTINGS);
    if (target == s_music) music_slide_begin();   // its picture, before the clock starts
    else panel_pic_begin(target);
    panel_meas_begin(target);
    panel_slide(target, 0, false);
    log_ram("panel opening");
}

static void app_make(lv_obj_t *const *panel)   // display lock held: built if it isn't, and told it shows
{
    const app_panel_t *a = APPS;
    while (a->panel != panel) a++;
    if (!*a->panel) {
        int64_t t0 = esp_timer_get_time();
        *a->panel = new_screen();
        a->build(*a->panel);
        use_log("%s: built in %d ms", a->name, (int)((esp_timer_get_time() - t0) / 1000));
    }
    if (a->shown) a->shown();
}
static void app_open(lv_obj_t *const *panel) { app_make(panel); go(*panel, LV_SCR_LOAD_ANIM_NONE); }

// close at once (doze, wake): no animation
static void panel_close_now(void)
{
    if (!s_panel) return;
    lv_obj_t *p = s_panel;
    gp_spring_stop(p);
    lv_obj_t *under = pl_leave(&s_pl);
    panel_closed(&(lv_anim_t){ .var = p });
    if (under) panel_closed(&(lv_anim_t){ .var = under });
    pal_uncover();
    sprites_hold(HOLD_COVER, false);
}

// ------------------------------------------------------------------- tray

// ----------------------------------------------------------------- sheets
//
// The tray and the chat are sheets on the home screen that follow the finger.
// Each has a progress v: 0 closed, 1 open. On release they spring to 0 or 1.

enum { SHEET_TRAY = 0, SHEET_CHAT = 1 };
static float s_v[2];                    // progress of each sheet
static bool s_chat_falling;              // Messages' last move was down (nav_chat_leaving)
static lv_obj_t *s_chat_sheet;
static lv_obj_t *s_apps_grid;            // the drawer's page (build_apps)

static void chat_restore_once(void);
static void chat_fill_arm(void);
static void chat_backdrop(bool opening);
static void camcards_prefetch(void);
static void camcards_release(bool all);
static void camcards_closed(void);
static int64_t s_sm_prep_us;   // (sheet_meas_begin, below)
// Messages comes up, and since 29 Dec goes down, as one picture of itself, made just before its first step (20 Dec: opening drew its live rows at
// 31-36 ms a frame, 23 fps, where closing took 8-12). Home above it isn't drawn again. The real sheet waits below the
// screen and takes over as it lands, or the moment anything stops the move. No room for the picture: live, as before.
// In bands since 22 Dec (ui_shot.h): one 450 KB piece was rarely free in a call, and Messages then opened live at
// 15-24 fps; the bands need pieces of 106-212 KB.
static EXT_RAM_BSS_ATTR ui_slide_t s_open_pic;   // (PSRAM: no internal RAM for it)
#define s_open_back s_open_pic.over
static bool open_held(void) { return s_open_pic.pic.n > 0; }   // there is a picture
// for a call's memory (live_task, another task: 26 Dec a call took its room as Messages opened as one 432 KB
// picture, and ended at once): which sheet moves and which picture is held, set here, read by nav_sheet_busy
#define SB_OPEN_PIC 1
#define SB_FOLD_PIC 2
#define SB_PANEL_PIC 16
#define SB_MOVING(which) (4 << (which))
static atomic_int s_sheet_busy;
bool nav_sheet_busy(void) { return atomic_load(&s_sheet_busy) != 0; }
static bool chat_fully_out(void) { return s_v[SHEET_CHAT] >= 1.0f && !open_held(); }
static void open_shot_drop(void)     // display lock held; the real sheet goes where the picture is
{
    bool shown = s_open_back != NULL;
    if (!shown && !open_held()) return;
    ui_slide_drop(&s_open_pic);
    if (shown) lv_obj_set_style_translate_y(s_chat_sheet, (int32_t)((1.0f - s_v[SHEET_CHAT]) * 466), 0);
    atomic_fetch_and(&s_sheet_busy, ~SB_OPEN_PIC);   // its PSRAM is back: a waiting call goes on
}
static void open_shot_take(void);
static lv_obj_t *s_apps_bg;
static void apps_backdrop_sync(void)   // display lock held: the drawer on the shared gradient
{
    if (!s_apps_bg) return;
    bool on = nav_chat_bands_take();   // the gradient first (it may be freed while shut)
    if (on) lv_obj_remove_flag(s_apps_bg, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_apps_bg, LV_OBJ_FLAG_HIDDEN);
}
// One line per Messages motion (its open or close, a glide, a scroll): "messages <what>: face held y/n, glass reused y/n,
// area A kpx/fr (raw R, list L; N frames)". A is what LVGL draws (its areas after joining, at RENDER_START); R every
// invalidation summed, overlaps twice (what ui_meas's kpx/fr counts: 27 Dec glides read 163-1303 there); L the part of
// R from list-sized areas (the list's own scroll, ~217 kpx a frame). R well over A: the rest asked to redraw what the
// list's scroll already covers (LVGL drops those, so they cost nothing); A over the list's own area: a layer outside it.
static struct {
    bool on, sheet, list;          // a motion is being counted; the sheet moving; the list scrolling or gliding
    bool finger;                   // the list's move was a finger's (a scroll, not a glide)
    uint32_t f0, b0;               // home face frames and glass blurs at its start
    int frames;
    int64_t t0, drawn, raw, list_px;
} s_mm;
static void mm_inv_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    if (!s_mm.on || !a) return;
    int64_t px = (int64_t)lv_area_get_width(a) * lv_area_get_height(a);
    s_mm.raw += px;
    if (px >= 466 * 466 * 3 / 4) s_mm.list_px += px;
}
static void mm_render_cb(lv_event_t *e)
{
    if (!s_mm.on) return;
    lv_display_t *d = lv_event_get_target(e);
    for (uint32_t i = 0; i < d->inv_p; i++)
        if (!d->inv_area_joined[i]) s_mm.drawn += (int64_t)lv_area_get_width(&d->inv_areas[i]) * lv_area_get_height(&d->inv_areas[i]);
    s_mm.frames++;
}
static void mm_begin(bool sheet)
{
    static bool hooked;
    if (!hooked) {
        lv_display_add_event_cb(lv_display_get_default(), mm_inv_cb, LV_EVENT_INVALIDATE_AREA, NULL);
        lv_display_add_event_cb(lv_display_get_default(), mm_render_cb, LV_EVENT_RENDER_START, NULL);
        hooked = true;
    }
    int64_t now = esp_timer_get_time();
    if (s_mm.on && now - s_mm.t0 > 10000000) s_mm.on = s_mm.sheet = s_mm.list = false;   // an end never came: start over
    if (sheet) s_mm.sheet = true; else s_mm.list = true;
    if (s_mm.on) return;   // (a glide inside a sheet move: one line, the sheet's)
    s_mm.on = true;
    s_mm.finger = false;
    s_mm.t0 = now;
    s_mm.f0 = sprites_home_frames();
    s_mm.b0 = ui_frost_blurs();
    s_mm.frames = 0;
    s_mm.drawn = s_mm.raw = s_mm.list_px = 0;
}
static void mm_end(bool sheet, const char *what)
{
    if (sheet) s_mm.sheet = false; else s_mm.list = false;
    if (!s_mm.on || s_mm.sheet || s_mm.list) return;
    s_mm.on = false;
    if (s_mm.frames < 2) return;   // (a tap's no-move: nothing to say)
    use_log("messages %s: face held %c, glass reused %c, area %d kpx/fr (raw %d, list %d; %d frames)", what,
            sheet_yn(sheet_face_held(s_mm.f0, sprites_home_frames())), sheet_yn(ui_frost_blurs() == s_mm.b0),
            sheet_kpx_fr(s_mm.drawn, s_mm.frames), sheet_kpx_fr(s_mm.raw, s_mm.frames), sheet_kpx_fr(s_mm.list_px, s_mm.frames),
            s_mm.frames);
}
bool nav_messages_up(void) { return s_v[SHEET_CHAT] > 0; }   // board.c: no TE hold while Messages is up (a read, any task)
bool nav_sheet_covers_home(void) { return s_v[SHEET_CHAT] >= 1.0f || s_v[SHEET_TRAY] >= 1.0f; }   // a read, any task (sprites: calm_call_logic.h)
// Messages quiet (27 Dec evening, sheet_hold_logic.h): while Messages moves or covers home, the face holds outright
// (SPRITES_HOLD_SHEET: not even a new face's first frame or home's own back after the Faces guest), set again at every
// sheet step and list scroll step (its 20 s bound counts from the last). The drawer too while it moves (settled up it's
// a panel: HOLD_COVER's, and Faces opened over it must still take a pick's frame).
static void sheet_quiet_sync(void)
{
    bool tray_moving = s_v[SHEET_TRAY] > 0 && s_v[SHEET_TRAY] < 1.0f;
    sprites_hold(SPRITES_HOLD_SHEET, s_v[SHEET_CHAT] > 0 || tray_moving);
}

static void apply_sheet(int which, float v)
{
    int64_t prep0 = esp_timer_get_time();
    // Messages' gradient before its rows: the chosen gradient gets the memory first (27 Dec; free while shut)
    if (which == SHEET_CHAT && v > 0 && lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN)) nav_chat_bands_take();
    if (which == SHEET_CHAT && v > 0) chat_restore_once();
    if (which == SHEET_CHAT) s_chat_falling = v < s_v[which] && v < 1.0f;   // pulled or springing down (nav_chat_leaving)
    s_v[which] = v;
    float shown = v < 0 ? 0 : v;
    if (shown > 0) home_mic_hide_now();   // home's buttons never over a sheet, not for a frame
    if (which == SHEET_TRAY) {
        // The Apps page rises from the bottom with the finger. It is opaque,
        // so the pal under it is held still (no frames to redraw).
        lv_obj_set_style_translate_y(s_apps, (int32_t)((1.0f - v) * 466), 0);
        if (shown > 0) {
            if (lv_obj_has_flag(s_apps, LV_OBJ_FLAG_HIDDEN)) {
                apps_backdrop_sync();   // the purple gradient, as Messages (dark mode, bands made)
                sheet_grabber(s_apps);   // the grab bar, made once
                if (s_apps_grid) lv_obj_scroll_to_y(s_apps_grid, 0, LV_ANIM_OFF);   // always from its top
            }
            lv_obj_remove_flag(s_apps, LV_OBJ_FLAG_HIDDEN);
            sprites_hold(HOLD_DRAG, true);
            drawer_icons_pump(shown);   // its icons from the first frame, each row's before it shows
        } else if (s_panel != s_apps) {
            app_hidden(s_apps);
            lv_obj_add_flag(s_apps, LV_OBJ_FLAG_HIDDEN);
            sprites_hold(HOLD_DRAG, false);
        }
    } else {
        // Messages rises from the bottom like every app and a pull down takes it home (20 Dec)
        if (shown <= 0) open_shot_drop();   // back down: nothing to show
        bool stays = s_ms_chat && shown <= 0;   // closed, but left showing where it is till Music covers it (ms_chat_away)
        if (!stays) lv_obj_set_style_translate_y(s_open_back ? s_open_back : s_chat_sheet, (int32_t)((1.0f - v) * 466), 0);
        bool was_hidden = lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
        if (shown > 0 && was_hidden) {
            ui_glide_forget(s_chat_list);
            watch_backdrop_lift();   // Alerts' gradient (on the screen while it's open) never over Messages
            camcards_prefetch();   // the newest camera card's still, from the SD card (if the tile press didn't already)
            chat_backdrop(true);   // the pal as it is now, before the sheet covers it
            sheet_grabber(s_chat_sheet);   // the grab bar, made once
            chat_fill_arm();   // older rows still to add (shut mid-fill): on again once it settles
            s_sm_prep_us += esp_timer_get_time() - prep0;   // (with the history read at the first open after boot)
        }
        if (shown > 0) lv_obj_remove_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
        else if (!was_hidden && !stays) { lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN); chat_backdrop(false); camcards_closed(); }
        // the pal holds still while the chat is out, and hides once it's covered
        sprites_hold(HOLD_CHAT, shown > 0);
        if (!s_panel && !stays) avatar_cover(shown >= 0.999f);
        if (shown > 0 && shown < 1.0f) ui_frost_motion();   // Messages quiet: the glass keeps its blur while the sheet moves
    }
    sheet_quiet_sync();   // (every step sets it again)
}

// Sheets move in px (0 closed .. 466 open) on the shared spring, which starts
// with the finger's release velocity (gesture_physics.c).
#define SHEET_D 466.0f
static void sheet_apply(void *obj, int32_t px)
{
    s_anim_steps++;
    apply_sheet(obj == &s_v[SHEET_TRAY] ? SHEET_TRAY : SHEET_CHAT, px / SHEET_D);
}

// Real-use fps of the two home sheets (Messages pulled down, the drawer pushed up), from the finger's
// first move to the settle, tagged with the home face: Watch's full-screen backdrop vs the pal.
// One line per gesture to battery.log (use_log), as no serial can be read without a reset.
// The line also splits the gesture (19 Dec, real use 21-39 fps with the same frame times): the spring
// after the finger lifts ("settle": every frame moves, so a held finger can't pull it down), the
// time the first frame spent getting Messages ready ("first"), and how many rows it holds.
static int64_t s_sm_t0, s_sm_r0, s_sm_rel_t, s_sm_f1;   // s_sm_f1: the first frame done
static int s_sm_frames, s_sm_max, s_sm_which = -1, s_sm_rel_f;
static bool s_sm_fold;   // this sheet move is Tell Puffs' fold (its tear line says so)
static void sheet_meas_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_sm_r0 = now; return; }
    if (!s_sm_r0) return;
    int ms = (int)((now - s_sm_r0) / 1000);
    s_sm_r0 = 0;
    if (s_sm_which < 0) return;
    if (!s_sm_frames++) s_sm_f1 = now;
    if (ms > s_sm_max) s_sm_max = ms;
}
static void sheet_meas_begin(int which)
{
    static bool hooked;
    if (!hooked) {
        lv_display_add_event_cb(lv_display_get_default(), sheet_meas_cb, LV_EVENT_RENDER_START, NULL);
        lv_display_add_event_cb(lv_display_get_default(), sheet_meas_cb, LV_EVENT_RENDER_READY, NULL);
        hooked = true;
    }
    s_sm_which = which;
    if (which == SHEET_CHAT && s_v[SHEET_CHAT] <= 0) nav_open_log_begin(NAV_OPEN_MESSAGES);   // from shut: an open
    // Messages: the render split too, in real use (20 Dec: it opened at 18-27 fps and closed at 38-42; the open
    // and close lines side by side say whether the way up draws more, waits on the panel, or redraws more)
    if (which == SHEET_CHAT) ui_meas_begin("messages sheet");
    if (which == SHEET_CHAT) mm_begin(true);   // Messages quiet: its open or close
    if (which != SHEET_CHAT) ui_meas_begin("drawer sheet");   // the drawer's open and close too (tear meter, 27 Dec)
    s_sm_fold = false;
    s_sm_t0 = esp_timer_get_time();
    s_sm_frames = s_sm_max = 0;
    s_sm_rel_t = s_sm_f1 = 0;
    s_sm_prep_us = 0;
}
static void sheet_meas_release(int which)
{
    if (s_sm_which != which || s_sm_rel_t) return;
    s_sm_rel_t = esp_timer_get_time();
    s_sm_rel_f = s_sm_frames;
}
static void sheet_meas_end(int which)
{
    if (which == SHEET_CHAT) nav_open_log_end(NAV_OPEN_MESSAGES, s_v[SHEET_CHAT] >= 0.5f);   // "open messages" (shut: none)
    if (which == SHEET_CHAT && s_sm_which == which) mm_end(true, s_v[SHEET_CHAT] >= 0.5f ? "open" : "close");
    if (s_sm_which != which) return;
    s_sm_which = -1;
    bool shot = open_held();
    const char *dir = s_v[which] >= 0.5f ? "open" : "close", *fold = s_sm_fold ? "fold" : NULL;   // the tear line's movement
    if (which == SHEET_CHAT) ui_meas_end_as("messages sheet", fold, dir);
    if (which == SHEET_CHAT) ui_meas_end("messages sheet");   // logged just before its "sheet messages" line
    if (which != SHEET_CHAT) ui_meas_end_as("drawer sheet", fold, dir);
    int ms = (int)((esp_timer_get_time() - s_sm_t0) / 1000);
    if (ms < 60) return;
    int64_t now = esp_timer_get_time();
    int sms = s_sm_rel_t ? (int)((now - s_sm_rel_t) / 1000) : 0;
    float sfps = sms > 0 ? (s_sm_frames - s_sm_rel_f) * 1000.0f / sms : 0;
    use_log("sheet %s on %s: %.1f fps (%d frames in %d ms, max %d ms; %s, settle %.1f fps, first %d ms, %d rows)",
            which == SHEET_CHAT ? "messages" : "drawer", "v2",
            s_sm_frames * 1000.0f / ms, s_sm_frames, ms, s_sm_max, s_v[which] >= 0.5f ? shot ? "open, one picture" : "open" : "close", sfps,
            (int)(s_sm_prep_us / 1000), which == SHEET_CHAT && s_chat_list ? (int)lv_obj_get_child_count(s_chat_list) : 0);
    // the first frame's wait apart from the motion after it (28 Dec: a cold build read as low fps above)
    int first_ms;
    float then = sheet_split(s_sm_frames, s_sm_t0, s_sm_f1, now, &first_ms);
    use_log("sheet %s: first frame %d ms, then %.1f fps", which == SHEET_CHAT ? "messages" : "drawer", first_ms, then);
}

static void open_shot_make(int bands, bool closing);
static void open_shot_take(void)     // from shut or from open, before the first step (a tap's spring, or the finger's first move)
{
    const bool closing = s_v[SHEET_CHAT] >= 1.0f;
    if ((s_v[SHEET_CHAT] > 0 && !closing) || open_held()) return;
    if (!closing) nav_chat_bands_take();   // the gradient's room first, then the picture's measure
    int bands = ui_slide_bands(live_busy());   // in a call: always in bands with PSRAM's floor kept
    if (!bands) return;
    if (!closing) apply_sheet(SHEET_CHAT, 0.002f);   // shown, still below the screen: its first-time work now, not mid-move
    open_shot_make(bands, closing);
}
static void open_shot_make(int bands, bool closing)
{
    int64_t t0 = esp_timer_get_time();
    lv_obj_update_layout(s_chat_sheet);
    if (ui_slide_take(&s_open_pic, s_chat_sheet, lv_obj_get_parent(s_chat_sheet), bands)) {
        atomic_fetch_or(&s_sheet_busy, SB_OPEN_PIC);
        lv_obj_set_style_translate_y(s_open_back, closing ? 0 : 465, 0);
        if (closing) lv_obj_set_style_translate_y(s_chat_sheet, 466, 0);   // the live one waits below the glass
        lv_obj_update_layout(s_open_back);
    } else use_log("messages: no picture to %s with (%d bands)", closing ? "close" : "open", bands);
    if (closing) use_log("messages close: picture in %d ms (%d pieces)", (int)((esp_timer_get_time() - t0) / 1000), s_open_pic.pic.n);
    s_sm_prep_us += esp_timer_get_time() - t0;
}

static void panel_pic_begin(lv_obj_t *o)
{
    if (!o || s_pp_of == o) return;
    panel_pic_end();
    if (panel_live(o)) return;
    int64_t t0 = esp_timer_get_time();
    int bands = ui_slide_bands(live_busy());
    bool ok = ui_slide_take(&s_pp, o, o, bands);
    if (ok) {
        s_pp_of = o;
        atomic_fetch_or(&s_sheet_busy, SB_PANEL_PIC);   // a call waits for its room, as with Messages' picture
    }
    use_log("slide: %s, %s, %d ms", panel_name(o), !ok ? "no picture, live" : bands == 1 ? "one picture" : "in bands", (int)((esp_timer_get_time() - t0) / 1000));
}
static void panel_pic_end(void)
{
    if (!s_pp_of) return;
    s_pp_of = NULL;
    ui_slide_drop(&s_pp);
    atomic_fetch_and(&s_sheet_busy, ~SB_PANEL_PIC);
}
static void ms_chat_away(void)   // Messages under Music hides now, as its close would have
{
    if (!s_ms_chat) return;
    s_ms_chat = false;
    if (s_v[SHEET_CHAT] > 0) return;   // opened again meanwhile
    lv_obj_set_style_translate_y(s_chat_sheet, 466, 0);
    lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
    chat_backdrop(false);
    camcards_closed();
}
static void music_slide_begin(void)   // display lock held; Music is made, filled and still below the screen
{
    atomic_store(&s_ms_on, true);
    panel_pic_begin(s_music);
}
static void music_slide_end(void)     // landed, taken by a finger, or left: the real Music, Messages away, a waiting hang-up
{
    ms_chat_away();
    if (!atomic_exchange(&s_ms_on, false)) return;
    if (s_pp_of == s_music) panel_pic_end();
    music_slid();
}

static void apps_became_panel(void);
static void settle_done(void *obj)
{
    sheet_meas_end(obj == &s_v[SHEET_TRAY] ? SHEET_TRAY : SHEET_CHAT);
    atomic_fetch_and(&s_sheet_busy, ~SB_MOVING(obj == &s_v[SHEET_TRAY] ? SHEET_TRAY : SHEET_CHAT));
    if (obj == &s_v[SHEET_CHAT]) open_shot_drop();   // the real sheet is where its picture was
    sprites_hold(HOLD_SHEET, false);
    anim_clock_log("sheet settle");
    // the chat settled (open or shut): one full redraw, so no stale strip of it
    // can stay behind at the bottom edge (10 Dec: blue from the weather
    // card under the home bar)
    if (obj == &s_v[SHEET_CHAT]) lv_obj_invalidate(lv_screen_active());
    if (obj == &s_v[SHEET_TRAY] && s_v[SHEET_TRAY] >= 1.0f) apps_became_panel();
    else if (obj == &s_v[SHEET_TRAY]) sprites_hold(HOLD_DRAG, false);
}

// spring from wherever the finger let go to fully open or closed;
// v_open: finger speed toward "open" in px/ms
static bool s_chat_swiped;   // the chat was just swiped away by hand (read once by main)
static void settle_v(int which, bool open, float v_open)
{
    // a tap (the Chat tile, the home bar) opens with no drag before it: measured from here (19 Dec: UI v2 homes
    // had no sheet lines in battery.log, so the data cache A/B had nothing to compare)
    if (s_sm_which != which) sheet_meas_begin(which);
    sheet_meas_release(which);
    atomic_fetch_or(&s_sheet_busy, SB_MOVING(which));
    if (which == SHEET_CHAT && (open ? s_v[which] <= 0 : s_v[which] >= 1.0f)) open_shot_take();   // from shut, or from open: a drag has it already
    if (open) watch_give_way("a sheet opened");
    sprites_hold(HOLD_SHEET, true);
    anim_clock_start();
    // fast first, then slowing, no long glide (16 Dec; drag_logic.h)
    if (v_open > DRAG_SHEET_VMAX) v_open = DRAG_SHEET_VMAX;
    if (v_open < -DRAG_SHEET_VMAX) v_open = -DRAG_SHEET_VMAX;
    gp_spring(&s_v[which], sheet_apply, settle_done, s_v[which] * SHEET_D, open ? SHEET_D : 0, v_open,
              DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);
    if (!open) gp_spring_leaves(&s_v[which]);
}
static void settle(int which, bool open) { settle_v(which, open, 0); }
// Opening a closed sheet is easy (16 Dec):
// 40 px toward open is enough unless the finger was heading back. A slow frame can
// leave the drag one or two samples, so its flick speed reads low and a quarter of the screen
// was rarely reached by a quick swipe from the edge.
#define SHEET_OPEN_PX 40
static bool sheet_opens(float pulled_px, float toward_open)
{
    return pulled_px >= SHEET_OPEN_PX && toward_open > -0.05f;
}

static void stop_settle(int which)
{
    gp_spring_stop(&s_v[which]);
    atomic_fetch_and(&s_sheet_busy, ~SB_MOVING(which));
    if (which == SHEET_CHAT) open_shot_drop();
}

static bool sheet_open(int which) { return s_v[which] > 0.5f; }


// ------------------------------------------------------------------ drag

enum { DRAG_NONE, DRAG_TRAY, DRAG_CHAT, DRAG_IGNORE, DRAG_NOW };
bool (*nav_talking_hook)(void);
static volatile bool s_swipe_hush;
bool nav_take_swipe_hush(void) { bool h = s_swipe_hush; s_swipe_hush = false; return h; }
static int s_drag = DRAG_NONE;
static bool s_last_was_drag;
static lv_point_t s_p0;
static float s_base;

static void bands_early(void);
static float rubber(float raw)
{
    if (raw > 1) return 1 + gp_rubber((raw - 1) * SHEET_D, SHEET_D) / SHEET_D;
    return raw < 0 ? 0 : raw;
}
static ui_drag_t s_g;   // the finger, vertical (ui_drag: shared with every screen)

static int64_t s_chat_touch_at;   // last touch, ask or typed word in the chat (ms)
static void chat_touched(void) { s_chat_touch_at = esp_timer_get_time() / 1000; }

// Hold still on plain home (29 Dec): the faces as cards. One paused timer, started by a press on home itself (its
// buttons and the alerts badge have their own), stopped by the first 8 px or the let-go
static const char *hold_not(void)   // why a hold isn't looked for now; NULL: it is
{
    if (s_panel || s_drag != DRAG_NONE) return "something is open";
    if (avatar_rest_stage()) return "just waking";
    if (!nav_home_settled()) return "home is still moving";
    if (voicechat_bar_home()) return "the bar is up";
    if (live_busy() || talk_busy() || talk_listening() || (nav_talking_hook && nav_talking_hook())) return "a talk";
    if (watch_active()) return "an alert";
    return camplay_busy() ? "a clip" : NULL;
}
static const char *s_hold_not;   // this touch's, and since when: said if it did rest (29 Dec: a hold right after a wake did nothing, and nothing said why)
static int64_t s_hold_not_at;
static bool picker_open(void);
static int64_t s_hold_down;     // when it went down (us)
static bool s_hold_no;      // this touch was a hold refused (hp_refuse): no tap when it lifts either
static int64_t s_hold_opened;   // when a push or a hold last opened the faces
// What home is to a push (press_force.h has all the rest)
static void home_ready(lv_obj_t *o, bool on)   // home stands still, and its picture is made for the giving and the zoom
{
    (void)o;
    if (on) {
        app_make(&s_pick);
        touch_note_home(TN_ALMOST);
    }
    sprites_hold(HOLD_NEAR, on);
    home_picker_ready(on);   // (open by now: it keeps it)
}
static void home_gives(lv_obj_t *o, float size) { (void)o; home_picker_press(size); }
static bool home_pushed(lv_obj_t *o, int how)
{
    (void)o;
    (void)how;
    if (!picker_open()) return false;     // (no picture of the face)
    s_hold_opened = esp_timer_get_time();
    touch_note_home(TN_HOLD);
    s_drag = DRAG_IGNORE;                 // not a tap when it lifts
    return true;
}
static void home_refused(lv_obj_t *o, int why, const char *no)
{
    (void)o;
    if (no) { s_hold_not = no; s_hold_not_at = s_hold_down; return; }
    touch_note_home(why == HP_AT_EDGE ? TN_EDGE : TN_CARRIED);
    s_hold_no = true;
}
static const press_kind_t HOME_PUSH = { .then = home_pushed, .most = PRESS_MOST, .give = home_gives, .ready = home_ready, .no = hold_not, .refused = home_refused };
static void hold_begin(bool home)
{
    s_hold_down = 0;
    s_hold_no = false;
    s_hold_not = home ? hold_not() : NULL;
    s_hold_not_at = esp_timer_get_time();
    if (!home || s_hold_not) { press_force_left(); return; }
    s_hold_down = esp_timer_get_time();
    press_force_touch(s_home, &HOME_PUSH, lv_indev_active());
}

static void drag_cb(lv_event_t *e)
{
    chat_touched();
    if (s_panel) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        s_drag = DRAG_NONE;
        s_last_was_drag = false;
        s_p0 = p;
        if (lv_event_get_current_target(e) == s_home && !s_panel && nav_home_settled()) touch_note_home(TN_TAP);
        hold_begin(lv_event_get_current_target(e) == s_home);
        ui_drag_begin(&s_g, p.y);
        bands_early();
        return;
    }
    int dx = p.x - s_p0.x, dy = p.y - s_p0.y;
    if (code == LV_EVENT_PRESSING) {
        ui_drag_move(&s_g, p.y);
        if (s_drag == DRAG_NONE) {
            if (LV_ABS(dx) < 8 && LV_ABS(dy) < 8) return;          // still a tap
            press_force_left();
            if (nav_home_settled()) touch_note_home(TN_DRAG);
            if (LV_ABS(dx) > LV_ABS(dy)) { s_drag = DRAG_IGNORE; return; }
            int64_t prep_t0, prep_us = 0;
            if (sheet_open(SHEET_CHAT))      { s_drag = DRAG_IGNORE; return; }   // Messages: the shared pull down (pull_down_tick)
            else if (sheet_open(SHEET_TRAY)) { s_drag = DRAG_TRAY; s_base = 1; }
            else if (dy > 0) {
                // a pull down on home opens Now (29 Dec; Alerts from 19 Dec till then, now an app in the drawer).
                // It follows the finger and opens on a let-go past SHEET_OPEN_PX.
                s_drag = DRAG_NOW;
                watch_pull_begin();   // it comes down with the finger (19 Dec)
                watch_pull_move(dy);
                return;
            }
            else if (nav_talking_hook && nav_talking_hook()) {   // the pal is speaking: the swipe stops it, no drawer (9 Dec)
                s_drag = DRAG_IGNORE;
                s_swipe_hush = true;
                return;
            }
            else                             { s_drag = DRAG_TRAY; s_base = 0; }
            stop_settle(s_drag == DRAG_CHAT ? SHEET_CHAT : SHEET_TRAY);
            sheet_meas_begin(s_drag == DRAG_CHAT ? SHEET_CHAT : SHEET_TRAY);
            s_sm_prep_us = prep_us;
            if (s_drag == DRAG_CHAT && !s_base) open_shot_take();
        }
        // from closed: 1:1 at first, then stickier (drag_sheet_follow); an open sheet tracks 1:1
        if (s_drag == DRAG_NOW) { watch_pull_move(dy); return; }
        if (s_drag == DRAG_CHAT) apply_sheet(SHEET_CHAT, rubber(s_base ? s_base - dy / SHEET_D : drag_sheet_follow(-dy, SHEET_D) / SHEET_D));   // from the bottom
        else if (s_drag == DRAG_TRAY) apply_sheet(SHEET_TRAY, rubber(s_base ? s_base - dy / SHEET_D : drag_sheet_follow(-dy, SHEET_D) / SHEET_D));
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        press_force_left();
        // how long real taps on home last, for the hold's length (29 Dec): the longer ones
        if (s_hold_down && s_drag == DRAG_NONE && esp_timer_get_time() - s_hold_down > 150000)
            use_log(esp_timer_get_time() - s_hold_down > HP_TAP_MS * 1000LL ? "home: rested %d ms, nothing done" : "home: a tap of %d ms", (int)((esp_timer_get_time() - s_hold_down) / 1000));
        if (s_hold_not && s_drag == DRAG_NONE && esp_timer_get_time() - s_hold_not_at > HP_TAP_MS * 1000LL)
            use_log("home: a hold of %d ms not looked at: %s", (int)((esp_timer_get_time() - s_hold_not_at) / 1000), s_hold_not);
        s_hold_not = NULL;
        if (s_hold_down && esp_timer_get_time() - s_hold_down > HP_TAP_MS * 1000LL) s_hold_no = true;   // it rested, and wasn't a push
        s_hold_down = 0;
        if (s_drag == DRAG_CHAT || s_drag == DRAG_TRAY) {
            int which = s_drag == DRAG_CHAT ? SHEET_CHAT : SHEET_TRAY;
            float v = ui_drag_velocity(&s_g);              // px/ms, + = finger down
            float toward_open = -v;   // both rise from the bottom (20 Dec)
            // project where the flick would come to rest; snap to the nearer end
            bool open = ui_drag_settle_open(s_base * SHEET_D, s_v[which] * SHEET_D, toward_open, SHEET_D);
            if (s_base == 0 && which == SHEET_CHAT && sheet_opens(-dy, toward_open)) open = true;   // the chat only
            if (which == SHEET_CHAT && !open && s_base == 1) s_chat_swiped = true;   // you closed it: it stays closed
            settle_v(which, open, toward_open);
            s_last_was_drag = true;
        } else if (s_drag == DRAG_NOW) {
            float v = ui_drag_velocity(&s_g);
            watch_pull_end(sheet_opens(dy, v), v);   // past the line, not flicked back up: springs open; else back up
            s_last_was_drag = true;
        } else if (s_drag == DRAG_NONE && dy >= SHEET_OPEN_PX && dy > LV_ABS(dx) &&
                   !sheet_open(SHEET_CHAT) && !sheet_open(SHEET_TRAY)) {
            // a swipe down so quick the touch only saw where it started and ended: Now too, sliding in
            watch_pull_begin();
            watch_pull_end(true, 1.0f);
            s_last_was_drag = true;
        } else if (s_drag == DRAG_NONE && s_hold_no) {   // nothing at all
        } else if (s_drag == DRAG_NONE) {
            // a tap: outside the tray card closes the tray; on plain home it's EV_TOUCH
            if (!sheet_open(SHEET_CHAT)) {
                // arg 1: on the pal (the middle of the screen), 0: around it
                int ddx = p.x - 233, ddy = p.y - 245;
                // arg: bit 0 on the pal, then x and y (10 bits each)
                app_post(EV_TOUCH, (ddx * ddx + ddy * ddy < 150 * 150) | (int)p.x << 1 | (int)p.y << 11);
            }
        } else {
            s_last_was_drag = true;
        }
        s_drag = DRAG_NONE;
    }
}

// The alerts badge sits on the top layer, right where a pull down starts. A press there went to the
// badge alone, and with LVGL's press lock its CLICKED came on release wherever the finger went: the pull
// opened alerts instead of the chat (16 Dec). The badge now feeds
// home's drag too, and only a press that stayed a tap opens alerts.
void nav_home_drag_attach(lv_obj_t *o)
{
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, drag_cb, LV_EVENT_PRESS_LOST, NULL);
}
bool nav_last_was_drag(void) { return s_last_was_drag; }

// ------------------------------------------------------------------- apps
//
// Swipe up on home: a full-screen, opaque Apps page with a 3-column grid of
// rounded tiles. It follows the finger in, then becomes a panel (swipe up on
// its home bar to close). Tiles open the chat, Pals and Settings.

#define A_BG      0x000000
#define A_CHAT    0xF2A33A
#define A_PALS    0x2A2724
#define A_SET     0x8E8A86
#define A_REC_ON  0x34C759   // Recording tile while listening: iOS green
static lv_obj_t *s_rec_tile, *s_rec_dot;
static void rec_tile_refresh(void)
{
    if (!s_rec_tile) return;
    bool on = audio_ambient_enabled();
    lv_obj_set_style_bg_color(s_rec_tile, lv_color_hex(on ? A_REC_ON : A_SET), 0);
    if (on) lv_obj_remove_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_rec_dot, LV_OBJ_FLAG_HIDDEN);
}
#define A_SOON    0x2E2C2A
#define A_INK     0xF3EDE4
#define A_MUTED   0x8A847C
#define A_GREEN   0x34D36B
// no Haptics or Live tile: Haptics opens from Settings, Live is the AI page's OpenAI side (21 Dec)
// The numbers are saved ("drawer_order", the order the icons were moved to): one that goes leaves its number unused
enum { TILE_CHAT, TILE_PALS, TILE_SETTINGS, TILE_CAMERA, TILE_REC = 5, TILE_WATCH, TILE_MUSIC, TILE_CAMS, TILE_GUIDE, TILE_GALLERY, TILE_NOTES, TILE_FORCE, TILE_ALERTS, TILES_N };


static void m_show(int page);
#define PAL_ROW_BAKE_MS 900   // after a pick, or Settings opening: the slide is over
static void pal_row_bake_cb(lv_timer_t *t);
static void m_show_sound(void);
static void m_show_voice(void);   // Settings > Sound & voice > Voice
// Settings' pages (21 Dec): Display was Appearance; General took Connectivity and Device
enum { MP_HOME, MP_LOOK, MP_AI, MP_SOUND, MP_GENERAL, MP_CHIME, MP_BATT, MP_VOICE, MP_COUNT };
static void apps_became_panel(void)
{
    stop_settle(SHEET_TRAY);
    s_v[SHEET_TRAY] = 0;   // the sheet is done; from here it is a panel
    lv_obj_set_style_translate_y(s_apps, 0, 0);
    sprites_hold(HOLD_DRAG, false);
    drawer_icons_pump(1.0f);   // all of its icons in (a tap's open, a quick flick)
    // the drawer is up over whatever was open: those close now (Music used to be the only one let go, by
    // music_panel_tick; any other app stayed showing under the drawer, owned by nothing, once it went)
    void *covered, *under;
    pl_take(&s_pl, s_apps, &covered, &under);
    panel_drop(covered, "the drawer came up over it");
    panel_drop(under, "the drawer came up over it");
    panel_opened(&(lv_anim_t){ .var = s_apps });
    log_ram("apps open");
}

// every button squishes when pressed and springs back with a little overshoot: ui_press.c

static void tile_open(int which);
static void music_open_panel(void);
static void notes_open_panel(void);
#define TILE_TAP_GAP_US 350000   // a double tap on a tile opens its app once
static void tile_cb(lv_event_t *e)
{
    // the app slides in on the tap itself; the tile's pop-back plays under it (19 Dec:
    // a lag between the tap and the screen moving: the 140 ms wait went)
    // one open per tap: a second tap while the app is still sliding in over the tiles is ignored
    static int64_t last_us;
    if (drawer_editing()) return;   // wiggling: a tap opens nothing (drawer_edit)
    int64_t now = esp_timer_get_time();
    if (now - last_us < TILE_TAP_GAP_US) return;
    last_us = now;
    tile_open((int)(intptr_t)lv_event_get_user_data(e));
}
static void tile_open(int which)
{
    switch (which) {
    case TILE_CHAT:
        // chat is a sheet on home: close Apps under it, then pull the chat down
        panel_close_now();
        scroll_open_mid();
        settle(SHEET_CHAT, true);
        break;
    case TILE_PALS: app_open(&s_pals); break;
    case TILE_SETTINGS: app_open(&s_settings); break;
    case TILE_WATCH: go(s_home, LV_SCR_LOAD_ANIM_NONE); watch_open_list(); break;
    case TILE_MUSIC: music_open_panel(); break;
    case TILE_CAMS: app_open(&s_cams); break;
    case TILE_GUIDE: app_open(&s_guide); break;
    case TILE_GALLERY: app_open(&s_gallery); break;
    case TILE_NOTES: notes_open_panel(); break;
    case TILE_FORCE: app_open(&s_force); break;
    case TILE_ALERTS: go(s_home, LV_SCR_LOAD_ANIM_NONE); watch_open_alerts(); break;
    case TILE_REC: audio_set_ambient_saved(!audio_ambient_enabled()); rec_tile_refresh(); break;
    default: break;
    }
}

extern lv_image_dsc_t icon_chat, icon_pals, icon_settings, icon_music, icon_cameras, icon_guide, icon_gallery, icon_notes, icon_force, icon_alerts;   // icons_inflate.h
#define APPS_CLIP 62   // the drawer's page starts here: 8 px under its grab bar (48..54)
#define PD_TOP_BAND APPS_CLIP   // above this, a pull down is the app's, never its list's (see PD_CHAT_BAND)
#define APP_ICON 100   // drawer icons, pre-rendered at this size (tools/make_drawer_icons.py); last night's look again (21 Dec)
#define APP_LABEL_FONT (&inter_regular_28)    // tile names: Regular 28, one size above the chat (11 Dec)
#define APP_LABEL_DY   18                      // the label's box starts right at the icon's bottom; Inter 28's letters sit 8 px into it
static void chat_tile_pressed_cb(lv_event_t *e) { (void)e; camcards_prefetch(); }
static void gallery_tile_pressed_cb(lv_event_t *e) { (void)e; if (!drawer_editing()) gallery_early(); }
// The drawer's page: cx, cy is where the centre lands on the SCREEN with the page at its top. Measured from the page's
// top, not with at(): that counts from the middle of the page less its bottom padding, so everything sat 24 px higher
// than it said, the Silent pill behind the grab bar, and making the page shorter moved it all up again (20 Dec).
static void page_at(lv_obj_t *o, int cx, int cy)
{
    lv_obj_update_layout(o);
    lv_obj_align(o, LV_ALIGN_TOP_MID, cx - 233, cy - lv_obj_get_height(o) / 2 - APPS_CLIP);
}
static lv_obj_t *s_tile_img[TILES_N], *s_tile_lbl[TILES_N], *s_tile_unit[TILES_N], *s_tile_frame[TILES_N];
#define UNIT_W DE_UNIT_W   // an app's unit: icon and name, with room to tilt (drawer_edit_logic.h)
#define UNIT_H DE_UNIT_H
#define UNIT_ICON_Y DE_UNIT_ICON_Y
static const lv_image_dsc_t *s_tile_src[TILES_N];
static uint32_t s_tile_real, s_tile_set;   // tiles showing their icon's pixels (the others: a plain disc); tiles set up
// The icon's pixels while they're in (icons_inflate.h: only while the drawer shows), else a plain disc of its colour:
// its name under it as ever, still a tap target, never a blank (27 Dec)
static void tile_icon_show(int i)
{
    lv_obj_t *t = s_tile_img[i];
    const lv_image_dsc_t *img = s_tile_src[i];
    if (!t || !img) return;
    bool real = drawer_icon_ready(img);
    if (((s_tile_set >> i) & 1u) && real == ((s_tile_real >> i) & 1u)) return;   // as it is: no redraw
    lv_image_set_src(t, real ? img : NULL);
    // the disc's own: an icon is round already, and with a radius LVGL masks every row of it again (27-28 Dec)
    lv_obj_set_style_radius(t, real ? 0 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(t, lv_color_hex(drawer_icon_tint(img)), 0);
    lv_obj_set_style_bg_opa(t, real ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    s_tile_real = real ? s_tile_real | 1u << i : s_tile_real & ~(1u << i);
    s_tile_set |= 1u << i;
}
static void tile_edit_hook(lv_obj_t *t, int i);   // hold to wiggle and move (the drawer's order, after build_apps)
static void drawer_order_load(void);
static void incog_show(void);
// An app in the drawer: one unit, its icon and its name in one box (22 Dec),
// placed by its icon's middle; the unit's own picture (s_tile_frame) shows only while it wiggles
static void unit_at(lv_obj_t *u, int cx, int cy)
{
    lv_obj_align(u, LV_ALIGN_TOP_MID, cx - 233, cy - (UNIT_ICON_Y + APP_ICON / 2) - APPS_CLIP);
}
// Every name under a drawer icon, one style (23 Dec):
// Cameras' own, Inter Regular 28, #F2F2F2, no letter spacing, the
// backdrop's faint shadow. No tile has its own any more (Characters had 26 px and 1 px tighter); the wiggle's tilts
// are snapshots of these labels, so they match.
static lv_obj_t *drawer_label(lv_obj_t *unit, const char *name)
{
    lv_obj_t *l = label(unit, APP_LABEL_FONT, 0xF2F2F2, name);   // was SemiBold 16 (11 Dec)
    lv_obj_set_style_text_letter_space(l, 0, 0);
    ui_backdrop_text_shadow(l);   // over the shared gradient (22 Dec): Music's faint shadow, as every text on it
    return l;
}
static lv_obj_t *icon_tile(int i, int cx, int cy, const lv_image_dsc_t *img, const char *name)
{
    lv_obj_t *par = s_apps_grid ? s_apps_grid : s_apps;
    lv_obj_t *u = lv_obj_create(par);
    lv_obj_remove_style_all(u);
    lv_obj_set_size(u, UNIT_W, UNIT_H);
    lv_obj_remove_flag(u, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(u, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // (the lifted picture is a little bigger)
    unit_at(u, cx, cy);
    lv_obj_t *t = lv_image_create(u);
    lv_obj_set_size(t, APP_ICON, APP_ICON);   // the same box with its pixels or without (tile_icon_show)
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, UNIT_ICON_Y);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(t, 10);
    lv_obj_add_event_cb(t, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    tile_edit_hook(t, i);   // hold to wiggle and move (the drawer's order)
    if (i == TILE_CHAT) lv_obj_add_event_cb(t, chat_tile_pressed_cb, LV_EVENT_PRESSED, NULL);   // a head start on its pictures
    if (i == TILE_GALLERY) lv_obj_add_event_cb(t, gallery_tile_pressed_cb, LV_EVENT_PRESSED, NULL);
    ui_press_add(t);
    lv_obj_t *l = drawer_label(u, name);
    // the label's box starts right at the icon's bottom; Inter 28's letters sit 8 px
    // into it, so 8 px of black between icon and name (11 Dec)
    lv_obj_update_layout(l);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, UNIT_ICON_Y + APP_ICON + APP_LABEL_DY - lv_obj_get_height(l) / 2);
    lv_obj_t *f = lv_image_create(u);   // the unit's tilted or lifted picture, while it wiggles
    lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(f, LV_OBJ_FLAG_HIDDEN);
    lv_obj_center(f);
    s_tile_unit[i] = u;
    s_tile_frame[i] = f;
    s_tile_img[i] = t;
    s_tile_lbl[i] = l;
    s_tile_src[i] = img;
    tile_icon_show(i);
    return t;
}
static void tiles_icon_sync(void) { for (int i = 0; i < TILES_N; i++) tile_icon_show(i); }
// The drawer's page is v of the way up (icons_inflate.h): the buffer at its first frame, every icon whose row is on
// screen or about to be (a flick moves ~100 px a frame) inflated before that frame, the others ~3 ms a frame after
#define DI_AHEAD_PX 120
#define DI_STEP_US 3000
static void drawer_icons_pump(float v)
{
    if (!s_apps) return;
    drawer_icons_begin();
    int16_t top[IZ_ICON_N];
    for (int k = 0; k < IZ_ICON_N; k++) top[k] = INT16_MAX;   // not in the drawer: last
    lv_area_t pa;
    lv_obj_get_coords(s_apps, &pa);
    for (int i = 0; i < TILES_N; i++) {
        int k = s_tile_src[i] && s_tile_unit[i] ? drawer_icon_index(s_tile_src[i]) : -1;
        if (k < 0) continue;
        lv_area_t ua;
        lv_obj_get_coords(s_tile_unit[i], &ua);
        top[k] = (int16_t)(ua.y1 - pa.y1 + UNIT_ICON_Y);   // from the page's top (it moves as one)
    }
    drawer_icons_step(top, v >= 1.0f ? INT16_MAX : (int)(v * 466) + DI_AHEAD_PX, DI_STEP_US);
    tiles_icon_sync();   // what's in shows; the rest plain discs
}
static void drawer_icons_off(void)
{
    if (!drawer_icons_held()) return;
    drawer_icons_end();
    tiles_icon_sync();   // plain discs: nothing points at the pixels that went
}
// The drawer gone from the screen, or an app over it landed
static void drawer_hidden(void)
{
    drawer_edit_end();    // closed while wiggling: the order is kept
    drawer_icons_off();   // its icons' pixels go (inflated again at the next pull): an app that landed has their room
}


// ------------------------------------------------- brightness (Apps drawer)
// Control Center style: a wide pill with a sun; drag anywhere on it and the
// fill follows the finger. 10-100 %, saved in NVS ("puffs"/"bright").
#define BRIGHT_W   200
#define BRIGHT_H   34
#define BRIGHT_MIN 10
// One Control Center pill; brightness and (with a speaker) volume use it.
typedef struct {
    lv_obj_t *track, *fill;
    int pct, min;
    void (*apply)(int pct, bool done);   // done: the finger lifted (save it)
    ui_detent_t det;   // a click per 1 % while dragged (17 Dec)
    bool vol;          // a volume: moved by the finger, never to it; a tap or a pull from the top edge does nothing (29 Dec)
    int w, h;          // 0: BRIGHT_W x BRIGHT_H
    void (*held)(bool on);   // a finger is on it; off once it lifts, or turns out to swipe
} pill_t;
static pill_t s_bright_pill = { .pct = 100, .min = BRIGHT_MIN };
static pill_t s_cell;       // the same slider on Now, while it's up (its track: NULL when it isn't)
#define s_bright_pct s_bright_pill.pct

int nav_brightness(void) { return s_bright_pct; }

static void pill_show(pill_t *pl)
{
    if (pl->fill) lv_obj_set_width(pl->fill, pl->h + (pl->w - pl->h) * (pl->pct - pl->min) / (100 - pl->min));
}

static lv_obj_t *s_set_scroll;
static void set_scroll_cb(lv_event_t *e)   // timing: how smooth a Settings scroll is
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL_BEGIN) anim_clock_start();
    else if (code == LV_EVENT_SCROLL) s_anim_steps++;
    else if (code == LV_EVENT_SCROLL_END) anim_clock_log("settings scroll");
}
static bool s_pill_drag;   // a finger moves one
bool nav_bright_held(void) { return s_pill_drag; }
static void pill_cb(lv_event_t *e)
{
    pill_t *pl = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    // The first 10 px decide (17 Dec): within ±35° of sideways the slider takes the
    // drag (the list stops scrolling) and keeps it till the finger lifts; steeper, it lets go and the
    // list scrolls. Nothing moves before that; a tap still sets it where it lands.
    static lv_point_t p0;
    static int mode;   // 0 undecided, 1 the slider's, -1 the list's
    static drag_val_t dv;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) { p0 = p; mode = (pl->vol && drag_from_top(p.y)) || (pl->held && watch_list_moving()) ? -1 : 0; ui_detent_begin(&pl->det, pl->pct, pl->min, 100); if (pl->held && !mode) pl->held(true); return; }
    if (code == LV_EVENT_PRESSING) {
        if (mode < 0) return;
        if (mode == 0) {
            mode = drag_slide_decide(p.x - p0.x, p.y - p0.y);
            if (mode < 0 && pl->held) pl->held(false);   // a swipe: it closes Now and changes nothing
            if (mode <= 0) return;
            s_pill_drag = true;
            ui_meas_begin(pl->held ? "now brightness" : pl->vol ? "volume pill" : "brightness pill");   // how smoothly it follows, in the log
            if (s_set_scroll) lv_obj_remove_flag(s_set_scroll, LV_OBJ_FLAG_SCROLLABLE);   // the finger drives the slider now
            if (pl->held) now_scroll_hold(true);
            drag_val_begin(&dv, pl->pct, pl->min, 100, pl->w - pl->h, p.x);
        }
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (s_set_scroll) lv_obj_add_flag(s_set_scroll, LV_OBJ_FLAG_SCROLLABLE);
        if (pl->held) now_scroll_hold(false);
        bool tap = code == LV_EVENT_RELEASED && mode == 0 && !pl->vol && !(pl->held && watch_list_moving());   // (Now's page began to scroll)
        int was = mode;
        mode = 0;
        if (s_pill_drag) ui_meas_end(pl->held ? "now brightness" : pl->vol ? "volume pill" : "brightness pill");
        s_pill_drag = false;
        if (pl->held) pl->held(false);
        if (tap) code = LV_EVENT_PRESSED;   // set where it landed, below, then saved
        else { ui_detent_end(); if (was > 0) pl->apply(pl->pct, true); return; }
    }
    {
        lv_area_t a;
        lv_obj_get_coords(pl->track, &a);
        int x = p.x - a.x1 - pl->h / 2;
        int pct = pl->vol ? drag_val_move(&dv, p.x) : pl->min + x * (100 - pl->min) / (pl->w - pl->h);
        pct = pct < pl->min ? pl->min : pct > 100 ? 100 : pct;
        if (pct != pl->pct) {
            pl->pct = pct;
            pill_show(pl);
            pl->apply(pct, false);
        }
        if (code == LV_EVENT_PRESSED) { ui_detent_end(); pl->apply(pl->pct, true); }   // a tap sets it quietly
        else ui_detent_move(&pl->det, pct, pl->min, 100);
    }
}

static void pill_build(lv_obj_t *parent, pill_t *pl)
{
    if (!pl->w) { pl->w = BRIGHT_W; pl->h = BRIGHT_H; }
    pl->track = box(parent, pl->w, pl->h, LV_RADIUS_CIRCLE, 0x3A3A3C);
    lv_obj_center(pl->track);
    lv_obj_set_style_clip_corner(pl->track, true, 0);
    lv_obj_add_flag(pl->track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(pl->track, LV_OBJ_FLAG_GESTURE_BUBBLE);
    pl->fill = box(pl->track, pl->w, pl->h, LV_RADIUS_CIRCLE, 0xFEFEFE);
    lv_obj_align(pl->fill, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_remove_flag(pl->fill, LV_OBJ_FLAG_CLICKABLE);
    ui_press_own_haptic(pl->track);   // a volume or brightness drag never buzzes (17 Dec)
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_PRESSED, pl);
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_PRESSING, pl);
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_RELEASED, pl);
    lv_obj_add_event_cb(pl->track, pill_cb, LV_EVENT_PRESS_LOST, pl);
    pill_show(pl);
}

static lv_obj_t *s_bright_val;   // "60%" at the right of the Brightness row, like Volume (11 Dec)
// The panel's brightness is a command on the same bus as the frames: sent from the drag it waited
// for the frame going out, on every 1 % (17 Dec: the drag lagged). Now the drag only
// notes the level; once per drawn frame, after it's out, the newest level is sent, if it changed.
static volatile int s_bright_want = -1, s_bright_sent = -1;
static void bright_frame_cb(lv_event_t *e)
{
    (void)e;
    int want = s_bright_want;
    if (want < 0 || want == s_bright_sent) return;
    s_bright_sent = want;
    bsp_display_brightness_set(want);
}
static void bright_same(int pct);
static void bright_apply(int pct, bool done)
{
    static bool hooked;
    if (!hooked) { hooked = true; lv_display_add_event_cb(lv_display_get_default(), bright_frame_cb, LV_EVENT_REFR_READY, NULL); }
    bright_same(pct);
    if (!done) { s_bright_want = pct; return; }
    s_bright_want = -1;
    s_bright_sent = -1;
    bsp_display_brightness_set(pct);   // the finger lifted: exactly where it ended
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_u8(n, "bright", (uint8_t)pct);
        nvs_commit(n);
        nvs_close(n);
    }
    ESP_LOGI("nav", "brightness %d%%", pct);
    use_log("brightness %d%%%s", pct, s_cell.track ? ", on Now" : "");
    bright_learn_touch(pct);
}
// ---- on Now, its last cell (30 Dec): this same pill, larger. A finger on it: it grows, and says how much
#define CELL_GROW_W 10
#define CELL_GROW_H 12
static struct { int x, y, w, h, k; lv_obj_t *sun, *on, *off; } s_cg;   // at rest; k: how far it has grown, 0..1000; the percent on the fill, and past it
static void cell_show(void)
{
    pill_t *pl = &s_cell;
    if (!pl->track) return;
    pl->w = s_cg.w + CELL_GROW_W * s_cg.k / 1000;
    pl->h = s_cg.h + CELL_GROW_H * s_cg.k / 1000;
    lv_obj_set_pos(pl->track, s_cg.x - (pl->w - s_cg.w) / 2, s_cg.y - (pl->h - s_cg.h) / 2);
    lv_obj_set_size(pl->track, pl->w, pl->h);
    lv_obj_set_height(pl->fill, pl->h);
    pill_show(pl);
    lv_obj_align(s_cg.sun, LV_ALIGN_LEFT_MID, (pl->h - ICON_SUN_W) / 2, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = i ? s_cg.off : s_cg.on;
        lv_obj_set_flag(l, LV_OBJ_FLAG_HIDDEN, !s_cg.k);
        if (!s_cg.k) continue;
        lv_label_set_text_fmt(l, "%d%%", pl->pct);
        lv_obj_set_style_text_opa(l, 255 * s_cg.k / 1000, 0);
        lv_obj_set_pos(l, pl->w - 24 - 72, (pl->h - lv_font_get_line_height(&inter_semibold_22)) / 2);   // the same place in both: one covers the other
    }
}
static void cell_grown(void *o, int32_t v) { (void)o; s_cg.k = LV_CLAMP(0, v, 1000); cell_show(); }
static void cell_held(bool on) { if (s_cell.track && (on || s_cg.k || gp_spring_running(&s_cg.k))) ui_grow_spring(&s_cg.k, cell_grown, NULL, s_cg.k, on ? 1000 : 0); }
void nav_bright_still(void)
{
    gp_spring_stop(&s_cg.k);
    if (s_cg.k) cell_grown(NULL, 0);
}
void nav_bright_at(int y)
{
    s_cg.y = y;
    if (s_cell.track) lv_obj_set_y(s_cell.track, y - (s_cell.h - s_cg.h) / 2);
}
static void cell_gone(lv_event_t *e)
{
    if (lv_event_get_target_obj(e) != s_cell.track) return;
    gp_spring_stop(&s_cg.k);
    s_cell.track = s_cell.fill = NULL;
    s_pill_drag = false;
}
static void bright_same(int pct)     // Settings and Now: one value, both show it
{
    s_bright_pill.pct = s_cell.pct = pct;
    if (s_bright_val) lv_label_set_text_fmt(s_bright_val, "%d%%", pct);
    pill_show(&s_bright_pill);
    cell_show();
}
static lv_obj_t *cell_pct(lv_obj_t *par, uint32_t col)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_set_style_text_font(l, &inter_semibold_22, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(l, 72);
    return l;
}
lv_obj_t *nav_bright_cell(lv_obj_t *page, int x, int y, int w, int h)
{
    static const lv_image_dsc_t SUN = { .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8, .w = ICON_SUN_W, .h = ICON_SUN_H, .stride = ICON_SUN_W },
                                        .data_size = sizeof(ICON_SUN), .data = ICON_SUN };
    gp_spring_stop(&s_cg.k);
    s_cg.x = x; s_cg.y = y; s_cg.w = w; s_cg.h = h; s_cg.k = 0;
    s_cell = (pill_t){ .pct = s_bright_pct, .min = BRIGHT_MIN, .apply = bright_apply, .w = w, .h = h, .held = cell_held };
    pill_build(page, &s_cell);
    lv_obj_align(s_cell.track, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_set_style_clip_corner(s_cell.track, false, 0);   // (its fill has the same round ends: nothing to clip, no layer)
    lv_obj_set_style_bg_color(s_cell.track, lv_color_hex(0x3A3A3E), 0);
    s_cg.off = cell_pct(s_cell.track, 0xFFFFFF);
    lv_obj_move_to_index(s_cg.off, 0);                      // under the fill
    s_cg.sun = lv_image_create(s_cell.fill);
    lv_image_set_src(s_cg.sun, &SUN);
    lv_obj_set_style_image_recolor(s_cg.sun, lv_color_hex(0x8E8E93), 0);
    lv_obj_set_style_image_recolor_opa(s_cg.sun, LV_OPA_COVER, 0);
    s_cg.on = cell_pct(s_cell.fill, 0x1C1C1E);
    lv_obj_add_event_cb(s_cell.track, cell_gone, LV_EVENT_DELETE, NULL);
    cell_show();
    return s_cell.track;
}


#if CONFIG_PUFFS_SPEAKER
// Speaker volume: same pill; a little chime on release so you hear the level.
static pill_t s_vol_pill = { .min = 10, .vol = true };   // never silent: Incognito is the mute (10 Dec)
static lv_obj_t *s_vol_val;   // "45%" at the right of the Volume row, live (10 Dec)
static void vol_apply(int pct, bool done)
{
    audio_set_volume(pct, done);
    if (s_vol_val) lv_label_set_text_fmt(s_vol_val, "%d%%", audio_volume());
    if (done) audio_chime(true);
}
void nav_volume_changed(void) { s_vol_pill.pct = audio_volume(); pill_show(&s_vol_pill); if (s_vol_val) lv_label_set_text_fmt(s_vol_val, "%d%%", s_vol_pill.pct); }   // Messages' buttons (hw_volume.c)
#endif

// Incognito (10 Dec, approved mockup): a pill at the top of the drawer.
// On: no chimes, no voice, replies as text only. Off: dark grey, grey text;
// on: white, black text.
// Its icon (16 Dec): a bell, slashed while Silent is on, that rings once when tapped
// (bell_anim.h; frames pre-drawn by tools/make_bell_icon.py). Only the icon redraws, 40 ms a frame
// for under half a second; nothing runs at rest.
extern const lv_image_dsc_t icon_bell_40, icon_bell_slash_40;
extern const lv_image_dsc_t *const icon_bell_on[BELL_ON_FRAMES], *const icon_bell_off[BELL_OFF_FRAMES];
static lv_obj_t *s_incog_pill, *s_incog_icon, *s_incog_label;
static lv_timer_t *s_bell_timer;
static int s_bell_frame;
static bool s_bell_on;
static void bell_stop(void)
{
    if (s_bell_timer) { lv_timer_delete(s_bell_timer); s_bell_timer = NULL; }
}
static void bell_tick(lv_timer_t *t)
{
    (void)t;
    if (++s_bell_frame >= bell_frames(s_bell_on)) {   // the last frame was the resting icon
        bell_stop();
        return;
    }
    lv_image_set_src(s_incog_icon, (s_bell_on ? icon_bell_on : icon_bell_off)[s_bell_frame]);
}
static void bell_ring(bool on)
{
    bell_stop();
    s_bell_on = on;
    s_bell_frame = 0;
    lv_image_set_src(s_incog_icon, (on ? icon_bell_on : icon_bell_off)[0]);
    s_bell_timer = lv_timer_create(bell_tick, BELL_FRAME_MS, NULL);
}
static void incog_show(void)
{
    bool on = audio_incognito();
    bell_stop();   // a change from elsewhere (the Mac's quiet / loud) shows at once, no ring
    lv_image_set_src(s_incog_icon, on ? &icon_bell_slash_40 : &icon_bell_40);
    // on: the status strip's orange (19 Dec: the white pill was easy to miss)
    lv_obj_set_style_bg_color(s_incog_pill, lv_color_hex(on ? 0xFF9F0A : 0x2C2C2E), 0);
    uint32_t ink = on ? 0xFFFFFD : 0x8E8E93;
    lv_obj_set_style_text_color(s_incog_label, lv_color_hex(ink), 0);
    lv_obj_set_style_image_recolor(s_incog_icon, lv_color_hex(ink), 0);
}
static void incog_cb(lv_event_t *e)
{
    (void)e;
    if (drawer_editing()) { drawer_edit_end(); return; }   // wiggling: the pill is Done
    audio_set_incognito(!audio_incognito());
    incog_show();
    bell_ring(audio_incognito());   // a tap rings the bell once (the buzz below starts with it)
    avatar_set_incognito(audio_incognito());
    // the person, 16 Dec: Silent buzzes like a phone's silent switch (two taps on, one light tap off).
    // Only this tap: the Mac's overnight "quiet"/"loud" stays still.
    haptic_play(audio_incognito() ? HAPTIC_SILENT_ON : HAPTIC_SILENT_OFF);
}

// The drawer stopped scrolling: what LVGL last sent for the bottom rows goes to the log, then the
// whole drawer is redrawn once (owner photo, 13 Dec: a pink piece of the Music icon from an
// earlier scroll stayed at rows ~428-440 under black; chat has done the same since 11 Dec)
static void apps_scroll_end_cb(lv_event_t *e)
{
    (void)e;
    fbtrace_rgb_log("drawer scroll end");
    lv_obj_invalidate(s_apps);
}

// (s_apps_bg: the drawer's view of the one shared gradient, ui_backdrop: Messages' bands, no copy)
static void build_apps(void)
{
    s_apps = new_screen();   // opaque, full screen, hidden
    lv_obj_set_style_bg_color(s_apps, lv_color_hex(A_BG), 0);
    // the same purple gradient as Messages and Alerts (22 Dec): one more view of the same bands,
    // opaque tiles copied straight onto the strip (no blend, nothing more in PSRAM); first child, under everything
    s_apps_bg = ui_backdrop_create(nav_chat_bands(), s_apps, 466);
    nav_chat_bands_view(s_apps_bg);

    // Three across (10 Dec, mockup incognito-3across): iOS-style icons
    // pre-rendered on the Mac (tools/make_icons.py), drawn 1:1, 24 px apart.
    // The whole drawer is one page that scrolls together (10 Dec): the
    // status row, the Incognito pill and the icons; no part stays fixed. Lower
    // rows may clip at the round edge on purpose. Pulling down (with the page
    // at its top) still closes the drawer (notes_drag_cb).
    #define APPS_GRID_Y  186                 // just under the pill
    // last night's drawer (742b71f, 21 Dec): 100 px icons, 24 px gaps,
    // columns 109, 233, 357, rows 166 apart; today's six apps in it, two full rows that scroll as before
    #define APPS_COL(c)  (233 + ((c) - 1) * 124)
    // Grabber, Silent pill and icons stack under the status strip (ui_status.h), equal gaps apart
    // (19 Dec). They start below UI_STATUS_BOTTOM: at
    // y 27 the grabber and the pill's top sat under the strip (19 Dec).
    #define APPS_GAP       18                                    // grabber -> pill -> icons
    #define APPS_GRAB_H    6
    #define APPS_PILL_H    56
    #define APPS_GRAB_TOP  (UI_STATUS_BOTTOM + 8)                // 48: 8 px under the strip
    // Nothing of the page shows above APPS_CLIP, 8 px under the bar: scrolled, the pill can't slide up behind it
    #define APPS_PILL_TOP  (APPS_GRAB_TOP + APPS_GRAB_H + APPS_GAP)   // 72
    #define APPS_ICON_TOP  (APPS_PILL_TOP + APPS_PILL_H + APPS_GAP)   // 146: first row's 100 px icons
    #define APPS_ROW(r)  (APPS_ICON_TOP + APP_ICON / 2 - APPS_GRID_Y + (r) * 166)   // 166: the next row clears a name by 16 px
    s_apps_grid = lv_obj_create(s_apps);
    lv_obj_remove_style_all(s_apps_grid);
    lv_obj_set_size(s_apps_grid, 466, 466 - APPS_CLIP);
    lv_obj_set_pos(s_apps_grid, 0, APPS_CLIP);
    lv_obj_set_style_pad_bottom(s_apps_grid, 48, 0);   // the last labels can come up clear of the bottom edge
    lv_obj_add_flag(s_apps_grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_remove_flag(s_apps_grid, LV_OBJ_FLAG_SCROLL_ELASTIC);   // at the top a pull down is the drawer's, not a rubber band
    lv_obj_set_scroll_dir(s_apps_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_apps_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_apps_grid, apps_scroll_end_cb, LV_EVENT_SCROLL_END, NULL);
    ui_meas_scroll(s_apps_grid, "drawer scroll");   // tear meter (27 Dec)
    // Six apps, two full rows (21 Dec): Haptics moved into Settings, Live into Settings > AI.
    // Bottom row's names: Inter 28 boxes at y 360-396, inside the circle (r 233) every name in one style (drawer_label);
    // test_drawer_layout renders the drawer and checks no name's ink falls outside it.
    icon_tile(TILE_CHAT, APPS_COL(0), APPS_ROW(0) + APPS_GRID_Y, &icon_chat, "Chat");
    icon_tile(TILE_PALS, APPS_COL(1), APPS_ROW(0) + APPS_GRID_Y, &icon_pals, "Faces");   // Faces (owner's card, 23 Dec; was Characters); code names stay
    icon_tile(TILE_MUSIC, APPS_COL(2), APPS_ROW(0) + APPS_GRID_Y, &icon_music, "Sonos");   // named Sonos, Sonos logo icon (19 Dec)
    // Cameras (Google Home camera alerts, mockup cameras-app.png OK'd 17 Dec)
    icon_tile(TILE_CAMS, APPS_COL(0), APPS_ROW(1) + APPS_GRID_Y, &icon_cameras, "Cameras");
    icon_tile(TILE_SETTINGS, APPS_COL(1), APPS_ROW(1) + APPS_GRID_Y, &icon_settings, "Settings");
    // Guide: a QR code for guide.html that people scan (19 Dec)
    icon_tile(TILE_GUIDE, APPS_COL(2), APPS_ROW(1) + APPS_GRID_Y, &icon_guide, "Guide");
    // Gallery: every drawing, 3 across with no gaps (22 Dec; gallery.c), a third row
    icon_tile(TILE_GALLERY, APPS_COL(1), APPS_ROW(2) + APPS_GRID_Y, &icon_gallery, "Gallery");
#if CONFIG_PUFFS_VOICE_NOTES
    // Voice notes
    icon_tile(TILE_NOTES, APPS_COL(0), APPS_ROW(2) + APPS_GRID_Y, &icon_notes, "Notes");
#endif
    // Force: how hard the glass is pressed (29 Dec; force_app.c)
    icon_tile(TILE_FORCE, APPS_COL(2), APPS_ROW(2) + APPS_GRID_Y, &icon_force, "Force");
    // Alerts: an app since Now has the pull down (29 Dec), its count on its icon
    watch_attach_tile_badge(icon_tile(TILE_ALERTS, APPS_COL(0), APPS_ROW(3) + APPS_GRID_Y, &icon_alerts, "Alerts"));
    drawer_order_load();   // the owner's own order (hold an icon to move it), new apps at the end
    // Incognito: a big pill, as tall as Watching's Change / Looks good buttons
    // (56 px), 40 px glyph, 26 px label; 30 px under the status row and 30 px
    // above the icons (10 Dec)
    s_incog_pill = box(s_apps_grid, 220, APPS_PILL_H, LV_RADIUS_CIRCLE, 0x2C2C2E);
    page_at(s_incog_pill, 233, APPS_PILL_TOP + APPS_PILL_H / 2);   // centre 100 (19 Dec)
    lv_obj_set_flex_flow(s_incog_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_incog_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_incog_pill, 8, 0);
    lv_obj_add_flag(s_incog_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(s_incog_pill, 8);
    lv_obj_add_event_cb(s_incog_pill, incog_cb, LV_EVENT_CLICKED, NULL);
    s_incog_icon = lv_image_create(s_incog_pill);
    lv_image_set_src(s_incog_icon, &icon_bell_40);
    lv_obj_add_flag(s_incog_icon, LV_OBJ_FLAG_FLOATING);   // out of the row: at the far left (16 Dec)
    lv_obj_align(s_incog_icon, LV_ALIGN_LEFT_MID, 18, 0);
    lv_obj_set_style_image_recolor_opa(s_incog_icon, LV_OPA_COVER, 0);
    s_incog_label = label(s_incog_pill, &inter_regular_28, 0x8E8E93, "Silent");
    lv_obj_add_flag(s_incog_label, LV_OBJ_FLAG_FLOATING);   // bell on one side, Silent on the other (16 Dec)
    lv_obj_align(s_incog_label, LV_ALIGN_RIGHT_MID, -22, 0);
    ui_press_add(s_incog_pill);
    ui_press_own_haptic(s_incog_pill);   // it plays Silent on/off itself
    incog_show();
    // no Watching icon any more (18 Dec): the unread count is the home badge's alone
    // Dark mode, Recording and Brightness live in Settings (owner, layout A)
    // its grab bar is the shared one (apply_sheet, ui_sheet_grabber), in the room kept by APPS_GRAB_TOP
}

// ------------------------------------------------- the drawer's order: hold, wiggle, move (like iOS)
// 22 Dec: hold, wiggle and move, like iOS; a haptic when it takes,
// icon and title moving as one.
// Each app is one unit (icon and name in one box: s_tile_unit) that wiggles and moves as one. Hold an icon: music.down
// plays once, every unit wiggles (Apple's: a sine swing, ±3°, 130 ms each way, no bob: side to side only, each at
// a random phase), a white Done shows, taps open nothing. Drag one: it lifts (a 1.15 picture of it), the others slide
// out of its way on the one motion curve (ui_motion_curve.h), it drops into its slot. Done, the button, or closing the
// drawer ends it; the order is kept in NVS ("drawer_order", tile ids), new apps at the end. Nothing turns live: each
// unit's upright picture is put together once (its icon's own pixels and a snapshot of its name), up to 8 tilts are made
// from it a couple a tick on the same canvas (de_rotate565a8, PSRAM; fewer when PSRAM is short), and swapped in. The held
// icon wiggles on until it moves (22 Dec: Faces, then Characters, they grew and shrank: it lifted on the hold).
static const int8_t s_drawer_known[] = { TILE_CHAT, TILE_PALS, TILE_MUSIC, TILE_CAMS, TILE_SETTINGS,
#if CONFIG_PUFFS_VOICE_NOTES
    TILE_NOTES,
#endif
    TILE_GUIDE, TILE_GALLERY, TILE_FORCE, TILE_ALERTS };
#define DRAWER_N ((int)sizeof(s_drawer_known))
static int8_t s_order[DE_MAX];
static int s_order_n;
static struct {
    bool on;
    int levels;                          // tilts per unit (odd; the middle one is upright: base)
    lv_timer_t *tick;
    uint8_t *px[TILES_N][DE_LEVELS_MAX]; // px[id][levels / 2]: the upright picture
    lv_image_dsc_t dsc[TILES_N][DE_LEVELS_MAX];
    int8_t shown[TILES_N], sway[TILES_N];
    uint16_t ph[TILES_N];
    bool pal_freed, started;             // the pal's frames lent for the tilts; tilts sized (after they went)
    int16_t snap_next, make_next;        // next unit to put together, next tilt (de_make_order x units) to make
                                         // (16 bits: "no room" sets 1 << 14, which an int8_t made 0, so it began again)
    uint8_t *lift_px;
    lv_image_dsc_t lift;
    int held;                            // tile id held, -1 none
    bool lifted;
    lv_point_t down, grab;
    int64_t on_us, drag_us;
    uint32_t frames, drag_frames;
    int64_t drag_ms;
    int made, make_ms, snap_ms;
} EXT_RAM_BSS_ATTR s_de;   // PSRAM (27 Dec iram-1): 3.6 KB off internal .data; zero at boot, held set -1 in drawer_edit_begin. Touched only from LVGL's task (no ISR/DMA/flash write)

bool nav_de_in_psram(void) { return esp_ptr_external_ram(&s_de); }   // the boot "iram:" line

static void slot_xy(int slot, int *cx, int *cy)   // the icon's middle on the page
{
    *cx = de_slot_x(slot, s_order_n, APPS_COL(0), APPS_COL(1) - APPS_COL(0));   // a part-filled last row centred
    *cy = APPS_ROW(slot / DE_COLS) + APPS_GRID_Y;
}
static void tile_put(int id, int slot)
{
    int cx, cy;
    slot_xy(slot, &cx, &cy);
    unit_at(s_tile_unit[id], cx, cy);
}
static void de_slide_exec(void *o, int32_t v)   // v 1024 -> 0: the offset it started with, eased away
{
    lv_obj_t *obj = o;
    intptr_t ud = (intptr_t)lv_obj_get_user_data(obj);
    int32_t fx = (int32_t)ud >> 16, fy = (int16_t)(ud & 0xFFFF);
    float k = 1.0f - ui_motion_ease(1.0f - v / 1024.0f);
    lv_obj_set_style_translate_x(obj, (int32_t)(fx * k), 0);
    lv_obj_set_style_translate_y(obj, (int32_t)(fy * k), 0);
}
static void de_slide(lv_obj_t *o, int dx, int dy)
{
    lv_anim_delete(o, de_slide_exec);
    if (!dx && !dy) { lv_obj_set_style_translate_x(o, 0, 0); lv_obj_set_style_translate_y(o, 0, 0); return; }
    lv_obj_set_user_data(o, (void *)(intptr_t)(((int32_t)dx << 16) | (uint16_t)(int16_t)dy));
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, de_slide_exec);
    lv_anim_set_values(&a, 1024, 0);
    lv_anim_set_duration(&a, UI_MOTION_GLIDE_MS);
    lv_anim_start(&a);
    de_slide_exec(o, 1024);
}
// Every unit to its slot; moved ones slide from where they're drawn now (all but `still`)
static void tiles_place(bool slide, int still)
{
    for (int s = 0; s < s_order_n; s++) {
        int id = s_order[s];
        lv_obj_t *u = s_tile_unit[id];
        if (!u) continue;
        lv_area_t was, now;
        lv_obj_get_coords(u, &was);   // (coords include the translate)
        int32_t tx = lv_obj_get_style_translate_x(u, 0), ty = lv_obj_get_style_translate_y(u, 0);
        tile_put(id, s);
        if (!slide || id == still) continue;
        lv_obj_update_layout(u);
        lv_obj_get_coords(u, &now);
        de_slide(u, was.x1 + tx - now.x1, was.y1 + ty - now.y1);
    }
}
static void drawer_order_load(void)
{
    char saved[64] = "";
    nvs_handle_t n;
    size_t len = sizeof(saved);
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) {
        if (nvs_get_str(n, "drawer_order", saved, &len) != ESP_OK) saved[0] = 0;
        nvs_close(n);
    }
    s_order_n = de_order_parse(saved, s_drawer_known, DRAWER_N, s_order);
    tiles_place(false, -1);
}
static void drawer_order_save(void)
{
    char out[64];
    de_order_format(s_order, s_order_n, out, sizeof(out));
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) {
        nvs_set_str(n, "drawer_order", out);
        nvs_commit(n);
        nvs_close(n);
    }
    use_log("drawer order kept: %s", out);
}

static void de_frame(lv_image_dsc_t *d, uint8_t *px, int w, int h)
{
    memset(d, 0, sizeof(*d));
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_RGB565A8;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w * 2;
    d->data_size = w * h * 3;
    d->data = px;
}
#define DE_FRAME_BYTES (DE_UNIT_W * DE_UNIT_H * 3)
// The unit upright, as RGB565A8 on its canvas (PSRAM): its icon's own pixels, then a snapshot of its name laid over
// (a small one: the name alone). NULL without room.
static uint8_t *de_compose(int id)
{
    uint8_t *px = heap_caps_calloc(1, DE_FRAME_BYTES, MALLOC_CAP_SPIRAM);
    if (!px) return NULL;
    uint16_t *c = (uint16_t *)px;
    uint8_t *a = px + DE_UNIT_W * DE_UNIT_H * 2;
    const lv_image_dsc_t *ic = s_tile_src[id];
    int ix = (DE_UNIT_W - APP_ICON) / 2, iy = DE_UNIT_ICON_Y;
    if (ic && ic->data && ic->header.cf == LV_COLOR_FORMAT_RGB565A8 && ic->header.w == APP_ICON && ic->header.h == APP_ICON) {
        const uint16_t *sc = (const uint16_t *)ic->data;
        const uint8_t *sa = ic->data + APP_ICON * APP_ICON * 2;
        for (int y = 0; y < APP_ICON; y++) {
            memcpy(c + (iy + y) * DE_UNIT_W + ix, sc + y * APP_ICON, APP_ICON * 2);
            memcpy(a + (iy + y) * DE_UNIT_W + ix, sa + y * APP_ICON, APP_ICON);
        }
    }
    lv_obj_t *l = s_tile_lbl[id];
    lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
    lv_draw_buf_t *b = lv_snapshot_take(l, LV_COLOR_FORMAT_ARGB8888);
    if (b) {
        lv_area_t lu, uu;
        lv_obj_get_coords(l, &lu);
        lv_obj_get_coords(s_tile_unit[id], &uu);
        int32_t ext = ((int32_t)b->header.w - lv_area_get_width(&lu)) / 2;   // (the snapshot's room for the shadow)
        int ox = lu.x1 - uu.x1 - ext;
        int oy = lu.y1 - uu.y1 - ext;
        for (int y = 0; y < (int)b->header.h; y++) {
            int dy = oy + y;
            if (dy < 0 || dy >= DE_UNIT_H) continue;
            const uint8_t *row = b->data + (size_t)y * b->header.stride;
            for (int x = 0; x < (int)b->header.w; x++) {
                int dx = ox + x;
                if (dx < 0 || dx >= DE_UNIT_W) continue;
                const uint8_t *p = row + x * 4;   // B G R A (premultiplied or not, its alpha decides)
                unsigned sa = p[3];
                if (!sa) continue;
                int o = dy * DE_UNIT_W + dx;
                unsigned da = a[o], oa = sa + da * (255 - sa) / 255;
                uint16_t s565 = (uint16_t)(((p[2] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[0] >> 3));
                if (!da || sa == 255) c[o] = s565;
                else {   // over what's there, by alpha
                    unsigned d = c[o], ws = sa * 255, wd = da * (255 - sa), w = ws + wd;
                    unsigned r = (((s565 >> 11) * ws) + ((d >> 11) * wd)) / w, g = ((((s565 >> 5) & 63) * ws) + (((d >> 5) & 63) * wd)) / w,
                             bl = (((s565 & 31) * ws) + ((d & 31) * wd)) / w;
                    c[o] = (uint16_t)(r << 11 | g << 5 | bl);
                }
                a[o] = (uint8_t)oa;
            }
        }
        lv_draw_buf_destroy(b);
    }
    return px;
}
static void de_free_frames(void)
{
    for (int i = 0; i < TILES_N; i++) {
        if (s_tile_frame[i]) lv_image_set_src(s_tile_frame[i], NULL);
        for (int k = 0; k < DE_LEVELS_MAX; k++)
            if (s_de.px[i][k]) { lv_image_cache_drop(&s_de.dsc[i][k]); heap_caps_free(s_de.px[i][k]); s_de.px[i][k] = NULL; }
    }
    if (s_de.lift_px) { lv_image_cache_drop(&s_de.lift); heap_caps_free(s_de.lift_px); s_de.lift_px = NULL; }
}
// A little each tick: an upright picture (~3 ms), then tilts (a few ms each), all units' far ones first
static void de_make_some(int budget)
{
    int mid = s_de.levels / 2;
    while (budget > 0 && s_de.snap_next < s_order_n) {
        int id = s_order[s_de.snap_next++];
        int64_t t0 = esp_timer_get_time();
        uint8_t *px = de_compose(id);
        if (px) {
            s_de.px[id][mid] = px;
            de_frame(&s_de.dsc[id][mid], px, DE_UNIT_W, DE_UNIT_H);
            s_de.shown[id] = -1;
        }
        s_de.snap_ms += (int)((esp_timer_get_time() - t0) / 1000);
        budget--;
    }
    if (s_de.snap_next < s_order_n) return;
    while (budget > 0) {
        int i = s_de.make_next / s_order_n, k = de_make_order(i, s_de.levels);
        if (k < 0) return;
        int id = s_order[s_de.make_next % s_order_n];
        s_de.make_next++;
        if (!s_de.px[id][mid] || s_de.px[id][k]) continue;
        int64_t t0 = esp_timer_get_time();
        uint8_t *px = heap_caps_malloc(DE_FRAME_BYTES, MALLOC_CAP_SPIRAM);
        if (!px) { s_de.make_next = 1 << 14; return; }   // no room: what's made is used (the nearest tilt)
        de_rotate565a8(s_de.px[id][mid], DE_UNIT_W, DE_UNIT_H, px, DE_UNIT_W, DE_UNIT_H, de_level_deg(k, s_de.levels), 1.0f);
        s_de.px[id][k] = px;
        de_frame(&s_de.dsc[id][k], px, DE_UNIT_W, DE_UNIT_H);
        s_de.made++;
        s_de.make_ms += (int)((esp_timer_get_time() - t0) / 1000);
        budget--;
    }
}
// The made tilt nearest an angle (the upright one when none nearer is made yet)
static int de_nearest(int id, float deg)
{
    int want = de_level(deg, s_de.levels), best = -1;
    for (int k = 0; k < s_de.levels; k++)
        if (s_de.px[id][k] && (best < 0 || abs(k - want) < abs(best - want))) best = k;
    return best;
}
static void de_show(int id, int k, int sway)
{
    lv_obj_t *f = s_tile_frame[id];
    if (lv_image_get_src(f) != &s_de.dsc[id][k]) lv_image_set_src(f, &s_de.dsc[id][k]);
    if (lv_obj_has_flag(f, LV_OBJ_FLAG_HIDDEN)) {   // from now on its picture, never the live unit again till the end
        lv_obj_remove_flag(f, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(s_tile_img[id], LV_OPA_TRANSP, 0);   // not drawn, still takes the press
        lv_obj_add_flag(s_tile_lbl[id], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_translate_x(f, sway, 0);   // (only without tilts: side to side, never up and down)
}
static void de_tick(lv_timer_t *tm)
{
    (void)tm;
    if (!s_de.started) {   // sized once the pal's frames are back in PSRAM (or 400 ms on)
        int64_t waited = esp_timer_get_time() - s_de.on_us;
        if (s_de.pal_freed && !sprites_frames_released() && waited < 400000) return;
        size_t free_ps = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        s_de.levels = de_levels_for(free_ps > DE_PSRAM_KEEP ? free_ps - DE_PSRAM_KEEP : 0, s_order_n, DE_FRAME_BYTES);
        s_de.started = true;
        use_log("drawer edit: on (%d tilts a unit, PSRAM %u KB free, pal %s, %d ms)", s_de.levels, (unsigned)(free_ps / 1024),
                s_de.pal_freed ? (sprites_frames_released() ? "lent" : "not lent yet") : "not playing", (int)(waited / 1000));
    }
    de_make_some(2);
    uint32_t ms = (uint32_t)((esp_timer_get_time() - s_de.on_us) / 1000);
    for (int s = 0; s < s_order_n; s++) {
        int id = s_order[s];
        if (s_de.lifted && id == s_de.held) continue;
        int k = de_nearest(id, de_angle(ms, s_de.ph[id]));
        if (k < 0) continue;
        int sway = s_de.levels >= 3 ? 0 : de_sway(ms, s_de.ph[id]);
        if (k == s_de.shown[id] && sway == s_de.sway[id]) continue;
        s_de.shown[id] = (int8_t)k;
        s_de.sway[id] = (int8_t)sway;
        de_show(id, k, sway);
    }
}
static void de_render_cb(lv_event_t *e)
{
    (void)e;
    if (!s_de.on) return;
    s_de.frames++;
    if (s_de.lifted) s_de.drag_frames++;
}
// Done (22 Dec): a white pill of its own on the drawer,
// over the page and everything on it, where the Silent pill sits (that one hides while it shows); made on first use
static lv_obj_t *s_de_done;
static void de_done_cb(lv_event_t *e) { (void)e; drawer_edit_end(); }
static void de_pill_show(void)
{
    if (!s_de_done && s_de.on) {
        s_de_done = box(s_apps, 220, APPS_PILL_H, LV_RADIUS_CIRCLE, 0xFFFFFD);
        lv_obj_set_style_bg_opa(s_de_done, LV_OPA_COVER, 0);
        lv_obj_align(s_de_done, LV_ALIGN_TOP_MID, 0, APPS_PILL_TOP);
        lv_obj_t *l = label(s_de_done, &inter_regular_28, 0x000001, "Done");
        lv_obj_center(l);
        lv_obj_add_flag(s_de_done, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s_de_done, 8);
        lv_obj_add_event_cb(s_de_done, de_done_cb, LV_EVENT_CLICKED, NULL);
        ui_press_add(s_de_done);
    }
    if (s_de_done) {
        if (s_de.on) { lv_obj_remove_flag(s_de_done, LV_OBJ_FLAG_HIDDEN); lv_obj_move_foreground(s_de_done); }
        else lv_obj_add_flag(s_de_done, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_de.on) lv_obj_add_flag(s_incog_pill, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(s_incog_pill, LV_OBJ_FLAG_HIDDEN);
}
static void drawer_edit_begin(void)
{
    if (s_de.on) return;
    s_de.on = true;
    s_de.held = -1;   // (was the static initializer: s_de is zero-init PSRAM now)
    s_de.frames = s_de.drag_frames = 0;
    s_de.drag_ms = 0;
    s_de.made = s_de.make_ms = s_de.snap_ms = 0;
    s_de.snap_next = 0;
    s_de.make_next = 0;
    s_de.on_us = esp_timer_get_time();
    if (!screen_pass_running()) haptic_play_named("music.down");   // when it takes; a pass is silent
    camcards_release(true);   // the camera cards' pictures go (made again when wanted): room for the tilts
    // The drawer covers the pal: its frames (~870 KB) are lent for the tilts and come back at Done (22 Dec:
    // it went up and down, not left and right: with 1 MB free no tilt fitted, only the bob showed)
    s_de.pal_freed = sprites_active();   // its own hold (26 Dec): never brought back under another's
    if (s_de.pal_freed) arena_lend(SPR_LEND_DRAWER, true);
    s_de.started = false;
    s_de.levels = 0;
    for (int s = 0; s < s_order_n; s++) {
        int id = s_order[s];
        s_de.shown[id] = -1;
        s_de.sway[id] = 0;
        s_de.ph[id] = (uint16_t)(esp_random() % (2 * DE_HALF_MS));   // each its own phase (Apple)
        lv_obj_add_flag(s_tile_img[id], UI_PRESS_OWN_HAPTIC);   // taps open nothing: no tick either
    }
    de_pill_show();
    if (!s_de.tick) s_de.tick = lv_timer_create(de_tick, DE_TICK_MS, NULL);
    static bool hooked;
    if (!hooked) { lv_display_add_event_cb(lv_display_get_default(), de_render_cb, LV_EVENT_RENDER_READY, NULL); hooked = true; }
}
static void de_drop(void);
static void drawer_edit_end(void)
{
    if (!s_de.on) return;
    if (s_de.held >= 0) de_drop();
    s_de.on = false;
    if (s_de.tick) { lv_timer_delete(s_de.tick); s_de.tick = NULL; }
    for (int s = 0; s < s_order_n; s++) {
        int id = s_order[s];
        lv_obj_set_style_opa(s_tile_img[id], LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_tile_lbl[id], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_tile_frame[id], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_translate_x(s_tile_frame[id], 0, 0);
        lv_obj_remove_flag(s_tile_img[id], UI_PRESS_OWN_HAPTIC);
        s_de.shown[id] = -1;
    }
    de_free_frames();
    if (s_de.pal_freed) { arena_lend(SPR_LEND_DRAWER, false); s_de.pal_freed = false; }   // the pal's frames back
    lv_obj_add_flag(s_apps_grid, LV_OBJ_FLAG_SCROLLABLE);
    tiles_place(false, -1);
    de_pill_show();
    drawer_order_save();
    int ms = (int)((esp_timer_get_time() - s_de.on_us) / 1000);
    use_log("drawer edit: wiggle %.1f fps (%lu frames in %d ms), drag %.1f fps (%lu frames in %d ms); %d tilts (of %d a unit) in %d ms, uprights in %d ms",
            ms > 0 ? s_de.frames * 1000.0f / ms : 0.0f, (unsigned long)s_de.frames, ms,
            s_de.drag_ms > 0 ? s_de.drag_frames * 1000.0f / s_de.drag_ms : 0.0f, (unsigned long)s_de.drag_frames, (int)s_de.drag_ms,
            s_de.made, s_de.levels, s_de.make_ms, s_de.snap_ms);
}
static bool drawer_editing(void) { return s_de.on; }
bool nav_drawer_edit_button(void)   // the button while wiggling: Done (main.c, BOOT)
{
    bool was = false;
    bsp_display_lock(-1);
    if (s_de.on) { drawer_edit_end(); was = true; }
    bsp_display_unlock();
    return was;
}

static void de_page_point(lv_point_t *p)   // the finger, in page coordinates (APPS_COL / APPS_ROW + APPS_GRID_Y)
{
    lv_indev_get_point(lv_indev_active(), p);
    p->y += lv_obj_get_scroll_y(s_apps_grid) - lv_obj_get_y(s_apps_grid) - lv_obj_get_style_translate_y(s_apps, 0) + APPS_CLIP;
}
static void de_lift(int id)   // it moved: a 1.15 picture of it follows the finger
{
    lv_obj_t *u = s_tile_unit[id], *f = s_tile_frame[id];
    lv_anim_delete(s_tile_img[id], NULL);   // the press dip's: never a live scale under the finger
    lv_obj_set_style_transform_scale(s_tile_img[id], 256, 0);
    lv_anim_delete(u, de_slide_exec);
    if (s_de.lift_px) { lv_image_cache_drop(&s_de.lift); heap_caps_free(s_de.lift_px); s_de.lift_px = NULL; }
    uint8_t *base = s_de.px[id][s_de.levels / 2];
    if (base && (s_de.lift_px = heap_caps_malloc(DE_LIFT_W * DE_LIFT_H * 3, MALLOC_CAP_SPIRAM))) {
        de_rotate565a8(base, DE_UNIT_W, DE_UNIT_H, s_de.lift_px, DE_LIFT_W, DE_LIFT_H, 0, DE_LIFT);
        de_frame(&s_de.lift, s_de.lift_px, DE_LIFT_W, DE_LIFT_H);
        lv_image_set_src(f, &s_de.lift);
        lv_obj_remove_flag(f, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_translate_y(f, 0, 0);
        lv_obj_set_style_opa(s_tile_img[id], LV_OPA_TRANSP, 0);
        lv_obj_add_flag(s_tile_lbl[id], LV_OBJ_FLAG_HIDDEN);
    }
    s_de.lifted = true;
    s_de.drag_us = esp_timer_get_time();
    lv_obj_move_foreground(u);
    int s = de_order_find(s_order, s_order_n, id), cx, cy;
    slot_xy(s, &cx, &cy);
    lv_point_t p;
    de_page_point(&p);
    s_de.grab.x = p.x - cx;
    s_de.grab.y = p.y - cy;
    tile_put(id, s);
    lv_obj_set_style_translate_x(u, 0, 0);
    lv_obj_set_style_translate_y(u, 0, 0);
}
static void de_follow(int id)
{
    lv_point_t p;
    de_page_point(&p);
    int cx = p.x - s_de.grab.x, cy = p.y - s_de.grab.y;
    int from = de_order_find(s_order, s_order_n, id);
    int to = de_slot_at(cx, cy, s_order_n, APPS_COL(0), APPS_COL(1) - APPS_COL(0), APPS_ROW(0) + APPS_GRID_Y, 166);
    if (to != from) { de_order_move(s_order, s_order_n, from, to); tiles_place(true, id); from = to; }
    int sx, sy;
    slot_xy(from, &sx, &sy);
    lv_obj_t *u = s_tile_unit[id];
    lv_anim_delete(u, de_slide_exec);
    lv_obj_set_style_translate_x(u, cx - sx, 0);
    lv_obj_set_style_translate_y(u, cy - sy, 0);
}
static void de_drop(void)
{
    int id = s_de.held;
    s_de.held = -1;
    lv_obj_add_flag(s_apps_grid, LV_OBJ_FLAG_SCROLLABLE);
    if (id < 0 || !s_de.lifted) { s_de.lifted = false; return; }
    s_de.lifted = false;
    s_de.drag_ms += (esp_timer_get_time() - s_de.drag_us) / 1000;
    lv_obj_t *u = s_tile_unit[id];
    s_de.shown[id] = -1;   // its tilts again from the next tick (the lifted picture goes back to PSRAM)
    if (s_de.lift_px) {
        lv_image_set_src(s_tile_frame[id], NULL);
        lv_image_cache_drop(&s_de.lift);
        heap_caps_free(s_de.lift_px);
        s_de.lift_px = NULL;
    }
    if (!s_de.px[id][s_de.levels / 2]) {   // (no picture of it: the unit itself)
        lv_obj_add_flag(s_tile_frame[id], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(s_tile_img[id], LV_OPA_COVER, 0);
        lv_obj_remove_flag(s_tile_lbl[id], LV_OBJ_FLAG_HIDDEN);
    } else de_tick(NULL);
    int32_t tx = lv_obj_get_style_translate_x(u, 0), ty = lv_obj_get_style_translate_y(u, 0);
    tile_put(id, de_order_find(s_order, s_order_n, id));
    de_slide(u, tx, ty);   // into its place on the curve
    drawer_order_save();
}
static void tile_edit_cb(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_LONG_PRESSED) {
        if (s_de.on) return;   // (wiggling already: PRESSED took it)
        lv_obj_remove_flag(s_apps_grid, LV_OBJ_FLAG_SCROLLABLE);
        drawer_edit_begin();
        s_de.held = id;   // it wiggles on with the rest; it lifts once the finger moves (PRESSING)
        s_de.lifted = false;
        lv_indev_get_point(lv_indev_active(), &s_de.down);
        return;
    }
    if (!s_de.on) return;
    if (c == LV_EVENT_PRESSED) {
        s_de.held = id;
        s_de.lifted = false;
        lv_indev_get_point(lv_indev_active(), &s_de.down);
        lv_obj_remove_flag(s_apps_grid, LV_OBJ_FLAG_SCROLLABLE);   // the page holds still under a held icon
    } else if (c == LV_EVENT_PRESSING && s_de.held == id) {
        if (!s_de.lifted) {
            lv_point_t p;
            lv_indev_get_point(lv_indev_active(), &p);
            if (LV_ABS(p.x - s_de.down.x) + LV_ABS(p.y - s_de.down.y) < DE_DRAG_PX) return;
            de_lift(id);
        }
        de_follow(id);
    } else if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && s_de.held == id) {
        de_drop();
    }
}
static void tile_edit_hook(lv_obj_t *t, int i)
{
    lv_obj_add_event_cb(t, tile_edit_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(t, tile_edit_cb, LV_EVENT_PRESSED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(t, tile_edit_cb, LV_EVENT_PRESSING, (void *)(intptr_t)i);
    lv_obj_add_event_cb(t, tile_edit_cb, LV_EVENT_RELEASED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(t, tile_edit_cb, LV_EVENT_PRESS_LOST, (void *)(intptr_t)i);
}

// ------------------------------------------------------------------- pals
//
// Pick which pal lives on the keychain. Swipe left and right; Choose saves it.

// The list comes from the card: every folder under /sdcard/puffs/sprites with
// an idle row, in the card's order, named after its folder (face_title: "fishy-otter" is Fishy Otter).
// Nothing private is ever written into the code. 27 Dec: the built-in names table went
// (Tansy, Moss, Fox... all hidden); it only put Pip and Juniper first.
#define PALS_MAX 24   // was 16: the card outgrew it (23 Dec: reindeer4/5 uploaded but missing from Faces, the scan stopped at 16)
// hidden pals live in puffs/sprites-retired/ (the Faces "hide" moves the folder there), outside
// the scanned folder: no list of retired names here, so a new face can reuse an old name (27 Dec, Pip)
static EXT_RAM_BSS_ATTR char PAL_DIR[PALS_MAX][24], PAL_NAME[PALS_MAX][24];   // PSRAM: 24 pals in internal RAM cost ~2 KB
static int PALS_N;
static void pals_scan(void)
{
    int n = 0;
    DIR *d = opendir("/sdcard/puffs/sprites");
    struct dirent *e;
    while (d && (e = readdir(d)) && n < PALS_MAX) {
        // skip hidden folders and the uploader's "x.new" / "x.old-1": a half-copied
        // set showed up and froze when picked (Santa, 9 Dec)
        if (e->d_name[0] == '.' || strchr(e->d_name, '.') || strlen(e->d_name) >= sizeof(PAL_DIR[0])) continue;
        if (!sprites_pal_present(e->d_name)) continue;
        strlcpy(PAL_DIR[n], e->d_name, sizeof(PAL_DIR[n]));
        face_title(e->d_name, PAL_NAME[n], sizeof(PAL_NAME[n]));
        n++;
    }
    if (d) closedir(d);
    if (n == 0) {   // no card: still show the fallback face, as "not on the card" (was Tansy, hidden since 13 Dec)
        strlcpy(PAL_DIR[0], PAL_FALLBACK, sizeof(PAL_DIR[0]));
        face_title(PAL_FALLBACK, PAL_NAME[0], sizeof(PAL_NAME[0]));
        n = 1;
    }
    PALS_N = n;
    ESP_LOGI("nav", "pals: %d on the card", n);
}
// Settings' character row (21 Dec): the pal's head and face, centred in a filled 84 px circle
// (owner photo, 21 Dec: the old Pals tile's crop showed only the top of the dog's head), baked once per pal from
// its first idle frame into PSRAM (RGB565 + alpha: outside the circle is see-through). Drawn 1:1: nothing is scaled or masked per frame. Made at boot, after a pick
// (pal_pick_home, once home has slid in) and once Settings has slid in if the pal wasn't up yet; never in a draw or
// event callback.
#define PAL_ROW_PIC 84
static lv_obj_t *s_pal_row_img, *s_pal_row_face, *s_pal_row_initial, *s_pal_row_name;
static uint8_t *s_pal_row_px;             // 84 x 84 x 3: ~21 KB, PSRAM
static lv_image_dsc_t s_pal_row_dsc;
static char s_pal_row_for[24];            // the pal it was baked for
static void pal_display_name(const char *dir, char *out, size_t n)
{
    for (int i = 0; i < PALS_N; i++) if (!strcmp(PAL_DIR[i], dir)) { strlcpy(out, PAL_NAME[i], n); return; }
    face_title(dir, out, n);   // the card's own pals are named after their folder
}
static void pal_row_face(bool picture)   // the picture, or a plain disc with the initial when there's none
{
    if (picture) { lv_obj_remove_flag(s_pal_row_img, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s_pal_row_face, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_add_flag(s_pal_row_img, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(s_pal_row_face, LV_OBJ_FLAG_HIDDEN); }
}
static void pal_row_words(void)
{
    char nm[24];
    pal_display_name(sprites_face(), nm, sizeof(nm));
    if (strcmp(lv_label_get_text(s_pal_row_name), nm)) lv_label_set_text(s_pal_row_name, nm);
    char ini[2] = { nm[0], 0 };
    if (strcmp(lv_label_get_text(s_pal_row_initial), ini)) lv_label_set_text(s_pal_row_initial, ini);
}
static void pal_row_again(void)   // the card made anew: its words, and the picture kept from last time (21 KB: made from the card in ~1 s)
{
    pal_row_words();
    if (!s_pal_row_px || strcmp(s_pal_row_for, sprites_face())) return;
    lv_image_set_src(s_pal_row_img, &s_pal_row_dsc);
    pal_row_face(true);
}
static void pal_row_bake(void)
{
    if (!s_pal_row_img) return;
    pal_row_words();
    if (s_pal_row_px && !strcmp(s_pal_row_for, sprites_face())) return;   // already baked
    if (!sprites_active()) { pal_row_face(s_pal_row_px != NULL); return; }
    int w, h;
    uint8_t *still = sprites_load_still(sprites_face(), &w, &h);
    if (!still) {
        ESP_LOGW("nav", "Settings: no picture for %s", sprites_face());
        pal_row_face(false);
        return;
    }
    const int T = PAL_ROW_PIC;
    uint8_t *buf = heap_caps_malloc(T * T * 3, MALLOC_CAP_SPIRAM);
    uint8_t *scratch = heap_caps_malloc((size_t)w * h, MALLOC_CAP_SPIRAM);   // the flood fill's marks, freed below
    // the head and face, found by one rule for every pal (pal_head_bake, pals_logic.c), in a filled round tile
    bool ok = buf && scratch && pal_head_bake((const uint16_t *)still, w, h, scratch, T, buf);
    heap_caps_free(scratch);
    if (!ok) {
        ESP_LOGW("nav", "Settings: no picture made for %s (%s)", sprites_face(), buf && scratch ? "no ink" : "no PSRAM");
        heap_caps_free(buf);
        heap_caps_free(still);
        pal_row_face(s_pal_row_px != NULL);
        return;
    }
    heap_caps_free(still);
    lv_image_set_src(s_pal_row_img, NULL);
    if (s_pal_row_px) lv_image_cache_drop(&s_pal_row_dsc);   // the same descriptor gets the new picture
    heap_caps_free(s_pal_row_px);   // the old pal's picture
    s_pal_row_px = buf;
    s_pal_row_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = T, .h = T, .stride = T * 2 },
        .data_size = (uint32_t)T * T * 3, .data = s_pal_row_px,
    };
    lv_image_set_src(s_pal_row_img, &s_pal_row_dsc);
    strlcpy(s_pal_row_for, sprites_face(), sizeof(s_pal_row_for));
    pal_row_face(true);
}
static void pal_row_bake_cb(lv_timer_t *t) { (void)t; pal_row_bake(); }
static int s_pal_i;
// Pal pictures, pre-scaled once into PSRAM at the exact sizes they're shown
// (big in the middle, small and dimmed at the sides): sliding them is then a
// plain copy per frame, no live resampling or recolouring.
// Tap-to-pick (13 Dec: the kids press the pal, not Choose): the middle pal is the
// button, 300 px; neighbours peek in from the edges, dimmed to ~45%
#define PAL_SMALL 150
#define PAL_PAGE  230   // drag distance for one page turn (Cover Flow)
#define PAL_SIDE  235   // a neighbour's centre, px from the middle: half of it past the glass
#define PAL_DOTS_Y 408
#define PAL_HINT_Y 430
#define PAL_PICK_MS 300 // the bounce (260 ms) and tick (240 ms) are seen, then home (520 till 27 Dec: 220 ms of nothing before the face)
// Cover Flow: each pal pre-made at PAL_STEPS sizes, small and dim (0) to
// full size (PAL_STEPS - 1); a drag picks the nearest size each frame, so the
// incoming pal grows with no live resizing (~0.5 MB of PSRAM per pal)
#define PAL_STEPS 4   // 150, 190, 230, 270 px (PAL_BIG 270 since 19 Dec): ~430 KB per pal, three pals kept (the question buffer is no longer held, 13 Dec)
// Only the two ends are made (27 Dec: with 833 KB of PSRAM free the picker's four sizes, ~370 KB a pal for three
// pals, ran out after the first: "no room for a 270 px preview, largest block 9 KB", with the owner waiting). The steps
// between use the nearest end, scaled, during a drag only: ~190 KB a pal.
// The old four sizes come back only for the screen pass's comparison (27 Dec): "palsizes 4" asks for them from the
// picker's next open, "palsizes 2" goes back at once. RAM only, never saved: 2 at every boot.
static volatile int s_pal_sizes_ask = 2, s_pal_sizes = 2;   // asked for; what the open picker makes
#define PAL_SIZES_MIN_FREE_KB 700   // four sizes for three faces (~1.1 MB with the read) only with this much PSRAM free
#define PAL_KEEP_STEP(k) (s_pal_sizes == PAL_STEPS || (k) == 0 || (k) == PAL_STEPS - 1)
static uint16_t *s_pal_px[PALS_MAX][PAL_STEPS];
static EXT_RAM_BSS_ATTR lv_image_dsc_t s_pal_dsc[PALS_MAX][PAL_STEPS];
static int s_slot_step[3] = { -1, -1, -1 };   // size step shown in each slot
static bool s_pal_tried[PALS_MAX];
#define PAL_RA_WAIT_MS 400   // a 270 px preview short of room waits this long for the face's read-ahead to go
#define PAL_SHORT_US (10 * 1000000LL)   // a pal whose picture found no room: not asked for again this soon (27 Dec)
static int64_t s_pal_short_until[PALS_MAX];
// Every pal's small picture, made once in the background after boot and kept (13 Dec: the
// pal itself always, never a grey circle with its name): until a slot's real size is ready it
// shows this one scaled up. PAL_THUMB^2 * 2 bytes each: 12.5 KB, ~100 KB for 8 pals.
#define PAL_THUMB 80
static uint16_t *s_thumb[PALS_MAX];
static EXT_RAM_BSS_ATTR lv_image_dsc_t s_thumb_dsc[PALS_MAX];
static EXT_RAM_BSS_ATTR char s_thumb_dir[PALS_MAX][24];
static bool s_thumb_queued[PALS_MAX];
static bool s_slot_real[3];        // the slot shows its pal's own picture at the size asked
static int s_slot_scale[3] = { 256, 256, 256 };   // the slot image's resting scale (a stand-in is scaled up)
static lv_obj_t *s_pal_none_name[3];
static lv_obj_t *s_pal_title, *s_pal_img[3], *s_pal_none[3], *s_pal_dot[PALS_MAX], *s_pal_hint, *s_pal_check, *s_pal_row;
static bool s_pal_picking;   // the pick's bounce is playing: touches wait
static lv_obj_t *s_pal_live, *s_pal_live_img;
static lv_timer_t *s_pal_live_timer;
static bool s_pal_live_on;
// The pictures' row: a band PAL_ROW_H tall around them (27 Dec), room for the pick's bounce (286 px) and the tick
#define PAL_ROW_H 300
#define PAL_ROW_Y (PAL_Y - PAL_ROW_H / 2)
static void at_row(lv_obj_t *o, int cx, int cy)   // a child of s_pal_row, placed by its centre on the screen
{
    lv_obj_align(o, LV_ALIGN_CENTER, cx - 233, cy - PAL_Y);
}

// The square of the source picture to show: the pal's own body (its non-black
// pixels), centred, with a little room, so every pal fills the preview the same
// whatever padding its frames have (the busts looked too big, 9 Dec).
static void still_crop(const uint16_t *src, int w, int h, int *cx0, int *cy0, int *side)
{
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; y += 2)
        for (int x = 0; x < w; x += 2) {
            uint16_t c = src[y * w + x];
            if ((c >> 11) > 3 || ((c >> 5) & 63) > 7 || (c & 31) > 3) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
        }
    if (x1 < 0) { *cx0 = 0; *cy0 = 0; *side = w; return; }
    int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
    int sd = (bw > bh ? bw : bh) * 108 / 100;
    *side = sd;
    *cx0 = (x0 + x1) / 2 - sd / 2;
    *cy0 = (y0 + y1) / 2 - sd / 2;
}
static uint16_t *scale_still_ex(const uint16_t *src, int w, int h, int n, int dim256, bool crop)
{
    uint16_t *dst = heap_caps_malloc((size_t)n * n * 2, MALLOC_CAP_SPIRAM);
    if (!dst) {
        use_log("pals: no room for a %d px preview (PSRAM largest block %u KB)", n,
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return NULL;
    }
    int ox = 0, oy = 0, side = w;
    if (crop) still_crop(src, w, h, &ox, &oy, &side);
    float k = (float)side / n;
    int box = (int)k < 1 ? 1 : (int)k;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int sx = ox + (int)(x * k), sy = oy + (int)(y * k);
            uint32_t r = 0, g = 0, b = 0, cnt = 0;
            for (int dy = 0; dy < box; dy += box > 2 ? box / 2 : 1)
                for (int dx = 0; dx < box; dx += box > 2 ? box / 2 : 1) {
                    int px = sx + dx, py = sy + dy;
                    uint16_t c = (px >= 0 && py >= 0 && px < w && py < h) ? src[py * w + px] : 0;   // outside the frame: black
                    r += c >> 11; g += (c >> 5) & 63; b += c & 31; cnt++;
                }
            r = r * dim256 / cnt / 256; g = g * dim256 / cnt / 256; b = b * dim256 / cnt / 256;
            dst[y * n + x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    return dst;
}

// The pal's ready-cropped PAL_BIG square: preview.bin on the card, or made
// once from the first idle frame and saved there for next time. An older,
// bigger preview.bin is shrunk to PAL_BIG and saved again (a smaller read).
static uint16_t *pal_preview(const char *dir, int *side)
{
    int64_t t0 = esp_timer_get_time();
    uint16_t *pv = sprites_load_preview(dir, side);
    if (pv && *side < PAL_BIG) {   // an older, smaller one (240): made again from the pal's frames, not blown up
        heap_caps_free(pv);
        pv = NULL;
    }
    if (pv && *side != PAL_BIG) {
        uint16_t *small = scale_still_ex(pv, *side, *side, PAL_BIG, 256, false);
        heap_caps_free(pv);
        pv = small;
        if (pv) {
            *side = PAL_BIG;
            ESP_LOGI("nav", "pals: %s/preview.bin made %d px (%s)", dir, PAL_BIG,
                     sprites_save_preview(dir, pv, PAL_BIG) ? "saved" : "couldn't save");
        }
    }
    if (pv) {
        ESP_LOGI("nav", "pals: %s preview read in %d ms", dir, (int)((esp_timer_get_time() - t0) / 1000));
        return pv;
    }
    int w, h;
    uint8_t *full = sprites_load_still(dir, &w, &h);
    if (!full) return NULL;
    pv = scale_still_ex((const uint16_t *)full, w, h, PAL_BIG, 256, true);
    heap_caps_free(full);
    if (!pv) return NULL;
    *side = PAL_BIG;
    bool saved = sprites_save_preview(dir, pv, PAL_BIG);
    ESP_LOGI("nav", "pals: made %s/preview.bin in %d ms (%s)", dir, (int)((esp_timer_get_time() - t0) / 1000),
             saved ? "saved" : "couldn't save");
    return pv;
}

// Pictures are made off the screen's thread (10 Dec: the switcher
// was janky): a small task reads the card and makes the sizes, then hands
// them over. A swipe never waits on the card; a pal not ready yet shows its
// name in a soft circle. Kept: the pal in the middle and its neighbours, and
// the next ones out when PSRAM allows.
typedef struct { int i; bool thumb; char dir[24]; } pal_job_t;
static QueueHandle_t s_pal_q;
static bool s_pal_queued[PALS_MAX];
static void pal_slots_refresh(void);
// The middle face's 270 px preview block (27 Dec, device: the call's buffers freed, PSRAM largest 488 KB, then 2 ms
// later "no room for a 270 px preview (largest 64 KB)", 210 and 150 failing too): taken FIRST as the sheet opens,
// before anything is asked of the card, and kept for the sheet's lifetime. The middle face's preview.bin is read
// straight into it (no second 146 KB copy); it goes back to the block, never to the heap, when that face's
// pictures go, and to the heap as the sheet closes (after a job still filling it). Display lock for all of it.
static uint16_t *s_pal_res;        // PAL_BIG x PAL_BIG RGB565, or NULL
static int s_pal_res_owner = -1;   // the face whose biggest picture it is (-1: free)
static bool s_pal_res_busy;        // the picture task is filling it
static bool s_pal_res_drop;        // the sheet closed while it filled: the task gives it back
static void pal_res_take(void)
{
    s_pal_res_drop = false;   // opened again while the last sheet's job still filled it: kept
    if (s_pal_res) return;
    s_pal_res = heap_caps_malloc((size_t)PAL_BIG * PAL_BIG * 2, MALLOC_CAP_SPIRAM);
    s_pal_res_owner = -1;
    if (!s_pal_res) use_log("pals: no room for the preview block (PSRAM largest %u KB)",
                            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static void pal_res_give(void)   // the sheet closed
{
    if (s_pal_res_busy) { s_pal_res_drop = true; return; }
    heap_caps_free(s_pal_res);
    s_pal_res = NULL;
    s_pal_res_owner = -1;
}
static void pal_px_free(uint16_t *px)   // a face's picture: the kept block goes back to the block
{
    if (px && px == s_pal_res) { s_pal_res_owner = -1; return; }
    heap_caps_free(px);
}
static void pal_free(int i)
{
    s_pal_tried[i] = false;
    for (int k = 0; k < PAL_STEPS; k++)
        if (s_pal_px[i][k]) { lv_image_cache_drop(s_pal_px[i][k]); pal_px_free(s_pal_px[i][k]); s_pal_px[i][k] = NULL; }
}
static bool s_pals_open;   // the picker is on screen: its pictures are wanted
static int pal_dist(int i)
{
    int d = (i - s_pal_i + PALS_N) % PALS_N;
    return d <= PALS_N / 2 ? d : PALS_N - d;
}
static bool pal_wanted(int i)
{
    int d = pal_dist(i);
    // the middle one and its neighbours only, and only while the picker is open: two
    // more (~550 KB) plus everything kept after leaving ran PSRAM out, and LVGL halts
    // on a failed allocation, holding the screen (the 6:27 and 6:37 freezes, 11 Dec)
    return s_pals_open && d <= 1;
}
// The small pictures a talk gave come back into one piece from PSRAM's top (31 Dec): one by one, 12.5 KB each beside a preview's 143, they
// landed in whatever was free just then, and one kept 191 and 138 KB apart from there on. Given again, the piece goes whole. Display lock
#define THUMB_BYTES (PAL_THUMB * PAL_THUMB * 2)
static uint16_t *s_thumb_row;
static int s_row_n, s_row_used;
static bool thumb_in_row(int i) { return s_thumb_row && s_thumb[i] >= s_thumb_row && s_thumb[i] < s_thumb_row + s_row_n * (THUMB_BYTES / 2); }
static void thumb_row_empty(void)   // nothing in it any more: back to the heap
{
    for (int i = 0; i < PALS_MAX; i++) if (thumb_in_row(i)) return;
    heap_caps_free(s_thumb_row);
    s_thumb_row = NULL;
}
static void thumb_drop(int i)
{
    if (!s_thumb[i]) return;
    lv_image_cache_drop(&s_thumb_dsc[i]);
    const bool row = thumb_in_row(i);
    if (!row) heap_caps_free(s_thumb[i]);
    s_thumb[i] = NULL;
    if (row) thumb_row_empty();
}
static uint16_t *thumb_place(uint16_t *t)   // a new one: its place in the piece, or its own block as it is
{
    if (!s_thumb_row || s_row_used >= s_row_n) return t;
    uint16_t *at = s_thumb_row + s_row_used++ * (THUMB_BYTES / 2);
    memcpy(at, t, THUMB_BYTES);
    heap_caps_free(t);
    return at;
}
static void pal_prep_task(void *arg)
{
    pal_job_t job;
    for (;;) {
        if (xQueueReceive(s_pal_q, &job, portMAX_DELAY) != pdTRUE) continue;
        if (!job.thumb && !pal_wanted(job.i)) {   // asked for by a sheet since closed or swiped past: nothing read or
            bsp_display_lock(-1);                 // made (27 Dec: such a job's 146-434 KB could meet the next open)
            s_pal_queued[job.i] = false;
            bsp_display_unlock();
            continue;
        }
        int64_t t0 = esp_timer_get_time();
        int side = 0;
        if (job.thumb) {
            uint16_t *pv = pal_preview(job.dir, &side);
            uint16_t *t = pv ? scale_still_ex(pv, side, side, PAL_THUMB, 256, false) : NULL;
            heap_caps_free(pv);
            bsp_display_lock(-1);
            s_thumb_queued[job.i] = false;
            bool keep = t && job.i < PALS_N && !strcmp(PAL_DIR[job.i], job.dir);
            if (keep) {
                t = thumb_place(t);   // (before the old one goes: the piece stays)
                thumb_drop(job.i);
                s_thumb[job.i] = t;
                strlcpy(s_thumb_dir[job.i], job.dir, sizeof(s_thumb_dir[0]));
                s_thumb_dsc[job.i] = (lv_image_dsc_t){
                    .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = PAL_THUMB, .h = PAL_THUMB, .stride = PAL_THUMB * 2 },
                    .data_size = PAL_THUMB * PAL_THUMB * 2, .data = (const uint8_t *)t,
                };
                if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();
            } else heap_caps_free(t);
            bsp_display_unlock();
            ESP_LOGI("nav", "pals: %s small picture %s in %d ms (PSRAM free %u KB)", job.dir, keep ? "ready" : "failed",
                     (int)((esp_timer_get_time() - t0) / 1000), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
            continue;
        }
        uint16_t *full = NULL;
        uint16_t *px[PAL_STEPS] = { 0 };
        // the middle face: its preview.bin straight into the sheet's kept block (pal_res_take), which is
        // then both its biggest picture and the source of its smaller ones (27 Dec)
        bsp_display_lock(-1);
        bool res = pals_res_claim(s_pal_res != NULL, s_pal_res_owner, s_pal_res_busy, pal_dist(job.i));
        if (res) s_pal_res_busy = true;
        bsp_display_unlock();
        if (res) {
            res = sprites_load_preview_into(job.dir, s_pal_res, (size_t)PAL_BIG * PAL_BIG * 2, &side) && side == PAL_BIG;
            bsp_display_lock(-1);
            if (res && !s_pal_res_drop) { full = px[PAL_STEPS - 1] = s_pal_res; s_pal_res_owner = job.i; }   // (busy till the
            else { res = false; s_pal_res_busy = false; if (s_pal_res_drop) { s_pal_res_drop = false; pal_res_give(); } }   // end)
            bsp_display_unlock();
            if (res) ESP_LOGI("nav", "pals: %s preview read into the kept block", job.dir);
        }
        // the face's read-ahead goes while the picker is open (sprites_lend_stills), at the player's next pass: a 270 px
        // preview short of room waits for it, PAL_RA_WAIT_MS at most (27 Dec: the face holding a frame kept its blocks)
        for (int t = 0; !res && pal_wanted(job.i) && sprites_ra_kept() && t < PAL_RA_WAIT_MS / 20 &&
                        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < (size_t)PAL_BIG * PAL_BIG * 2; t++) {
            sprites_poke();
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (!res) full = pal_preview(job.dir, &side);
        // The biggest size first, shown at once (16 Dec: pals blurry when the
        // picker opens, then sharp): until a pal's set was made, every slot showed its 80 px small
        // picture scaled up to 300. The 300 px one, scaled down, is sharp in every slot meanwhile.
        if (full && !res) px[PAL_STEPS - 1] = scale_still_ex(full, side, side, PAL_BIG, 256, false);
        // no room for the 270 (27 Dec: "no room for a 270 px preview" x6, PSRAM largest 132 KB, each pass asking
        // again): a smaller one, shown scaled up (s_slot_scale); none fits: this pal waits PAL_SHORT_US (its small
        // picture stands in), not asked for again at every refresh
        int big_n = PAL_BIG;
        for (int k = 0; full && !px[PAL_STEPS - 1] && k < 2; k++) {
            big_n = k ? PAL_SMALL : (PAL_BIG + PAL_SMALL) / 2;
            px[PAL_STEPS - 1] = scale_still_ex(full, side, side, big_n, 256, false);
        }
        if (!px[PAL_STEPS - 1]) big_n = PAL_BIG;
        bsp_display_lock(-1);
        bool early = px[PAL_STEPS - 1] && job.i < PALS_N && !strcmp(PAL_DIR[job.i], job.dir) && pal_wanted(job.i);
        if (early) {
            pal_free(job.i);
            s_pal_px[job.i][PAL_STEPS - 1] = px[PAL_STEPS - 1];
            s_pal_dsc[job.i][PAL_STEPS - 1] = (lv_image_dsc_t){
                .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = big_n, .h = big_n, .stride = big_n * 2 },
                .data_size = (uint32_t)big_n * big_n * 2, .data = (const uint8_t *)px[PAL_STEPS - 1],
            };
            s_pal_tried[job.i] = s_pal_px[job.i][PAL_STEPS - 1] != NULL;   // a picture came of it
            px[PAL_STEPS - 1] = NULL;   // the slot owns it now (pal_free gives it back)
            if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();
        }
        bsp_display_unlock();
        for (int k = 0; full && k < PAL_STEPS - 1; k++) {
            if (!PAL_KEEP_STEP(k)) continue;
            int n = PAL_SMALL + (PAL_BIG - PAL_SMALL) * k / (PAL_STEPS - 1);
            px[k] = scale_still_ex(full, side, side, n, 115 + 141 * k / (PAL_STEPS - 1), false);   // sides at ~45%
        }
        if (full && !res) heap_caps_free(full);   // never the kept block (27 Dec panic: once the slot took it, px was NULL
                                                  // and the block was freed here, then again as the sheet closed)
        bsp_display_lock(-1);
        bool keep = job.i < PALS_N && !strcmp(PAL_DIR[job.i], job.dir) && pal_wanted(job.i);
        s_pal_queued[job.i] = false;
        if (keep) {
            if (!early) pal_free(job.i);
            for (int k = 0; k < PAL_STEPS; k++) {
                if (early && k == PAL_STEPS - 1) continue;   // already in (or freed meanwhile with the rest)
                int n = k == PAL_STEPS - 1 ? big_n : PAL_SMALL + (PAL_BIG - PAL_SMALL) * k / (PAL_STEPS - 1);
                s_pal_px[job.i][k] = px[k];
                if (px[k])
                    s_pal_dsc[job.i][k] = (lv_image_dsc_t){
                        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = n, .h = n, .stride = n * 2 },
                        .data_size = (uint32_t)n * n * 2, .data = (const uint8_t *)px[k],
                    };
            }
            // tried only when a picture came of it: a failed one (PSRAM short) is asked for again the
            // next time the picker moves, instead of a name in a circle for good (sheet #35, 12 Dec)
            bool any = false;
            for (int k = 0; k < PAL_STEPS; k++) any |= s_pal_px[job.i][k] != NULL;
            s_pal_tried[job.i] = any;
            if (!full || !s_pal_px[job.i][PAL_STEPS - 1]) s_pal_short_until[job.i] = esp_timer_get_time() + PAL_SHORT_US;
            if (!full || !s_pal_px[job.i][PAL_STEPS - 1])
                ESP_LOGW("nav", "pals: no picture for %s (PSRAM free %u KB, largest %u KB)", job.dir,
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                         (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            if (s_pals && lv_obj_is_visible(s_pals)) pal_slots_refresh();
        } else {
            for (int k = 0; k < PAL_STEPS; k++) if (px[k]) pal_px_free(px[k]);
        }
        if (res) {   // the smaller ones were made from the kept block: the sheet may give it back now
            s_pal_res_busy = false;
            if (s_pal_res_drop) { s_pal_res_drop = false; pal_res_give(); }
        }
        bsp_display_unlock();
        ESP_LOGI("nav", "pals: %s ready in %d ms%s", job.dir, (int)((esp_timer_get_time() - t0) / 1000), keep ? "" : " (not needed now)");
    }
}
static void pal_q_make(void)
{
    if (s_pal_q) return;
    s_pal_q = xQueueCreate(2 * PALS_MAX, sizeof(pal_job_t));   // room for every small picture and the big ones
    // its stack in PSRAM: internal RAM is tight; it only touches the card and PSRAM
    xTaskCreatePinnedToCoreWithCaps(pal_prep_task, "palprep", 6144, NULL, 2, NULL, 1, MALLOC_CAP_SPIRAM);
}
static bool thumb_ok(int i) { return i >= 0 && i < PALS_N && s_thumb[i] && !strcmp(s_thumb_dir[i], PAL_DIR[i]); }
static void pal_thumb_ask(int i)
{
    pal_q_make();
    if (thumb_ok(i) || s_thumb_queued[i]) return;
    pal_job_t job = { .i = i, .thumb = true };
    strlcpy(job.dir, PAL_DIR[i], sizeof(job.dir));
    if (xQueueSend(s_pal_q, &job, 0) == pdTRUE) s_thumb_queued[i] = true;
}
// every pal's small picture, those still missing (after boot, and on each open: a new pal on the card)
static lv_timer_t *s_thumbs_back;   // a talk's are still to come back
static void thumb_row_make(void)
{
    int n = 0;
    for (int i = 0; i < PALS_N; i++) n += !thumb_ok(i) && !s_thumb_queued[i];
    if (s_thumb_row || n < 2 || heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < (size_t)n * THUMB_BYTES + PSRAM_ROOM_SPARE) return;   // (each its own, as before)
    s_thumb_row = psram_top_alloc((size_t)n * THUMB_BYTES);
    s_row_n = s_thumb_row ? n : 0;
    s_row_used = 0;
}
static void pal_thumbs_request(void)
{
    if (s_thumbs_back) thumb_row_make();
    for (int i = 0; i < PALS_N; i++) pal_thumb_ask(i);
}
// A talk short of room gets them (31 Dec: ~100 KB; one without the Mac went from 827 to 66 KB free on 30 Dec): all but the three Faces opens
// on, the face in use and its neighbours. Back only after it, one at a time while nothing moves; opening Faces asks for them at once
#define TALK_GIVE_UNDER (1152 * 1024)   // that talk's 761 KB, its first words' buffer now 122 KB bigger, and 256 KB left
#define THUMB_BACK_MS   300
#define THUMB_BACK_ROOM (256 * 1024)    // PSRAM's largest piece: a preview's 143 KB for a moment, never a failed ask
static int s_thumbs_next;
static bool s_row_tried;
static void thumbs_back_cb(lv_timer_t *t)
{
    if (live_busy() || talk_busy() || !nav_still() || live_keep_held()) return;   // (the call's kept buffers are PSRAM's top till they go)
    while (s_thumbs_next < PALS_N && (thumb_ok(s_thumbs_next) || s_thumb_queued[s_thumbs_next])) s_thumbs_next++;
    if (s_thumbs_next >= PALS_N) { s_thumbs_back = NULL; lv_timer_delete(t); return; }
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < THUMB_BACK_ROOM) return;
    if (!s_row_tried) thumb_row_make();
    s_row_tried = true;
    pal_thumb_ask(s_thumbs_next++);      // (each once: one the card hasn't is let be)
}
static void thumbs_back_later(void)
{
    s_thumbs_next = 0;
    s_row_tried = false;
    if (!s_thumbs_back) s_thumbs_back = lv_timer_create(thumbs_back_cb, THUMB_BACK_MS, NULL);
}
void nav_talk_give(void)   // display lock held; a talk is on (watch_warm_free)
{
    const size_t had = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (s_pals_open || had >= TALK_GIVE_UNDER) return;
    int at = 0, n = 0;
    for (int i = 0; i < PALS_N; i++) if (!strcmp(sprites_face(), PAL_DIR[i])) at = i;   // (as pals_up)
    for (int i = 0; i < PALS_MAX; i++) {
        if (!s_thumb[i] || (!thumb_in_row(i) && i < PALS_N && (i == at || i == (at + 1) % PALS_N || i == (at + PALS_N - 1) % PALS_N))) continue;
        thumb_drop(i);                   // (the piece goes whole: with another face since, one of the three may be in it)
        n++;
    }
    thumb_row_empty();                   // (made, and nothing in it yet)
    if (!n) return;
    thumbs_back_later();
    use_log("talk: %d of Faces' small pictures given, %u KB; PSRAM free %u KB before", n, (unsigned)(n * PAL_THUMB * PAL_THUMB * 2 / 1024), (unsigned)(had / 1024));
}
static void pal_thumbs_boot(lv_timer_t *t)
{
    (void)t;
    pals_scan();
    if (live_busy()) thumbs_back_later();   // a talk already: after it
    else pal_thumbs_request();
}
static void pal_request(int i)
{
    if (i < 0 || i >= PALS_N || s_pal_tried[i] || s_pal_queued[i]) return;
    if (esp_timer_get_time() < s_pal_short_until[i]) return;   // no room a moment ago: its small picture meanwhile
    pal_q_make();
    pal_job_t job = { .i = i };
    strlcpy(job.dir, PAL_DIR[i], sizeof(job.dir));
    if (xQueueSend(s_pal_q, &job, 0) == pdTRUE) s_pal_queued[i] = true;
}
// keep what's near the middle, ask for what's missing (nearest first)
static void pal_window(void)
{
    for (int i = 0; i < PALS_N; i++) if (!pal_wanted(i) && s_pal_px[i][0]) pal_free(i);
    for (int d = 0; d <= 2; d++)
        for (int sgn = 1; sgn >= -1; sgn -= 2) {
            int i = (s_pal_i + sgn * d + PALS_N) % PALS_N;
            if (pal_wanted(i)) pal_request(i);
            if (d == 0) break;
        }
}

// big = 1: the middle picture; 0: a dimmed neighbour. NULL until the
// background task has made it (asked for here).
static const lv_image_dsc_t *pal_still_sized(int i, int big)
{
    if (!s_pal_tried[i]) {
        pal_request(i);
        return NULL;
    }
    if (big && !s_pal_px[i][big])   // the biggest didn't fit: the largest one that did
        for (int k = PAL_STEPS - 2; k >= 0; k--)
            if (s_pal_px[i][k]) return &s_pal_dsc[i][k];
    return s_pal_px[i][big] ? &s_pal_dsc[i][big] : NULL;
}
static const lv_image_dsc_t *pal_step_dsc(int i, int step)
{
    if (!s_pal_tried[i]) { pal_request(i); return NULL; }
    return s_pal_px[i][step] ? &s_pal_dsc[i][step] : NULL;
}
static const lv_image_dsc_t *pal_still(int i) { return pal_still_sized(i, PAL_STEPS - 1); }

// page dots: the current one a long pill, centred for any count
#define PAL_DOT 9
#define PAL_DOT_LONG 24
#define PAL_DOT_GAP 7
#define PAL_TICK_GREY 0x636366
#define PAL_HINT_GREY 0x8E8E93
#define PAL_PICK_GREEN 0x30D158
static void pal_dots(void)
{
    int gap = PALS_N > 16 ? 3 : PAL_DOT_GAP;   // up to 24 dots still fit across the glass
    int total = (PALS_N - 1) * (PAL_DOT + gap) + PAL_DOT_LONG, x = 233 - total / 2;
    for (int i = 0; i < PALS_MAX; i++) {
        if (i >= PALS_N) { lv_obj_add_flag(s_pal_dot[i], LV_OBJ_FLAG_HIDDEN); continue; }
        int w = i == s_pal_i ? PAL_DOT_LONG : PAL_DOT;
        lv_obj_set_size(s_pal_dot[i], w, PAL_DOT);
        lv_obj_set_pos(s_pal_dot[i], x, PAL_DOTS_Y - PAL_DOT / 2);
        lv_obj_set_style_bg_color(s_pal_dot[i], lv_color_hex(i == s_pal_i ? A_INK : 0x4A4642), 0);
        lv_obj_remove_flag(s_pal_dot[i], LV_OBJ_FLAG_HIDDEN);
        x += w + gap;
    }
}
// Put pal i in slot k at size step: its own picture at that size; else another of its sizes or its
// small picture, scaled to the size (a moment, until the right one is made); the name in a circle
// only if the card has no picture of it at all.
static void slot_set(int k, int i, int step)
{
    int n = PAL_SMALL + (PAL_BIG - PAL_SMALL) * step / (PAL_STEPS - 1);
    const lv_image_dsc_t *d = s_pal_px[i][step] ? &s_pal_dsc[i][step] : NULL;
    s_slot_real[k] = d != NULL;
    for (int dist = 1; !d && dist < PAL_STEPS; dist++)   // the nearest size that's made: the ends (PAL_KEEP_STEP), scaled
        for (int sgn = 1; sgn >= -1 && !d; sgn -= 2) {
            int j = step + sgn * dist;
            if (j >= 0 && j < PAL_STEPS && s_pal_px[i][j]) d = &s_pal_dsc[i][j];
        }
    if (!d && thumb_ok(i)) d = &s_thumb_dsc[i];
    s_slot_step[k] = step;
    if (!d) {
        lv_obj_add_flag(s_pal_img[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_pal_none[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(s_pal_none[k], n * 8 / 10, n * 8 / 10);
        lv_label_set_text(s_pal_none_name[k], PAL_NAME[i]);
        at_row(s_pal_none[k], 233, PAL_Y);
        return;
    }
    s_slot_scale[k] = (int)(n * 256 / (int)d->header.w);
    lv_image_set_src(s_pal_img[k], d);   // its own size: drawn 1:1; a stand-in scaled
    lv_obj_set_size(s_pal_img[k], d->header.w, d->header.h);
    lv_image_set_scale(s_pal_img[k], (uint32_t)s_slot_scale[k]);
    at_row(s_pal_img[k], 233, PAL_Y);
    lv_obj_set_style_translate_x(s_pal_img[k], lv_obj_get_style_translate_x(s_pal_none[k], 0), 0);
    lv_obj_remove_flag(s_pal_img[k], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_pal_none[k], LV_OBJ_FLAG_HIDDEN);
}
static void pal_layout(int32_t dx);
static void pals_show(void)
{
    // slot 0: left neighbour, 1: centre, 2: right neighbour; pal_layout() spreads them out
    pal_live_stop();
    pal_still_sized(s_pal_i, 0);   // the middle pal's pictures are made first (16 Dec)
    for (int k = 0; k < 3; k++) {
        int i = (s_pal_i + k - 1 + PALS_N) % PALS_N;
        pal_still_sized(i, 0);   // asks for the real sizes if they aren't made yet
        slot_set(k, i, k == 1 ? PAL_STEPS - 1 : 0);
    }
    lv_label_set_text(s_pal_title, PAL_NAME[s_pal_i]);
    pal_dots();
    bool here = sprites_pal_present(PAL_DIR[s_pal_i]);   // not the picture: it may still be on its way
    bool current = strcmp(sprites_pal(), PAL_DIR[s_pal_i]) == 0;
    ESP_LOGI("nav", "pals: %s here %d (still %d, on card %d), current %d", PAL_DIR[s_pal_i], here, pal_still(s_pal_i) != 0,
             sprites_pal_present(PAL_DIR[s_pal_i]), current);
    // the current pal: a grey tick and "Current pal"; another: "Tap to pick"
    lv_obj_set_style_bg_color(s_pal_check, lv_color_hex(PAL_TICK_GREY), 0);
    if (current) lv_obj_remove_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_transform_scale(s_pal_check, 256, 0);
    lv_label_set_text(s_pal_hint, current ? "Current character" : here ? "Tap to pick" : "Not on card");
    lv_obj_set_style_text_color(s_pal_hint, lv_color_hex(PAL_HINT_GREY), 0);
    pal_layout(0);
    pal_window();
    pal_live_arm();   // the middle pal moves a moment later
}

// ---- the middle pal moves (17 Dec). The sharp still shows
// first; PAL_LIVE_MS later the sprite player plays this pal's idle row into s_pal_live with home's own
// two frame buffers (home is covered: no new PSRAM). A touch, a pick or closing puts the still back.
#define PAL_LIVE_MS 150
// ---- the faces as cards, from a hold on home (home_picker.c, 29 Dec): a panel like the others, but home shrinks into it
// where it is, no slide, and grows out of it the same way
#define PICK_ROOM (640 * 1024)   // one full picture and a card beside it, in one piece
static bool picker_open(void)
{
    if (s_panel) return false;
    app_make(&s_pick);
    if (!home_picker_open()) return false;
    if (live_keep_free()) use_log("picker: the call's kept buffers back");
    size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), all = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (big < PICK_ROOM) {   // Alerts' kept picture: it only saves its next pull ~100 ms
        watch_warm_free();
        use_log("picker: Alerts' kept picture back, %u KB", (unsigned)((heap_caps_get_free_size(MALLOC_CAP_SPIRAM) - all) / 1024));
    }
    watch_backdrop_lift();
    panel_drop(pl_go(&s_pl, s_pick), "under two apps");
    home_mic_hide_now();
    use_log("panel: %s open", panel_name(s_pick));
    sprites_hold(HOLD_PANEL, true);   // home holds the frame that shrinks
    lv_obj_move_foreground(s_pick);
    lv_obj_set_style_translate_y(s_pick, 0, 0);
    lv_obj_remove_flag(s_pick, LV_OBJ_FLAG_HIDDEN);
    return true;
}
void nav_picker_landed(void) { if (s_pick && s_panel == s_pick) panel_opened(&(lv_anim_t){ .var = s_pick }); }
void nav_picker_home(bool chosen)
{
    if (!s_pick || s_panel != s_pick) return;
    if (!chosen && s_hold_opened && esp_timer_get_time() - s_hold_opened < 2000000) press_force_was("slip");   // opened and left at once: not meant, probably
    s_hold_opened = 0;
    panel_close_now();
    if (chosen) lv_timer_set_repeat_count(lv_timer_create(pal_row_bake_cb, PAL_ROW_BAKE_MS, NULL), 1);   // Settings' row, as after Faces
}
static void pal_live_first(const lv_image_dsc_t *d)   // the display lock is held (sprite task)
{
    int ox, oy, side;
    still_crop((const uint16_t *)d->data, d->header.w, d->header.h, &ox, &oy, &side);
    if (side < 1) side = d->header.w;
    int k = PAL_BIG * 256 / side;
    lv_obj_set_size(s_pal_live_img, d->header.w, d->header.h);
    lv_image_set_pivot(s_pal_live_img, 0, 0);
    lv_image_set_scale(s_pal_live_img, (uint32_t)k);
    lv_obj_set_pos(s_pal_live_img, -ox * k / 256, -oy * k / 256);
    lv_obj_remove_flag(s_pal_live, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_pal_img[1], LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_pal_check);
}
static void pal_live_stop(void)
{
    if (s_pal_live_timer) { lv_timer_delete(s_pal_live_timer); s_pal_live_timer = NULL; }
    if (!s_pal_live_on) return;
    s_pal_live_on = false;
    sprites_guest(NULL, NULL, NULL);   // under the display lock: no frame lands after this
    lv_obj_add_flag(s_pal_live, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(s_pal_live_img, NULL);
    if (s_slot_real[1]) lv_obj_remove_flag(s_pal_img[1], LV_OBJ_FLAG_HIDDEN);
}
static int64_t s_pal_live_armed_at;   // when the sheet settled or the last swipe landed (for "after N ms")
static bool s_pal_live_waits;         // it went off before the middle still was ready: the still's arrival starts it
static void pal_live_go(lv_timer_t *t)
{
    (void)t;
    s_pal_live_timer = NULL;
    const char *why = !s_pals_open || !s_pals_up ? NULL : s_pal_picking ? "a pick"
                    : !sprites_pal_present(PAL_DIR[s_pal_i]) ? "no animation on the card" : !s_slot_real[1] ? "" : NULL;
    if (!s_pals_open || !s_pals_up) return;
    if (why) {
        // 27 Dec (the animated preview had stopped): this was a one-shot timer that gave up for good when the
        // middle still came later than 150 ms; now the still's arrival (pal_slots_refresh) starts it
        s_pal_live_waits = !*why;
        if (*why) use_log("faces: live preview %s didn't start: %s", PAL_DIR[s_pal_i], why);
        return;
    }
    s_pal_live_waits = false;
    lv_obj_set_style_translate_x(s_pal_live, lv_obj_get_style_translate_x(s_pal_img[1], 0), 0);
    s_pal_live_on = true;
    use_log("faces: live preview %s after %d ms", PAL_DIR[s_pal_i], (int)((esp_timer_get_time() - s_pal_live_armed_at) / 1000));
    sprites_guest(PAL_DIR[s_pal_i], s_pal_live_img, pal_live_first);
}
static void pal_live_arm(void)
{
    pal_live_stop();
    s_pal_live_waits = false;
    if (!s_pals_open || !s_pals_up) return;
    s_pal_live_armed_at = esp_timer_get_time();
    s_pal_live_timer = lv_timer_create(pal_live_go, PAL_LIVE_MS, NULL);
    lv_timer_set_repeat_count(s_pal_live_timer, 1);
    lv_timer_set_auto_delete(s_pal_live_timer, true);
}

// a picture arrived from the background task: show it where its pal is
static void pal_slots_refresh(void)
{
    for (int k = 0; k < 3; k++)   // a slot still on a stand-in (or the circle) takes the better picture now
        if (!s_slot_real[k]) slot_set(k, (s_pal_i + k - 1 + PALS_N) % PALS_N, s_slot_step[k] < 0 ? 0 : s_slot_step[k]);
    // the middle still came after the 150 ms: the live preview starts now (unless a finger is down: the next landing arms it)
    lv_indev_t *in = lv_indev_get_next(NULL);
    bool finger = (in && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) || ui_pager_dragging();
    if (s_pal_live_waits && s_slot_real[1] && !s_pal_live_on && !s_pal_live_timer && !finger) pal_live_go(NULL);
}

// Cover Flow: the middle pal full size; neighbours smaller, dimmer and to
// the side. dx is the drag (or glide) in px: one PAL_PAGE moves everything
// along by one place, growing the next pal as it reaches the middle.
static void pal_layout(int32_t dx)
{
    // No live scaling or fading (three scaled pictures a frame made the
    // swipe choppy): each slot shows the pre-made size step nearest to how
    // close it is to the middle, so the incoming pal grows as you drag.
    for (int k = 0; k < 3; k++) {
        float pos = (k - 1) + (float)dx / PAL_PAGE;     // 0 = middle
        float t = fabsf(pos);
        float off = t <= 1 ? t * PAL_SIDE : PAL_SIDE + (t - 1) * 140;
        int x = (int)(pos < 0 ? -off : off);
        lv_obj_set_style_translate_x(s_pal_img[k], x, 0);
        lv_obj_set_style_translate_x(s_pal_none[k], x, 0);
        int step = (int)((1.0f - (t < 1 ? t : 1)) * (PAL_STEPS - 1) + 0.5f);
        if (step != s_slot_step[k]) {
            int i = (s_pal_i + k - 1 + PALS_N) % PALS_N;
            pal_step_dsc(i, step);   // asks for the real sizes if they aren't made yet
            slot_set(k, i, step);    // pre-made at this size (drawn 1:1), or a stand-in until it is
        }
        if (k == 1) {
            lv_obj_set_style_translate_x(s_pal_check, x, 0);
            if (t > 0.3f) lv_obj_add_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
        }
    }
    // the picture nearest the middle (the biggest) over the others
    int front = 1, best = -1;
    for (int k = 0; k < 3; k++) if (s_slot_step[k] > best) { best = s_slot_step[k]; front = k; }
    // only when the order changes: every reorder invalidates the whole row (466 x 466), and
    // doing it each frame (the check went last, so the picture always "moved") redrew the
    // full screen on every frame of a swipe (16 Dec: improve the switcher's fps)
    int ci = lv_obj_get_index(s_pal_check);
    if (lv_obj_get_index(s_pal_img[front]) != ci - 1 || lv_obj_get_index(s_pal_none[front]) != ci - 2) {
        lv_obj_move_foreground(s_pal_none[front]);
        lv_obj_move_foreground(s_pal_img[front]);
        lv_obj_move_foreground(s_pal_check);
    }
}

static void pal_slide_exec(void *o, int32_t v) { (void)o; s_anim_steps++; pal_layout(v); }

// The sheet's pictures while it moves (27 Dec, device: glide 17-24 fps at 136-143 us/row, slide up 24-29 fps at
// 89-98 us/row, the TE hold "too slow" 83-100%). Only the 150 and 270 px sizes are kept, so a slot between them (190,
// 230 px) and a face still on its 80 px small picture were drawn through LVGL's image transform every frame. While
// anything moves (a drag, the glide, the slide up or down, a pull, the pick's bounce) those are drawn by
// pal_fast_blit instead: nearest-pixel rows straight into the strip, no new memory. At rest LVGL draws them as before:
// once the move is over, pal_fast_settle redraws each slot drawn this way, so the look at rest is the same.
static bool s_pal_dragging;        // a finger drags the row across faces
static bool s_pal_fast_drawn[3];   // the slot was drawn by pal_fast_blit since the last settle
static lv_timer_t *s_pal_fast_t;   // pal_fast_settle, paused while nothing was drawn fast
static bool pal_fast_moving(void)
{
    if (!s_pals || !s_pal_row) return false;
    return s_pal_dragging || s_pal_picking || gp_spring_running(s_pals) || lv_obj_get_style_translate_y(s_pals, 0) != 0 ||
           lv_anim_get(s_pal_row, pal_slide_exec) != NULL;
}
static void pal_fast_draw_cb(lv_event_t *e)   // LV_EVENT_DRAW_MAIN, before the image's own draw (PREPROCESS)
{
    lv_obj_t *im = lv_event_get_target_obj(e);
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    const void *src = lv_image_get_src(im);
    if (!src || lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE) return;
    const lv_image_dsc_t *d = src;
    int scale = (int)lv_image_get_scale(im);
    int opa = lv_obj_get_style_image_opa(im, 0) < lv_obj_get_style_opa_recursive(im, 0) ?
              lv_obj_get_style_image_opa(im, 0) : lv_obj_get_style_opa_recursive(im, 0);
    if (!pal_fast_wanted(pal_fast_moving(), d->header.cf == LV_COLOR_FORMAT_RGB565 && d->data, opa, scale,
                         (int)lv_image_get_rotation(im)))
        return;   // LVGL draws it
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!layer || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    if (!ui_layer_drain(layer, "pals move")) return;   // what's under it first (the sheet's black, a picture behind)
    lv_point_t pv;
    lv_image_get_pivot(im, &pv);
    lv_area_t co;
    lv_obj_get_coords(im, &co);
    pal_rect_t r = pal_fast_rect(co.x1, co.y1, (int32_t)d->header.w, (int32_t)d->header.h, pv.x, pv.y, scale);
    const lv_area_t *c = &layer->_clip_area;
    pal_rect_t clip = { c->x1, c->y1, c->x2, c->y2 };
    int32_t sst = d->header.stride ? (int32_t)d->header.stride / 2 : (int32_t)d->header.w;
    pal_fast_blit((uint16_t *)layer->draw_buf->data, (int32_t)layer->draw_buf->header.stride / 2, layer->buf_area.x1,
                  layer->buf_area.y1, clip, (const uint16_t *)d->data, (int32_t)d->header.w, (int32_t)d->header.h, sst, r);
    if (k >= 0 && k < 3) s_pal_fast_drawn[k] = true;
    if (s_pal_fast_t) lv_timer_resume(s_pal_fast_t);
    lv_event_stop_processing(e);   // not drawn again by the image
}
static void pal_fast_settle(lv_timer_t *t)   // the move is over: LVGL's own (smoothed) draw of each such slot again
{
    if (pal_fast_moving()) return;
    for (int k = 0; k < 3; k++)
        if (s_pal_fast_drawn[k]) { s_pal_fast_drawn[k] = false; lv_obj_invalidate(s_pal_img[k]); }
    lv_timer_pause(t);
}

// The Pals sheet's moves paced to the panel's scan (27 Dec: against tearing in the Faces
// switcher): board.c holds a moving refresh's first strip until the write stays behind the scan. A finger drag is
// never held (the row follows the finger; only stills move, the preview stopped at the touch); the glide after it,
// the sheet's slide up or down (the pick's way home is a slide down) and the pick's bounce are. PALS_MOVE_TAIL_US
// more after a move ends: its last frame is drawn after its animation's last step.
#define PALS_MOVE_TAIL_US 40000
static int64_t s_pals_move_tail;
bool nav_pals_moving(void)
{
    if (home_picker_moving()) return true;   // the cards on home: held for the glass the same way
    if (!s_pals || !s_pal_row) return false;
    if (s_pal_picking || gp_spring_running(s_pals) || lv_anim_get(s_pal_row, pal_slide_exec)) return true;
    return esp_timer_get_time() < s_pals_move_tail;
}
// a move's line (fps and the TE hold's counts; "palswipe 1" measures a glide): "pals glide: 31.2 fps (7 in 224 ms),
// TE 5 held, 2 at once, 0 too slow (0%), 0 finger; 58 us/row"
static void pals_move_end(const char *what)
{
    s_pals_move_tail = esp_timer_get_time() + PALS_MOVE_TAIL_US;
    int ms = (int)((esp_timer_get_time() - s_anim_t0) / 1000);
    if (ms <= 0 || !s_anim_steps) return;
    board_te_counts_t tc = {0};
    if (!board_te_take_kind(TE_K_PALS_MOVE, &tc)) {
        use_log("pals %s: %.1f fps (%d in %d ms)", what, s_anim_steps * 1000.0f / ms, s_anim_steps, ms);
        return;
    }
    use_log("pals %s: %.1f fps (%d in %d ms), TE %u held, %u at once, %u too slow (%d%%), %u finger; %u us/row", what,
            s_anim_steps * 1000.0f / ms, s_anim_steps, ms, (unsigned)tc.held, (unsigned)tc.at_once, (unsigned)tc.too_slow,
            te_pace_slow_pct(tc.held, tc.at_once, tc.too_slow), (unsigned)tc.finger, (unsigned)tc.us_row);
}

// The row follows the finger 1:1; on release the flick is projected
// (like the sheets) and the row glides on to the next pal or springs back.
static int s_pal_go;   // -1/0/+1: where the glide is heading
static bool s_pal_cmd; // the glide is a command's ("palswipe"): no Click
static void pal_glide_done(lv_anim_t *a)
{
    (void)a;
    anim_clock_log("pals glide");   // frames per glide (16 Dec: the switcher's fps)
    if (a) pals_move_end("glide");   // (not a glide landed early by a touch or a command)
    ui_meas_end("pals glide");      // finger and glide, with the tear meter's line (27 Dec)
    if (s_pal_go) {
        s_pal_i = (s_pal_i + s_pal_go + PALS_N) % PALS_N;
        ESP_LOGI("nav", "pals: now %s", PAL_NAME[s_pal_i]);
        if (!s_pal_cmd && !ui_micro_tap_quiet()) ui_micro_ticks(1);   // one Click as the new pal lands in the middle (16 Dec, back 9:05 PM)
    }
    s_pal_go = 0;
    s_pal_cmd = false;
    pals_show();   // also lays the three out again, brings back the check and keeps only the pictures near the middle
}
static void pals_choose_cb(lv_event_t *e);
static void pal_squeeze(bool in);
static void pal_glide(int32_t from)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_pal_row);
    lv_anim_set_exec_cb(&a, pal_slide_exec);
    lv_anim_set_values(&a, from, -s_pal_go * PAL_PAGE);
    lv_anim_set_duration(&a, s_pal_go ? 200 : 260);
    lv_anim_set_path_cb(&a, s_pal_go ? lv_anim_path_ease_out : lv_anim_path_overshoot);
    lv_anim_set_completed_cb(&a, pal_glide_done);
    anim_clock_start();
    lv_anim_start(&a);
}
static void pals_swipe_cb(lv_event_t *e)
{
    static bool active, squeezed;
    static lv_point_t p0;
    static ui_drag_t g;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        active = !s_pal_picking && p.y < 440;   // not the home bar at the bottom
        squeezed = false;
        if (active) {
            pal_live_stop();   // the still back before anything moves
            lv_anim_delete(s_pal_row, pal_slide_exec);
            if (s_pal_go) pal_glide_done(NULL);   // a glide still running: land it now
            ui_meas_begin("pals glide");
            ui_drag_begin(&g, p.x);
            audio_click_warm();   // the ticks after a swipe play at once
            p0 = p;
            if (pals_tap_action(0, p.x, p.y) == 0) { pal_squeeze(true); squeezed = true; }   // the middle pal: squish
        }
        break;
    case LV_EVENT_PRESSING:
        if (active) {
            int dx = ui_drag_move(&g, p.x);
            if (squeezed && (dx >= PAL_TAP || dx <= -PAL_TAP)) { pal_squeeze(false); squeezed = false; }   // a swipe now
            if (dx) s_pal_dragging = true;   // the row moves: its scaled pictures drawn as plain rows (pal_fast_draw_cb)
            pal_layout(dx);
            // the name follows whichever page is mostly in view
            int near = dx < -PAL_PAGE / 2 ? 1 : dx > PAL_PAGE / 2 ? -1 : 0;
            const char *nm = PAL_NAME[(s_pal_i + near + PALS_N) % PALS_N];
            if (strcmp(lv_label_get_text(s_pal_title), nm)) lv_label_set_text(s_pal_title, nm);
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST: {
        if (!active) break;
        active = false;
        s_pal_dragging = false;   // the glide (or the pick) takes over
        // a leftward flick or drag past half a page brings the next pal (ui_drag, as every screen);
        // under PAL_TAP px it's a tap: the middle pal picks, a neighbour comes to the middle first
        s_pal_go = -ui_drag_release(&g, p.x, PAL_PAGE, PAL_TAP);
        int dx = g.d;
        int tap = lv_event_get_code(e) == LV_EVENT_RELEASED ? pals_tap_action(dx, p0.x, p0.y) : 2;
        ESP_LOGI("nav", "pals swipe: dx %d, projected %d, go %d, tap %d", dx, (int)ui_drag_rest(&g), s_pal_go, tap);
        if (tap == 0) {   // the middle pal: picked (it stays squished until the bounce)
            pal_layout(0);
            ui_micro_tap();   // a whole-screen panel: the tap hook skips it (20 Dec)
            pals_choose_cb(NULL);
            break;
        }
        if (squeezed) pal_squeeze(false);
        if (tap == 1 || tap == -1) { s_pal_go = tap; ui_micro_tap(); }   // a side pal slides to the middle; never picks
        pal_glide(dx);
        break;
    }
    default:
        break;
    }
}

// The pick: the middle pal bounces to ~106%, a green tick pops in at its top right, the hint
// says "Picked" in green, then home with the new pal (PAL_PICK_MS). The current pal just goes home.
static void pal_scale_exec(void *o, int32_t v) { lv_image_set_scale(o, (uint32_t)v); }
static void pal_tick_exec(void *o, int32_t v) { lv_obj_set_style_transform_scale(o, v, 0); }
static void pal_anim(void *o, lv_anim_exec_xcb_t cb, int32_t from, int32_t to, int ms, lv_anim_path_cb_t path)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}
// finger down on the middle pal: squished to ~93% and a little dimmer; cheap, it's one image
// drawn scaled for a moment, not a layer
static void pal_squeeze(bool in)
{
    lv_obj_t *im = s_pal_img[1];
    lv_anim_delete(im, pal_scale_exec);
    pal_anim(im, pal_scale_exec, lv_image_get_scale(im), in ? s_slot_scale[1] * 238 / 256 : s_slot_scale[1], in ? 90 : 160, lv_anim_path_ease_out);
    lv_obj_set_style_image_opa(im, in ? 215 : LV_OPA_COVER, 0);
}
static void pal_pick_home(lv_timer_t *t)
{
    lv_timer_delete(t);
    int i = (int)(intptr_t)lv_timer_get_user_data(t);
    s_pal_picking = false;
    if (!s_pals) return;   // closed and freed under the bounce
    s_pals_move_tail = esp_timer_get_time() + PALS_MOVE_TAIL_US;   // the bounce's last frame (the slide home follows)
    lv_image_set_scale(s_pal_img[1], (uint32_t)s_slot_scale[1]);
    if (i < PALS_N && sprites_pal_resizes(PAL_DIR[i])) pals_closed();   // a face of another size: the picker's ~825 KB of pictures go first (23 Dec: 466 px reindeer7 fell back while they were held)
    if (i < PALS_N && !sprites_pal_fits(PAL_DIR[i])) {   // short of room for its frames: what can be rebuilt goes first
        music_drop_pictures();   // Music's kept art (loaded again when Music opens)
        ESP_LOGI("nav", "pal %s: made room (Music's pictures), fits now: %s", PAL_DIR[i], sprites_pal_fits(PAL_DIR[i]) ? "yes" : "no");
    }
    if (i < PALS_N && sprites_set_pal(PAL_DIR[i])) {   // a pal of another size re-sizes the player: no restart (#35)
        // Settings' row gets the new face once home has slid in: the card read waits out the slide
        lv_timer_set_repeat_count(lv_timer_create(pal_row_bake_cb, PAL_ROW_BAKE_MS, NULL), 1);
        pals_show();
        go(s_home, LV_SCR_LOAD_ANIM_NONE);   // straight home to meet the new pal (9 Dec)
    } else {
        pals_show();   // it vanished from the card ("Not on card"), or no room to switch: the current pal stays, ticked
    }
}
static void pals_choose_cb(lv_event_t *e)
{
    (void)e;
    if (s_pal_picking) return;
    pal_live_stop();   // the pick's bounce scales the still
    if (strcmp(sprites_pal(), PAL_DIR[s_pal_i]) == 0) {   // the current pal: just home
        lv_image_set_scale(s_pal_img[1], (uint32_t)s_slot_scale[1]);
        lv_obj_set_style_image_opa(s_pal_img[1], LV_OPA_COVER, 0);
        go(s_home, LV_SCR_LOAD_ANIM_NONE);
        return;
    }
    if (!sprites_pal_present(PAL_DIR[s_pal_i])) { pal_squeeze(false); pals_show(); return; }
    s_pal_picking = true;
    lv_obj_set_style_image_opa(s_pal_img[1], LV_OPA_COVER, 0);
    lv_anim_delete(s_pal_img[1], pal_scale_exec);
    pal_anim(s_pal_img[1], pal_scale_exec, lv_image_get_scale(s_pal_img[1]), s_slot_scale[1] * 271 / 256, 260, lv_anim_path_overshoot);
    lv_obj_set_style_bg_color(s_pal_check, lv_color_hex(PAL_PICK_GREEN), 0);
    lv_obj_set_style_translate_x(s_pal_check, 0, 0);
    lv_obj_remove_flag(s_pal_check, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_pal_check);
    pal_anim(s_pal_check, pal_tick_exec, 0, 256, 240, lv_anim_path_overshoot);
    lv_label_set_text(s_pal_hint, "Picked");
    lv_obj_set_style_text_color(s_pal_hint, lv_color_hex(PAL_PICK_GREEN), 0);
    ESP_LOGI("nav", "pals: picked %s", PAL_DIR[s_pal_i]);
    lv_timer_create(pal_pick_home, PAL_PICK_MS, (void *)(intptr_t)s_pal_i);
}


static void pals_build(lv_obj_t *panel)   // 28 Dec: at its first open, not at boot. Whoever else touches it checks s_pals or s_pals_open
{
    s_pal_title = label(panel, &inter_bold_28, A_INK, "");
    at(s_pal_title, 233, PAL_TITLE_Y);
    // the three pictures sit in a full-width row that slides on a swipe; at_row() places its children by their
    // screen centre (at 400 px tall with at() every picture sat 33 px higher than asked, over the name). Only
    // PAL_ROW_H tall around the pictures since 27 Dec: a reorder (pal_layout, once a glide) invalidates the whole row,
    // and at 466 rows that frame was the glide's slowest
    s_pal_row = box(panel, 466, PAL_ROW_H, 0, 0);
    lv_obj_set_style_bg_opa(s_pal_row, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(s_pal_row, 0, PAL_ROW_Y);
    lv_obj_remove_flag(s_pal_row, LV_OBJ_FLAG_CLICKABLE);
    for (int k = 0; k < 3; k++) {
        s_pal_none[k] = box(s_pal_row, 100, 100, LV_RADIUS_CIRCLE, 0x2A2724);
        s_pal_none_name[k] = label(s_pal_none[k], &inter_regular_26, A_MUTED, "");
        lv_obj_center(s_pal_none_name[k]);
        s_pal_img[k] = lv_image_create(s_pal_row);
        lv_obj_remove_flag(s_pal_img[k], LV_OBJ_FLAG_CLICKABLE);
        // drawn scaled while the sheet moves without LVGL's transform (pal_fast_draw_cb, 27 Dec)
        lv_obj_add_event_cb(s_pal_img[k], pal_fast_draw_cb, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), (void *)(intptr_t)k);
    }
    s_pal_fast_t = lv_timer_create(pal_fast_settle, 30, NULL);
    lv_timer_pause(s_pal_fast_t);
    // the middle pal moving (17 Dec): a PAL_BIG square over the still, the frame inside it cropped like the still
    s_pal_live = lv_obj_create(s_pal_row);
    lv_obj_remove_style_all(s_pal_live);
    lv_obj_set_size(s_pal_live, PAL_BIG, PAL_BIG);
    lv_obj_remove_flag(s_pal_live, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    at_row(s_pal_live, 233, PAL_Y);
    s_pal_live_img = lv_image_create(s_pal_live);
    lv_obj_remove_flag(s_pal_live_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_pal_live, LV_OBJ_FLAG_HIDDEN);
    // the tick at the middle pal's top right: grey on the current pal, green when picked
    s_pal_check = box(s_pal_row, 64, 64, LV_RADIUS_CIRCLE, PAL_TICK_GREY);
    lv_obj_t *ok = label(s_pal_check, &lv_font_montserrat_28, 0xFFFFFF, LV_SYMBOL_OK);
    lv_obj_center(ok);
    lv_obj_set_style_transform_pivot_x(s_pal_check, 32, 0);
    lv_obj_set_style_transform_pivot_y(s_pal_check, 32, 0);
    at_row(s_pal_check, 233 + PAL_BIG / 2 - 40, PAL_Y - PAL_BIG / 2 + 40);
    for (int i = 0; i < PALS_MAX; i++) {
        s_pal_dot[i] = box(panel, 9, 9, LV_RADIUS_CIRCLE, 0x4A4642);
        lv_obj_add_flag(s_pal_dot[i], LV_OBJ_FLAG_HIDDEN);   // placed by pals_up for the card's count
    }
    // no Choose button: the middle pal is the button; the hint says so
    s_pal_hint = label(panel, &inter_semibold_20, A_MUTED, "Tap to pick");
    at(s_pal_hint, 233, PAL_HINT_Y);
    lv_obj_move_foreground(s_pal_title);   // the name always draws above the pictures
    // no bar at the bottom: a pull down closes it, and the pal took its room (20 Dec)
    lv_obj_add_event_cb(panel, pals_swipe_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(panel, pals_swipe_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(panel, pals_swipe_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(panel, pals_swipe_cb, LV_EVENT_PRESS_LOST, NULL);
}

static void pals_up(void)
{
    // read the card again; if the list changed, the old pictures belong to other pals
    static EXT_RAM_BSS_ATTR char before[PALS_MAX][24];
    int n_before = PALS_N;
    memcpy(before, PAL_DIR, sizeof(before));
    pals_scan();
    if (n_before != PALS_N || memcmp(before, PAL_DIR, sizeof(before)))
        for (int i = 0; i < PALS_MAX; i++) pal_free(i);
    s_pal_i = 0;
    for (int i = 0; i < PALS_N; i++)
        if (strcmp(sprites_face(), PAL_DIR[i]) == 0) s_pal_i = i;
    s_pals_open = true;
    sprites_lend_stills(true);
    // the call's kept buffers (~176 KB) back at once, no grace (27 Dec: after callsims every 270 px preview found no
    // room, largest 36-128 KB); the next call takes them again, largest first
    if (live_keep_free())
        use_log("pals: the call's kept buffers back; PSRAM free %u largest %u KB",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    pal_res_take();   // the middle face's preview block first, before any picture is asked for (27 Dec)
    s_pal_sizes = 2;
    if (s_pal_sizes_ask == PAL_STEPS) {   // the screen pass's four-size run: only with room for it, else two
        unsigned free_kb = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
        if (free_kb >= PAL_SIZES_MIN_FREE_KB) s_pal_sizes = PAL_STEPS;
        use_log("pals: %d sizes asked, %d made (PSRAM free %u KB)", PAL_STEPS, s_pal_sizes, free_kb);
    }
    pals_show();
    pal_thumbs_request();   // after the big ones: a pal new on the card gets its small picture too
}

// leaving the picker gives all its pictures back (~825 KB of PSRAM): they were kept
// for good before, and the next big allocation (a backdrop, a screenshot, LVGL's
// own) could then fail
static void pals_landed(void)
{
    pals_move_end("slide up");   // its fps and TE line (27 Dec)
    s_pals_up = true;            // home is covered now
    pal_live_arm();
}
static void pals_closed(void)
{
    pal_live_stop();
    s_pals_up = false;
    s_pal_dragging = false;   // (closed under a finger)
    if (!s_pals_open) return;
    s_pals_open = false;
    for (int k = 0; k < 3; k++) lv_image_set_src(s_pal_img[k], NULL);
    for (int i = 0; i < PALS_MAX; i++) pal_free(i);
    pal_res_give();               // the kept preview block, after the pictures that used it
    sprites_lend_stills(false);   // after the pictures are back
    ESP_LOGI("nav", "pals: closed, pictures freed (PSRAM free %u KB, largest %u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

static void pals_freed(void)
{
    if (s_pal_fast_t) lv_timer_delete(s_pal_fast_t);
    GONE(s_pal_fast_t); GONE(s_pal_title); GONE(s_pal_row); GONE(s_pal_none); GONE(s_pal_none_name); GONE(s_pal_img); GONE(s_pal_live);
    GONE(s_pal_live_img); GONE(s_pal_check); GONE(s_pal_dot); GONE(s_pal_hint); GONE(s_pal_fast_drawn); GONE(s_slot_real);
}

// ------------------------------------------------------------------- chat
//
// Looks like iMessage: black, no header, messages use the full height. Your
// bubbles sit on the right in blue, the pal's on the left in dark grey. Bubbles
// from one sender stack close together; the last of a run gets Apple's curved
// tail. One small grey timestamp opens each conversation. While the pal thinks,
// a grey bubble with three bouncing dots.
//
// One palette and one set of fonts for the whole chat.
#define CHAT_C_BG       0x000000
#define CHAT_C_YOU      0x0A84FF   // iMessage blue (Puffs orange: 0xFF8A1F)
#define CHAT_C_YOU_INK  0xFFFFFF
#define CHAT_C_PAL      0xFDFDFD   // Puffs answers in white with black ink (10 Dec); not 0xFFFFFF, which the theme swaps on big objects
#define CHAT_C_PAL_INK  0x000000
#define CHAT_C_TIME     0x8E8E93   // the empty-chat hint
#define CHAT_C_STAMP    0xFFFFFD   // a conversation's timestamp: white (19 Dec); FD so the theme leaves it
#define CHAT_C_DOTS     0x8E8E93   // typing indicator dots
#define CHAT_C_GRABBER  0xFFFFFF   // the slim home bar, white at 34% (iOS redesign 05; was a #9A9A9A grabber)
#define CHAT_HOMEBAR_OPA 87
#define CHAT_C_SCROLL   0xFFFFFF

#define CHAT_FONT_BASE  inter_regular_26    // bubble text: Inter Regular 26, a step larger and not bold, like the laptop (11 Dec; was Medium 22)
#define CHAT_FONT_TIME  (&inter_semibold_20)   // grey notes in the chat
#define CHAT_FONT_STAMP (&inter_semibold_16)   // the conversation's timestamp: 16 px grey, so it stops competing (iOS redesign 05)
#define CHAT_FONT_HINT  (&s_chat_font)

// Layout (466 x 466 round glass). The column is 426 wide, x 20..446 (bubbles may clip on the round edge); the newest
// bubble's bottom edge sits at y = 388 (78 px up from the bottom).
#define CHAT_COL_X      40   // one fixed column, x 40..426 (10 Dec): bubbles move only up and down; near the top and bottom the round glass clips them
#define CHAT_MIC_ROOM   0    // no mic badge any more (the arc alone shows listening)
#define CHAT_COL_W      386
#define CHAT_LIST_W     466                              // full width: only the round glass clips your bubbles
#define CHAT_PAD_BOTTOM CHAT_PAD_BOTTOM_MIN              // above the grabber
#define CHAT_PAD_TOP    56                               // oldest message clears the top fade
#define CHAT_BUBBLE_MAX ((CHAT_COL_W - CHAT_MIC_ROOM) * 95 / 100)   // 366: long messages fit more per line
#define CHAT_PAD_H      18                               // 2 px more each side, so long replies breathe (iOS redesign 03)
#define CHAT_PAD_V      11
#define CHAT_LINE_GAP   1                                // extra px between wrapped lines (iOS redesign 03; was 0)
#define CHAT_GAP_SAME   5                                // same sender, stacked
#define CHAT_GAP_TIME   18                               // above a timestamp
#define CHAT_GAP_AFTER_TIME 8
// between bubbles (text, drawings, videos, place cards, the weather card): +50% (22 Dec), tails unchanged
#define CHAT_BUBBLE_SAME  8                              // same sender, stacked (was 5)
#define CHAT_BUBBLE_GROUP 21                             // between senders (was 14)
#define CHAT_BUBBLE_CARD  33                             // around the weather card (was 22)
#define CHAT_GAP_CALL   32                               // above "Call ended" (21 Dec: more space)
#define CHAT_TAIL_OUT   13                               // how far the tail tip sticks out
#define CHAT_TAIL_UP    24                               // where the tail leaves the bubble's side
#define CHAT_CONV_GAP_MS (30 * 60 * 1000)                // a pause this long starts a new conversation

enum { KIND_NONE, KIND_HINT, KIND_TIME, KIND_YOU, KIND_PAL, KIND_CARD, KIND_ACT, KIND_LINE, KIND_CALL };   // LINE: a small grey note under an answer; CALL: how a call ended, white

static lv_font_t s_chat_font;      // CHAT_FONT_BASE + fallback for curly quotes, ellipsis, degree
static int s_bubble_r;             // corner radius: half a one-line bubble
static lv_image_dsc_t s_tail_dsc[2];   // [0] yours (bottom-right), [1] the pal's (bottom-left)
static int64_t s_last_msg_ms;      // uptime of the newest bubble, 0 = no conversation yet

// Apple's "swoosh" tail, drawn once into PSRAM as ARGB8888 with 4x4
// supersampling. In tail space (x outward from the bubble's side, y up from its
// bottom): the square under the bubble's rounded corner, plus a horn that
// leaves the side CHAT_TAIL_UP px up, curves concavely outward and ends in a
// point at the bottom, CHAT_TAIL_OUT px past the bubble.
static float s_tail_lap = 1.0f;   // px the tail overlaps the bubble's corner; s_bubble_r: the whole square (make_tail)
// (the shape is cam_alert_logic.c's bubble_tail_inside, so the media bubbles' baked tails are the same; the squared-off
// corner is only the bit outside the bubble's own rounded corner: the tail sits on top of the bubble, so painting the
// whole square hid the bottom of the last letter, 9 Dec)
static bool tail_inside(float x, float y, float r) { return bubble_tail_inside(x, y, r, CHAT_TAIL_OUT, CHAT_TAIL_UP, s_tail_lap); }

static void make_tail_r(lv_image_dsc_t *dsc, uint32_t rgb, bool left, int r);
// Messages' own, always behind their bubble: the corner's whole square with the horn (tail_join leaves the square to it)
static void make_tail(lv_image_dsc_t *dsc, uint32_t rgb, bool left) { s_tail_lap = s_bubble_r; make_tail_r(dsc, rgb, left, s_bubble_r); s_tail_lap = 1.0f; }
static void make_tail_r(lv_image_dsc_t *dsc, uint32_t rgb, bool left, int r)
{
    const int w = r + CHAT_TAIL_OUT, h = r;
    uint32_t *px = heap_caps_malloc((size_t)w * h * 4, MALLOC_CAP_SPIRAM);
    if (!px) return;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    float x = i + (sx + 0.5f) / 4 - r;      // image column -> tail x (bubble side at 0)
                    float y = h - (j + (sy + 0.5f) / 4);   // image row -> height above the bottom
                    hits += tail_inside(x, y, r);
                }
            int col = left ? w - 1 - i : i;
            px[j * w + col] = ((uint32_t)(hits * 255 / 16) << 24) | (rgb & 0xFFFFFF);
        }
    }
    *dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888, .w = w, .h = h, .stride = w * 4 },
        .data_size = (uint32_t)w * h * 4,
        .data = (const uint8_t *)px,
    };
}

// 31 Dec: a see-through bubble and its tail are one shape. The round corner lay over the tail, so its
// half-covered edge pixels showed as an arc between the two. While its tail shows, such a bubble
// draws all of itself but the corner's square, which is the tail picture's: whole pixels side by side, nothing mixed
// twice. A solid bubble draws as ever (the same colour lies under its corner), and so does one without its tail.
static void tail_join_cb(lv_event_t *e)   // LV_EVENT_DRAW_MAIN, before the bubble's own draw (PREPROCESS)
{
    lv_obj_t *b = lv_event_get_current_target(e), *tail = lv_event_get_user_data(e);
    if (lv_obj_get_style_bg_opa(b, 0) >= LV_OPA_MAX || lv_obj_has_flag(tail, LV_OBJ_FLAG_HIDDEN)) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.base.layer = layer;
    lv_obj_init_draw_rect_dsc(b, LV_PART_MAIN, &d);
    lv_area_t a, t, c;
    lv_obj_get_coords(b, &a);
    lv_obj_get_coords(tail, &t);
    lv_area_t over = a, beside = a;   // the bubble above the square, and the strip next to it
    over.y2 = t.y1 - 1;
    beside.y1 = t.y1;
    if (t.x1 < a.x1) beside.x1 = t.x2 + 1;
    else beside.x2 = t.x1 - 1;
    const lv_area_t clip = layer->_clip_area;
    if (lv_area_intersect(&c, &clip, &over)) { layer->_clip_area = c; lv_draw_rect(layer, &d, &a); }
    if (lv_area_intersect(&c, &clip, &beside)) { layer->_clip_area = c; lv_draw_rect(layer, &d, &a); }
    layer->_clip_area = clip;
    lv_event_stop_processing(e);
}
static void tail_join(lv_obj_t *b, lv_obj_t *tail) { lv_obj_add_event_cb(b, tail_join_cb, (lv_event_code_t)(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), tail); }

// The same iMessage tail for any bubble (home, drafts): made once per colour,
// side and corner radius. Place it at the bubble's bottom corner, sticking
// NAV_TAIL_OUT px past its side (left: the pal's, right: yours).
const lv_image_dsc_t *nav_tail(uint32_t rgb, int radius, bool left)
{
    static struct { uint32_t rgb; int r; bool left; lv_image_dsc_t d; } cache[10];
    static int n;
    for (int i = 0; i < n; i++)
        if (cache[i].rgb == rgb && cache[i].r == radius && cache[i].left == left) return &cache[i].d;
    if (n == 10) return NULL;
    make_tail_r(&cache[n].d, rgb, left, radius);
    if (!cache[n].d.data) return NULL;
    cache[n].rgb = rgb; cache[n].r = radius; cache[n].left = left;
    return &cache[n++].d;
}

// a row's user data: its kind
static int kind_of(lv_obj_t *o) { return o ? (int)((intptr_t)lv_obj_get_user_data(o) & 0xFF) : KIND_NONE; }

// Spacing and tails follow who sent what: close stacks within a run, a wider
// gap between runs, and a tail only on the last bubble of a run.
static void regroup(void)
{
    uint32_t n = lv_obj_get_child_count(s_chat_list);
    int prev = KIND_NONE;
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
        int k = kind_of(row);
        int next = i + 1 < n ? kind_of(lv_obj_get_child(s_chat_list, i + 1)) : KIND_NONE;
        int gap = prev == KIND_NONE ? 0
                : k == KIND_CALL ? CHAT_GAP_CALL
                : k == KIND_TIME || k == KIND_LINE ? CHAT_GAP_TIME
                : prev == KIND_TIME || prev == KIND_LINE || prev == KIND_CALL ? CHAT_GAP_AFTER_TIME
                : k == KIND_CARD || prev == KIND_CARD ? CHAT_BUBBLE_CARD   // clear space around the weather card (10 Dec)
                : k == KIND_ACT     ? 10   // the No / Yes pills, just under their message
                : prev == k         ? CHAT_BUBBLE_SAME : CHAT_BUBBLE_GROUP;
        if (lv_obj_get_style_margin_top(row, 0) != gap) lv_obj_set_style_margin_top(row, gap, 0);
        if (k == KIND_YOU || k == KIND_PAL) {
            // the tail is a text bubble's first (behind it), a picture's second. 29 Dec: always the second, so the first of
            // two bubbles in a row from the same side was hidden itself, its tail left behind
            lv_obj_t *tail = lv_obj_get_child(row, 0);
            if (tail && !lv_obj_check_type(tail, &lv_image_class)) tail = lv_obj_get_child(row, 1);
            if (tail) {
                if (next == k) lv_obj_add_flag(tail, LV_OBJ_FLAG_HIDDEN);
                else lv_obj_remove_flag(tail, LV_OBJ_FLAG_HIDDEN);
            }
        }
        prev = k;
    }
}

// Chat scrolls itself (LVGL momentum, a rubber band at the ends); the grabber
// strip at the bottom closes it. Each press logs how far it can scroll, so a
// "it won't scroll" report can be measured (9 Dec).
static void chat_press_cb(lv_event_t *e)
{
    (void)e;
    chat_touched();
    ESP_LOGI("nav", "chat press: can scroll %ld px up, %ld px down, %d exchanges",
             (long)lv_obj_get_scroll_top(s_chat_list), (long)lv_obj_get_scroll_bottom(s_chat_list), s_chat_count);
}
// the bottom-strip hunt (16 Dec: in chat the bottom wasn't redrawn): the
// colour LVGL sent for rows 420-465 just before the scroll-end repaint and just after it. Blue after
// the repaint: LVGL itself drew the bubble there; black or the bar while the glass shows blue: the
// panel never took the strip.
static void chat_after_repaint(lv_timer_t *t)
{
    (void)t;
    fbtrace_rgb_log("chat scroll end, after the repaint");
    extern void flushwatch_bottom_log(const char *why);
    flushwatch_bottom_log("chat scroll end");
}
// a finger (or its fling) is scrolling the chat, not our own code (a glide, the newest into view)
static bool chat_finger_scroll(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_scroll_obj(i) == s_chat_list) return true;
    return false;
}
// Messages under a finger, gliding or sliding: nothing is read from the SD card or decoded for it now. Display lock held
int nav_chat_off(lv_obj_t *o)
{
    lv_area_t a, L;
    lv_obj_get_coords(o, &a);
    lv_obj_get_coords(s_chat_list, &L);
    return a.y2 < L.y1 ? L.y1 - a.y2 : a.y1 > L.y2 ? a.y1 - L.y2 : 0;
}
bool nav_chat_moving(void) { return chat_finger_scroll() || ui_glide_off(s_chat_list) || nav_chat_fold_moving(); }
#define CHAT_END_STRIP (2 * CONFIG_PUFFS_LCD_BUF_LINES)   // rows redrawn when a chat scroll ends (the draw strip, twice: 80)
static void chat_scroll_cb(lv_event_t *e)
{
    chat_touched();
    // The serial lines are for a finger's scroll only. Every new message scrolls by code first, and its lines (up to
    // 600 characters at 115200 baud, about 50 ms) held the LVGL task as each glide began, and again 150 ms into it
    // (22 Dec, "messages glide" 24.8 fps). The repaint stays for every end.
    bool finger = chat_finger_scroll();
    // Messages quiet: a glide or a scroll is one motion, one line at its end
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_BEGIN) mm_begin(false);
    if (finger && s_mm.list) s_mm.finger = true;
    if (finger) s_card_held = false;   // yours from here
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_END) mm_end(false, s_mm.finger ? "scroll" : "glide");
    if (lv_event_get_code(e) == LV_EVENT_SCROLL && s_v[SHEET_CHAT] > 0) sprites_hold(SPRITES_HOLD_SHEET, true);   // Messages quiet: the face holds
    if (lv_event_get_code(e) == LV_EVENT_SCROLL && s_v[SHEET_CHAT] > 0) ui_frost_motion();   // and the glass keeps its blur
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_BEGIN && finger) ESP_LOGI("nav", "chat scrolling");
    if (lv_event_get_code(e) == LV_EVENT_SCROLL_END) {
        // at most one pair a second: a scripted scroll ends every step, and two 600-character
        // lines a step held the LVGL task in the console (16 Dec profile: 69% in uart_tx_char)
        static uint32_t said;
        bool log = finger && lv_tick_elaps(said) >= 1000;
        if (log) { said = lv_tick_get(); fbtrace_rgb_log("chat scroll end, before the repaint"); }
        // the bottom strip only (663f4f2: a stale strip stayed at the bottom edge), not the whole screen: a full redraw
        // ended every glide with one long frame (22 Dec: "messages glide" 25 fps). Two draw strips' worth, to be sure.
        lv_area_t strip = { 0, 466 - CHAT_END_STRIP, 465, 465 };
        lv_obj_invalidate_area(lv_screen_active(), &strip);
        if (log) {
            lv_timer_t *t = lv_timer_create(chat_after_repaint, 150, NULL);
            lv_timer_set_repeat_count(t, 1);
        }
    }
}

lv_obj_t *nav_chat_list(void) { return s_chat_list; }   // perf.c

static void chat_hint(void)
{
    lv_obj_t *empty = label(s_chat_list, CHAT_FONT_HINT, CHAT_C_TIME, "Hold the button\nto ask Claude.");
    ui_backdrop_text_shadow(empty);   // text straight on the gradient (13 Dec)
    lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_user_data(empty, (void *)(intptr_t)KIND_HINT);
}

// The chat's backdrop: a gradient (ui_backdrop: opaque dithered bands, the shared library Music's look
// came from). Since 22 Dec the same purple for every pal (PUFFS_PURPLE_*, shared with
// Alerts, the drawer and Voice notes, which draw these very bands: nav_chat_bands). No pal picture is read at an open.
// (Until 13 Dec it was a blurred picture of the pal; 13-22 Dec the gradient took the pal's own colours at every open.)
// Since 27 Dec the bands (~141 KB) are held only while a view of them shows: taken at an open before anything
// else (nav_chat_bands_take, rescue included: the gradient gets memory first), freed by a tick once none has shown for
// a few seconds (chat_bands_logic.h). Too short even after the rescue: a flat colour (chat_backdrop), never black.
static lv_obj_t *s_chat_bg;
static ui_backdrop_t s_chat_bd;
// Never plain black (13 Dec): when PSRAM is too short for the bands the sheet is filled with the gradient's middle colour instead.
static bool s_chat_flat;      // the sheet is filled with a flat colour of ours
ui_backdrop_t *nav_chat_bands(void) { return &s_chat_bd; }
// every object that draws the bands (Messages', the drawer's, Alerts', Voice notes'): one showing keeps them
#define CHAT_BANDS_VIEWS 6
static lv_obj_t *s_bands_view[CHAT_BANDS_VIEWS];
static uint32_t s_bands_wanted_ms;   // the last take (or a view seen showing)
static lv_timer_t *s_bands_tick;
static bool s_bands_flat;            // the last take fell back to the flat colour
bool nav_chat_bands_ok(void) { return ui_backdrop_ready(&s_chat_bd) || !s_bands_flat; }
static uint32_t bands_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static void bands_view_gone(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    for (int i = 0; i < CHAT_BANDS_VIEWS; i++) if (s_bands_view[i] == o) s_bands_view[i] = NULL;
}
void nav_chat_bands_view(lv_obj_t *o)   // display lock held
{
    if (!o) return;
    for (int i = 0; i < CHAT_BANDS_VIEWS; i++) if (s_bands_view[i] == o) return;
    for (int i = 0; i < CHAT_BANDS_VIEWS; i++)
        if (!s_bands_view[i]) { s_bands_view[i] = o; lv_obj_add_event_cb(o, bands_view_gone, LV_EVENT_DELETE, NULL); return; }
}
static bool bands_view_shows(lv_obj_t *o)   // not hidden, nor any parent, and on a screen that's drawn
{
    lv_obj_t *root = o;
    for (lv_obj_t *p = o; p; p = lv_obj_get_parent(p)) {
        if (lv_obj_has_flag(p, LV_OBJ_FLAG_HIDDEN)) return false;
        root = p;
    }
    return root == lv_screen_active() || root == lv_layer_top() || root == lv_layer_sys();
}
static bool cb_ready(void *c) { return ui_backdrop_ready((ui_backdrop_t *)c); }
static bool cb_set(void *c, size_t floor) { return ui_backdrop_set((ui_backdrop_t *)c, PUFFS_PURPLE_TL, PUFFS_PURPLE_TR, PUFFS_PURPLE_B, floor); }
static void cb_rescue(void *c) { (void)c; mem_rescue_give(); bigbuf_trim_all(); }
static void bands_tick(lv_timer_t *t)   // LVGL's task (display lock held)
{
    (void)t;
    bool shows = false;
    for (int i = 0; i < CHAT_BANDS_VIEWS && !shows; i++) shows = s_bands_view[i] && bands_view_shows(s_bands_view[i]);
    uint32_t now = bands_ms();
    if (shows) s_bands_wanted_ms = now;
    if (!chat_bands_should_free(ui_backdrop_ready(&s_chat_bd), shows, now, s_bands_wanted_ms)) return;
    ui_backdrop_free(&s_chat_bd);
    use_log("chat bands: freed (%u KB back; PSRAM largest %u KB)", (unsigned)(ui_backdrop_bytes(466) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
// Display lock held. Before anything else at an open of a view that draws them; true: they're made
bool nav_chat_bands_take(void)
{
    s_bands_wanted_ms = bands_ms();
    if (!s_bands_tick) s_bands_tick = lv_timer_create(bands_tick, CHAT_BANDS_TICK_MS, NULL);
    int64_t t0 = esp_timer_get_time();
    chat_bands_ops_t o = { cb_ready, cb_set, cb_rescue, live_busy(), &s_chat_bd };
    int r = chat_bands_take(&o);
    if (r == CB_HELD) return true;
    s_bands_flat = r == CB_FLAT;
    if (r == CB_FLAT) {
        use_log("chat bands: flat fallback (largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return false;
    }
    use_log("chat bands: taken %d ms%s", (int)((esp_timer_get_time() - t0) / 1000), r == CB_TAKEN_RESCUED ? " (after the rescue)" : "");
    return true;
}
// The finger lands on home: the gradient is made now (15-17 ms), not in the drawer's, Alerts' or Messages' first frame
// (45f6e8dd made it there). A press that opens nothing gives it back at the tick 1-2 s later. None in a call or one
// starting: that room is the call's
static void bands_early(void)
{
    if (ui_backdrop_ready(&s_chat_bd) || live_busy() || talk_busy()) return;
    if (nav_chat_bands_take()) s_bands_wanted_ms -= CHAT_BANDS_GRACE_MS - CHAT_BANDS_TICK_MS;
}
static void chat_backdrop(bool opening)
{
    if (!s_chat_bg) return;
    // (UI v2 had Messages on plain black, as its first mock-up; 19 Dec: not black, the
    // pal's 4-colour gradient, as in Classic)
    bool ok = false, flat = false;
    if (opening) {
        ok = nav_chat_bands_take();   // taken already at the open's start (apply_sheet): nothing to do
        flat = !ok;
        ESP_LOGI("nav", "chat backdrop: %s", ok ? "purple gradient" : "flat colour (PSRAM too short for the bands)");
    }
    if (ok) {
        lv_obj_remove_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_TRANSP, 0);   // the bands cover it all: no black fill under them
    } else {
        lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN);
        if (flat) lv_obj_set_style_bg_color(s_chat_sheet, lv_color_hex(music_mix3(PUFFS_PURPLE_TL, PUFFS_PURPLE_TR, PUFFS_PURPLE_B)), 0);
        else if (s_chat_flat) lv_obj_set_style_bg_color(s_chat_sheet, lv_color_hex(CHAT_C_BG), 0);   // as it was
        s_chat_flat = flat;
        lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_COVER, 0);
        // (closed: the bands tick frees them once no view of them shows; they are small pieces, so a voice ask
        // holding PSRAM's largest piece doesn't keep them out, and the rescue comes before the flat colour)
    }
}

// (No soft fades at the top and bottom edge any more: 13 Dec, no soft fades.
// They were see-through strips mixed over the scrolling bubbles in every frame, about 3 ms.)
static void build_chat(void)
{
    // bubble text: the built-in font, falling back to Puffs' bold 22 for the
    // few glyphs it lacks (curly quotes, ellipsis, degree sign)
    s_chat_font = CHAT_FONT_BASE;
    s_chat_font.fallback = &lv_font_montserrat_22;   // symbols Inter lacks
    s_bubble_r = (lv_font_get_line_height(&s_chat_font) + 2 * CHAT_PAD_V + 1) / 2;
    make_tail(&s_tail_dsc[0], CHAT_C_YOU, false);
    make_tail(&s_tail_dsc[1], CHAT_C_PAL, true);

    // a black full-screen sheet on home that slides down from the top
    s_chat_sheet = box(s_home, 466, 466, 0, CHAT_C_BG);
    lv_obj_center(s_chat_sheet);
    lv_obj_add_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *chat = s_chat_sheet;
    s_chat_bg = ui_backdrop_create(&s_chat_bd, chat, 466);   // first child: under everything (hidden till it has colours)
    nav_chat_bands_view(s_chat_bg);   // nothing taken at boot: the bands come at an open (nav_chat_bands_take)
    lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_GESTURE_BUBBLE);

    // a scrolling column from the very top down to y = CHAT_LIST_H, above the
    // grabber. Rows are the 426 px column (x 20..446); the newest bubble's
    // bottom edge sits at y = 388.
    s_chat_list = lv_obj_create(chat);
    lv_obj_remove_style_all(s_chat_list);
    lv_obj_set_size(s_chat_list, CHAT_LIST_W, CHAT_LIST_H);
    lv_obj_set_pos(s_chat_list, 0, 0);
    lv_obj_set_style_pad_left(s_chat_list, 0, 0);   // rows are the column's width, centred (CHAT_COL_X..); the weather card spans it all
    // + room on the right for the mic badge (right edge, just under where the arc would end)
    lv_obj_set_style_pad_right(s_chat_list, 0, 0);
    lv_obj_set_flex_flow(s_chat_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_chat_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);   // rows from the top; scroll_newest pads a short chat down to the bottom
    lv_obj_set_style_pad_row(s_chat_list, 0, 0);   // gaps are per row (regroup)
    lv_obj_set_style_pad_top(s_chat_list, CHAT_PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(s_chat_list, CHAT_PAD_BOTTOM, 0);
    // dragging anywhere but the grabber scrolls the history (with momentum)
    // iOS feel: momentum that coasts a long way, and a rubber band at the ends
    lv_obj_add_flag(s_chat_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    ui_scroll_rubber(s_chat_list);   // the shared rubber band past the ends (16 Dec)
    lv_obj_remove_flag(s_chat_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(s_chat_list, LV_DIR_VER);
    ui_arcbar_attach(s_chat_list);   // the curved bar along the glass, not LVGL's straight one (22 Dec)
    lv_obj_add_event_cb(s_chat_list, chat_scroll_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(s_chat_list, chat_scroll_cb, LV_EVENT_SCROLL_BEGIN, NULL);
    lv_obj_add_event_cb(s_chat_list, chat_scroll_cb, LV_EVENT_SCROLL_END, NULL);
    ui_meas_scroll(s_chat_list, "messages scroll");   // tear meter (27 Dec)
    lv_obj_add_event_cb(s_chat_list, chat_press_cb, LV_EVENT_PRESSED, NULL);
    ui_glide_watch(s_chat_list, glide_rest);

    // no home bar or swipe-up zone at the bottom: a pull down takes Messages home, as every app (pull_down_tick, 20 Dec)

    chat_hint();
    voicechat_chat_attach(chat);   // Voice chat (beta): its mic and small pal go on this sheet
}

// A transparent row the width of the column, so each bubble can hug its side.
static void row_room_cb(lv_event_t *e) { lv_event_set_ext_draw_size(e, CHAT_TAIL_OUT); }   // LVGL draws an overflowing row's children this far out: 0 cut the tails' tips (31 Dec)
static lv_obj_t *chat_row(int kind)
{
    lv_obj_t *row = lv_obj_create(s_chat_list);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // the tail pokes out past the column
    lv_obj_set_size(row, kind == KIND_CARD ? CHAT_LIST_W : CHAT_COL_W - CHAT_MIC_ROOM, LV_SIZE_CONTENT);
    lv_obj_set_user_data(row, (void *)(intptr_t)kind);
    lv_obj_add_event_cb(row, row_room_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    lv_obj_refresh_ext_draw_size(row);
    if (s_wait_clip) {   // a drawing on its way stays the newest: its row under this one
        lv_obj_t *wr = lv_obj_get_parent(lv_obj_get_parent(s_wait_clip));
        if (wr && wr != row && lv_obj_get_parent(wr) == s_chat_list) lv_obj_move_to_index(wr, -1);
    }
    return row;
}
// An answer's card in its row (KIND_CARD): Music's as it is; the weather card is a message bubble like the drawings
// (22 Dec): a text bubble's widest and corners, at the column
_Static_assert(MEDIA_BUBBLE_W == CHAT_BUBBLE_MAX, "the weather card is a text bubble at its widest");
_Static_assert(GALLERY_MINE_UP == CHAT_TAIL_UP && MEDIA_BUBBLE_TAIL == CHAT_TAIL_OUT, "a picture's tail is a text bubble's");
// A card has no tail (31 Dec): four round corners, whichever card it is. The tail is a text bubble's and a picture's
static lv_obj_t *chat_card_create(lv_obj_t *row, const char *json)
{
    if (music_card_json(json)) return music_card_create(row, json);
    lv_obj_t *card = event_is_json(json) ? event_card_create(row, json)               // a long event of the calendar's (place_card.c)
                   : place_is_json(json) ? place_card_create(row, json, s_bubble_r)   // a place, white
                                         : weather_card_create(row, json, s_bubble_r);
    if (card) lv_obj_set_x(card, CHAT_COL_X);
    return card;
}

// One small centred timestamp opens each conversation ("Today 9:41 PM").
static void maybe_timestamp(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    bool fresh = s_last_msg_ms == 0 || now - s_last_msg_ms > CHAT_CONV_GAP_MS;
    s_last_msg_ms = now;
    uint32_t n = lv_obj_get_child_count(s_chat_list);
    if (!fresh || (n && kind_of(lv_obj_get_child(s_chat_list, n - 1)) == KIND_TIME)) return;
    char t[24] = "Today";
    time_t wall = time(NULL);
    if (wall > 1735689600) {   // after 2025: the clock has been set
        struct tm tm;
        localtime_r(&wall, &tm);
        int h = tm.tm_hour % 12;
        snprintf(t, sizeof(t), "Today %d:%02d %s", h ? h : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
    }
    lv_obj_t *row = chat_row(KIND_TIME);
    lv_obj_t *l = label(row, CHAT_FONT_STAMP, CHAT_C_STAMP, t);
    ui_backdrop_text_shadow(l);   // text straight on the gradient (13 Dec)
    lv_obj_set_width(l, LV_PCT(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

// A bubble at the bottom of the chat; returns its label. Yours: right, blue.
// The pal's: left, dark grey. Each has its tail, shown when it ends a run.
static lv_obj_t *bubble(const char *text, bool you)
{
    text += strspn(text, " \n");   // a talk's words come with a space before the first: no dent in the first line (31 Dec)
    lv_obj_t *row = chat_row(you ? KIND_YOU : KIND_PAL);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, you ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_t *b = box(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, s_bubble_r, you ? CHAT_C_YOU : CHAT_C_PAL);
    lv_obj_set_style_max_width(b, CHAT_BUBBLE_MAX, 0);
    lv_obj_set_style_pad_hor(b, CHAT_PAD_H, 0);
    lv_obj_set_style_pad_ver(b, CHAT_PAD_V, 0);
    lv_obj_t *l = label(b, &s_chat_font, you ? CHAT_C_YOU_INK : CHAT_C_PAL_INK, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_line_space(l, CHAT_LINE_GAP, 0);
    lv_obj_set_width(l, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(l, CHAT_BUBBLE_MAX - 2 * CHAT_PAD_H, 0);

    lv_image_dsc_t *td = &s_tail_dsc[you ? 0 : 1];
    if (td->data) {
        lv_obj_t *tail = lv_image_create(row);
        lv_obj_remove_flag(tail, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(tail, LV_OBJ_FLAG_FLOATING);   // outside the row's flex
        lv_image_set_src(tail, td);
        if (you) lv_obj_align(tail, LV_ALIGN_BOTTOM_RIGHT, CHAT_TAIL_OUT, 0);
        else lv_obj_align(tail, LV_ALIGN_BOTTOM_LEFT, -CHAT_TAIL_OUT, 0);   // flush with the bubble's side (an inset left a dark curl, 10 Dec)
        lv_obj_move_to_index(tail, 0);   // behind the bubble: it never covers the text
        tail_join(b, tail);              // (see-through while you speak: live_look)
    }
    s_last_msg_ms = esp_timer_get_time() / 1000;
    regroup();
    return l;
}

// Puffs' words in its bubble (22 Dec: a recipe is laid out as ingredients and steps).
// Plain talk stays one label, as ever, with any stray ** or # taken out. A list (chat_fmt_logic.h)
// keeps its first plain lines in that label and lays each line after them out under it: a heading in semibold, a
// bullet or a step's number in its own column with the words hanging after it, FMT_GAP between sections. The lines
// are made once and only their words change as more types out (a few labels a bubble). Display lock held
#define FMT_LINES  24                 // more lines go on in the last one
#define FMT_GAP    6                  // px between sections
#define FMT_DOT_W  26                 // the bullet's column
#define FMT_NUM_W  34                 // a step number's ("9."); FMT_NUM_W2 once a step reaches 10
#define FMT_NUM_W2 46
#define FMT_TAG    0x464D00           // user_data on a line made here, with its kind in the low byte
static EXT_RAM_BSS_ATTR char s_fmt_buf[3200 + FMT_LINES + 1];   // a show_text list is at most 3000 (live.c)
static EXT_RAM_BSS_ATTR cf_line_t s_fmt_lines[FMT_LINES];
static bool fmt_ours(lv_obj_t *o) { return ((uintptr_t)lv_obj_get_user_data(o) & ~0xFFu) == FMT_TAG; }
static void fmt_trim(lv_obj_t *b, uint32_t from)   // the bubble's lines from child `from` on go
{
    for (int32_t i = (int32_t)lv_obj_get_child_count(b) - 1; i >= (int32_t)from; i--) {
        lv_obj_t *o = lv_obj_get_child(b, i);
        if (fmt_ours(o)) lv_obj_delete(o);
    }
}
static void fmt_set(lv_obj_t *l, const char *t) { if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }
static lv_obj_t *fmt_words(lv_obj_t *parent, const lv_font_t *f, lv_color_t c, int maxw)
{
    lv_obj_t *w = lv_label_create(parent);
    lv_obj_remove_flag(w, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(w, f, 0);
    lv_obj_set_style_text_color(w, c, 0);
    lv_obj_set_style_text_line_space(w, CHAT_LINE_GAP, 0);
    lv_label_set_long_mode(w, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(w, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(w, maxw, 0);
    lv_label_set_text(w, "");
    return w;
}
static void pal_text(lv_obj_t *l, const char *text)
{
    text += strspn(text, " \n");   // (as bubble)
    lv_obj_t *b = lv_obj_get_parent(l);
    size_t n = cf_parse(text, s_fmt_buf, sizeof(s_fmt_buf), s_fmt_lines, FMT_LINES);
    uint32_t base = lv_obj_get_index(l) + 1;   // the lines go after the label (the typing dots, if still there, before)
    if (!cf_structured(s_fmt_lines, n)) {
        fmt_trim(b, base);
        if (strlen(text) < sizeof(s_fmt_buf)) {
            strcpy(s_fmt_buf, text);
            cf_strip(s_fmt_buf);
            for (size_t e = strlen(s_fmt_buf); e && strchr(" \n\r\t", s_fmt_buf[e - 1]);) s_fmt_buf[--e] = 0;   // no empty lines under the words (31 Dec; only as shown: more may come after them)
            text = s_fmt_buf;
        }
        lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);   // ("Good news:" was a heading until the rest of its line came)
        fmt_set(l, text);
        return;
    }
    if (lv_obj_get_style_flex_flow(b, 0) != LV_FLEX_FLOW_COLUMN) lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    size_t lead = 0;
    while (lead < n && s_fmt_lines[lead].kind == CF_PLAIN) lead++;
    for (size_t i = 0; i + 1 < lead; i++) s_fmt_buf[s_fmt_lines[i].at + s_fmt_lines[i].len] = '\n';   // (they sit end to end)
    fmt_set(l, lead ? s_fmt_buf + s_fmt_lines[0].at : "");
    if (!lead != lv_obj_has_flag(l, LV_OBJ_FLAG_HIDDEN)) {
        if (lead) lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
    lv_color_t ink = lv_obj_get_style_text_color(l, 0);
    const int maxw = CHAT_BUBBLE_MAX - 2 * CHAT_PAD_H;
    int num_w = FMT_NUM_W;
    for (size_t i = lead; i < n; i++)
        if (s_fmt_lines[i].kind == CF_NUM && strlen(s_fmt_lines[i].mark) > 2) num_w = FMT_NUM_W2;
    for (size_t i = lead; i < n; i++) {
        const cf_line_t *L = &s_fmt_lines[i];
        const char *words = s_fmt_buf + L->at;
        uint32_t at = base + (uint32_t)(i - lead);
        lv_obj_t *o = at < lv_obj_get_child_count(b) ? lv_obj_get_child(b, (int32_t)at) : NULL;
        if (o && (uintptr_t)lv_obj_get_user_data(o) != (FMT_TAG | L->kind)) { fmt_trim(b, at); o = NULL; }
        bool item = L->kind == CF_BULLET || L->kind == CF_NUM;
        int mark_w = L->kind == CF_NUM ? num_w : FMT_DOT_W;
        if (!o) {
            if (item) {   // [mark][words], the words wrapping under themselves, not under the mark
                o = lv_obj_create(b);
                lv_obj_remove_style_all(o);
                lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
                lv_obj_t *m = fmt_words(o, &s_chat_font, ink, mark_w);
                lv_obj_set_width(m, mark_w);
                fmt_words(o, &s_chat_font, ink, maxw - mark_w);
            } else {
                o = fmt_words(b, L->kind == CF_HEAD ? &inter_semibold_26 : &s_chat_font, ink, maxw);
            }
            lv_obj_set_user_data(o, (void *)(uintptr_t)(FMT_TAG | L->kind));
            uint8_t prev = i ? s_fmt_lines[i - 1].kind : CF_HEAD;
            bool was_item = prev == CF_BULLET || prev == CF_NUM;
            bool gap = i && (L->kind == CF_HEAD || (item && prev == CF_PLAIN) || (L->kind == CF_PLAIN && was_item));
            if (gap) lv_obj_set_style_margin_top(o, FMT_GAP, 0);
        }
        if (item) {
            lv_obj_t *m = lv_obj_get_child(o, 0), *w = lv_obj_get_child(o, 1);
            if (lv_obj_get_width(m) != mark_w && L->kind == CF_NUM) {   // step 10 came: every number's column widens
                lv_obj_set_width(m, mark_w);
                lv_obj_set_style_max_width(w, maxw - mark_w, 0);
            }
            fmt_set(m, L->mark);
            fmt_set(w, words);
        } else {
            fmt_set(o, words);
        }
    }
    fmt_trim(b, base + (uint32_t)(n - lead));
}

static void row_delete(lv_obj_t *lbl)
{
    if (lbl) lv_obj_delete(lv_obj_get_parent(lv_obj_get_parent(lbl)));   // label -> bubble -> row
}

// Apple's typing indicator: three grey dots in the pal's bubble, bouncing one
// after another, until the first words of the answer replace them.
static void dot_exec(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static lv_obj_t *typing_dots_c(lv_obj_t *bub, uint32_t color, bool inset);
static lv_obj_t *typing_dots(lv_obj_t *bub) { return typing_dots_c(bub, CHAT_C_DOTS, true); }
static lv_obj_t *typing_dots_c(lv_obj_t *bub, uint32_t color, bool inset)
{
    const int d = 11, gap = 7;   // the mockup's typing bubble (iOS redesign 05)
    lv_obj_t *c = lv_obj_create(bub);
    lv_obj_remove_style_all(c);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(c, 3 * d + 2 * gap, lv_font_get_line_height(&s_chat_font));
    if (inset) lv_obj_set_style_margin_left(c, 5, 0);   // 5 px in from the round edge
    for (int i = 0; i < 3; i++) {
        lv_obj_t *dot = box(c, d, d, LV_RADIUS_CIRCLE, color);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, i * (d + gap), 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, dot);
        lv_anim_set_exec_cb(&a, dot_exec);
        lv_anim_set_values(&a, 0, -5);
        lv_anim_set_duration(&a, 300);
        lv_anim_set_reverse_duration(&a, 300);
        lv_anim_set_repeat_delay(&a, 600);
        lv_anim_set_delay(&a, i * 150);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_start(&a);
    }
    return c;
}

// One ask in the chat: your bubble appears as soon as you start talking and
// fills in with rough captions; when the Mac has the real transcript the
// pal's bubble appears and types itself out a few words at a time, in step
// with the voice (each spoken sentence arrives with how long it plays).
static lv_obj_t *s_you;                  // your bubble's label during an ask
static lv_obj_t *s_you_dots;             // your blue typing bubble's dots, until your words arrive (9 Dec)
// Your words look like a weather ask (weather_turn_ask): Puffs' words are held back CHAT_WEATHER_HOLD_MS from when its
// reply starts, so a weather card arriving within it shows alone and no words ever flash before it (22 Dec). No card
// by then: the words type out as ever, catching up. Cleared when the next turn starts.
#define CHAT_WEATHER_HOLD_MS 300
static bool s_weather_ask;
static int64_t s_reply_ms;               // when this turn's reply bubble started
// Your turn in a call as a voice message: the row waiting for its words. Its wave is
// s_you_dots while it waits (voicechat_wave_bubble; the typing dots without the memory); your words replace it, fading
// in (voicechat_words_in). Made by nav_chat_live_wave (live_chat.c, live_wave_step).
static lv_obj_t *s_test_wave_row;   // nav_show "livewave": the screen pass's voice message, never a real one
static lv_obj_t *s_wave_you;
// Talking from home (27 Dec; talk_home_logic.h): a press on home keeps home and the glass bar with its
// waveform; Messages opens on your first recognized words (or Puffs' first), and your words go into your blue bubble a
// group of 1-3 at a time, one tick per group. s_tw_target: your newest words, the bubble catching up (PSRAM)
static void reply_arrived(void);
static void follow(void);
static bool s_tw_wait;     // this turn came from home: Messages opens on its first words, not before
static bool s_tw_quiet;    // the show command's turn ("talkdemo"): no buzz
static EXT_RAM_BSS_ATTR char s_tw_target[640];
static int64_t s_tw_group_ms, s_tw_target_ms;   // the last group; when the newest words came
static struct { int64_t t0, words_ms, open_ms; unsigned groups, ticks; bool on; } s_tw;
static void you_set(const char *text)    // your words replace the dots
{
    if (!s_you) return;
    s_weather_ask = weather_turn_ask(text);
    bool first = s_you_dots != NULL;
    bool waved = s_wave_you && s_you == s_wave_you && s_you_dots;
    if (s_you == s_wave_you) s_wave_you = NULL;   // it has its words: an ordinary row from here on
    if (s_you_dots) { lv_obj_delete(s_you_dots); s_you_dots = NULL; }
    if (waved) voicechat_words_in(s_you);   // over the voice message, as the bubble grows to them
    lv_obj_remove_flag(s_you, LV_OBJ_FLAG_HIDDEN);
    const char *cur = lv_label_get_text(s_you);
    int was = first ? 0 : ui_text_words(cur);
    if (!strcmp(cur, text)) return;
    size_t cn = strlen(cur);
    // more of the same: only the new words go in (27 Dec), the rest of the bubble as it was
    if (cn && !strncmp(cur, text, cn)) lv_label_ins_text(s_you, LV_LABEL_POS_LAST, text + cn);
    else lv_label_set_text(s_you, text);
    if (s_tw_quiet) return;   // the show command: never a buzz
    // your words as they fill in (18 Dec): the shared tick
    if (ui_micro_text_shown(text, &was, true) && s_tw.on) s_tw.ticks++;
}
static void you_typing(void)             // your bubble as the blue typing bubble: white dots
{
    s_tw_target[0] = 0;
    s_you = bubble("", true);
    lv_obj_add_flag(s_you, LV_OBJ_FLAG_HIDDEN);
    s_you_dots = typing_dots_c(lv_obj_get_parent(s_you), 0xFFFFFF, false);
}
// Your words a group at a time (display lock held). The bubble shows a run of whole words of s_tw_target; each nav tick
// (100 ms) adds the next group when tw_group_words says (TW_GROUP_MS apart, within TW_BEHIND_MS of the finished text)
static const char *you_shown(void) { return s_you_dots ? "" : lv_label_get_text(s_you); }
static void you_pace_step(void)
{
    if (!s_you || !s_tw_target[0] || !lv_obj_is_valid(s_you)) return;
    const char *cur = you_shown();
    size_t cn = strlen(cur);
    if (strncmp(cur, s_tw_target, cn) || !s_tw_target[cn]) return;   // (caught up, or set another way since)
    int64_t now = esp_timer_get_time() / 1000;
    // the first words come at once (no empty bubble waiting); then a group every TW_GROUP_MS
    int n = tw_group_words(tw_count_words(s_tw_target, cn), cn ? now - s_tw_group_ms : TW_GROUP_MS, now - s_tw_target_ms);
    if (!n) return;
    size_t end = tw_words_end(s_tw_target, cn, n);
    char keep = s_tw_target[end];
    s_tw_target[end] = 0;
    you_set(s_tw_target);
    s_tw_target[end] = keep;
    s_tw_group_ms = now;
    if (s_tw.on) s_tw.groups++;
    follow();
}
static void you_pace(const char *text)   // your newest words: the bubble catches up a group at a time
{
    if (!s_you || !text) return;
    if (s_tw.on && !s_tw.words_ms && tw_has_words(text)) s_tw.words_ms = esp_timer_get_time() / 1000;
    if (strcmp(s_tw_target, text)) s_tw_target_ms = esp_timer_get_time() / 1000;
    snprintf(s_tw_target, sizeof(s_tw_target), "%s", text);
    const char *cur = you_shown();
    size_t keep = tw_common(cur, s_tw_target);
    if (keep < strlen(cur)) {   // the recognizer changed its mind: back to the words both agree on (at least one), no tick
        if (!keep) keep = tw_words_end(s_tw_target, 0, 1);
        char c = s_tw_target[keep];
        s_tw_target[keep] = 0;
        lv_label_set_text(s_you, s_tw_target);
        s_tw_target[keep] = c;
    }
    you_pace_step();
}
static void you_pace_flush(void)   // Puffs answers, Stop, the turn or the call ends: all your words now
{
    if (s_you && s_tw_target[0] && lv_obj_is_valid(s_you) && strcmp(you_shown(), s_tw_target)) {
        you_set(s_tw_target);
        if (s_tw.on) s_tw.groups++;
    }
    s_tw_target[0] = 0;
}
static lv_obj_t *s_live;                 // label of the newest reply (may still be typing)
static lv_obj_t *s_live_dots;            // the typing indicator in s_live's bubble, until words arrive
static enum { TURN_NONE, TURN_LISTENING, TURN_REPLYING } s_turn;
static char s_live_text[640];
static size_t s_live_len, s_live_shown;
static float s_live_rate, s_live_carry;  // characters per nav_tick (100 ms)
// This turn's answer is a weather card (22 Dec):
// Puffs still speaks, but its words are never typed into a bubble and never tick.
// Set by nav_chat_weather, in a call and in an ask; cleared when the next turn starts.
static bool s_said_by_card;
// its words are shown too, before and under it (a weather card stands in for them; 31 Dec: a place's took them off the screen)
static bool card_with_words(const char *json) { return music_card_json(json) || place_is_json(json); }

// --------------------------------------------------------- chat history
//
// Each finished exchange is appended to the card, so the chat survives a
// restart: "T <unix time>", "Y <your words>", "C <the answer>", one per line
// (newlines inside a message stored as \n). On the first open after boot the
// newest CHAT_MAX exchanges are put back. The file is cut back to its newest
// part when it passes 64 KB.
#define CHAT_FILE  STORAGE_ROOT "/puffs/chat.txt"
#define CHAT_KEEP  (64 * 1024)
#define CHAT_TAIL  (12 * 1024)

static void chat_put_line(FILE *f, char kind, const char *text)
{
    fputc(kind, f);
    fputc(' ', f);
    for (const char *c = text; *c; c++) {
        if (*c == '\n') fputs("\\n", f);
        else if (*c == '\\') fputs("\\\\", f);
        else if (*c != '\r') fputc(*c, f);
    }
    fputc('\n', f);
}

static bool s_card_preview;   // (defined below)
static void notes_flush(void);
static bool s_card_json_first;
static char *s_card_json;   // this answer's weather card, saved with it ("W <json>")
static EXT_RAM_BSS_ATTR char s_card_line[64];   // the short line put before a place's card, saved with it ("L <line>", 31 Dec)

static bool s_from_talk;   // the exchange being saved is a talk's: marked "G", and only those begin the next talk (earlier_logic.h, 31 Dec)
static void chat_save(const char *you, const char *claude)
{
    if (!storage_ready() || !you || !claude || !*claude || test_no_history()) return;
    FILE *f = fopen(CHAT_FILE, "a");
    if (!f) return;
    fprintf(f, "T %lld\n", (long long)time(NULL));
    chat_put_line(f, 'Y', you);
    if (s_from_talk) fputs("G\n", f);   // (older builds skip it)
    if (s_card_json && s_card_line[0] && card_with_words(s_card_json)) chat_put_line(f, 'L', s_card_line);   // (older builds skip it)
    if (s_card_json && s_card_json_first) chat_put_line(f, 'W', s_card_json);   // (it came before the answer)
    chat_put_line(f, 'C', claude);
    if (s_card_json && !s_card_json_first) chat_put_line(f, 'W', s_card_json);   // after a reboot it comes back as the card
    fclose(f);
    free(s_card_json);
    s_card_json = NULL;
    s_card_line[0] = 0;
}

static void chat_unescape(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '\\' && r[1]) { r++; *w++ = *r == 'n' ? '\n' : *r; }
        else *w++ = *r;
    }
    *w = 0;
}

static void stamp_text(time_t t, char *out, size_t n)
{
    if (t < 1735689600) { snprintf(out, n, "Earlier"); return; }
    struct tm tm, today;
    time_t now = time(NULL);
    localtime_r(&t, &tm);
    localtime_r(&now, &today);
    int h = tm.tm_hour % 12;
    char hm[24];
    snprintf(hm, sizeof(hm), "%d:%02d %s", h ? h : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
    int days = (int)((now - t) / 86400);
    static const char *wd[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    if (tm.tm_yday == today.tm_yday && tm.tm_year == today.tm_year) snprintf(out, n, "Today %s", hm);
    else if (days < 2 && (today.tm_yday - tm.tm_yday == 1 || (today.tm_yday == 0 && days < 2))) snprintf(out, n, "Yesterday %s", hm);
    else if (days < 7) snprintf(out, n, "%s %s", wd[tm.tm_wday], hm);
    else snprintf(out, n, "%d/%d/%02d %s", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100, hm);
}

// Last rows first (27 Dec: the first open read the whole history and made all 49 rows mid-slide: rows at 733 ms,
// 10.9 fps). At boot only the newest CHAT_FIRST_EX exchanges' words are read from the file's end (s_ct, a few KB of
// text, no rows). The first open makes just those, a screenful; once the sheet has settled the older ones are read
// and put above them a few rows a tick (chat_fill_tick), never under a finger, the rows on screen kept where they are.
#define CHAT_FIRST_EX   3                // exchanges made at the open: the newest, about a screenful (6 bubbles)
#define CHAT_TAIL_TEXT  (6 * 1024)       // the file's end read at boot for them
#define CHAT_TEXT_MS    8000             // ...this long after nav_init (the card mounted)
#define CHAT_FILL_ROWS  4                // older rows added a tick
#define CHAT_FILL_MS    16
#define CHAT_EX_SCAN    64               // exchange starts looked at in one read

// One exchange of the file, its strings in the buffer it was read into (cut and unescaped in place)
typedef struct { time_t t; char *you, *claude, *card; long at; bool card_first; char *line; } chat_ex_t;   // at: its "T " line, from buf's start; line: the one before the card

// The exchanges in buf (n bytes, NUL after them), oldest first, the newest `max` of them (max <= CHAT_EX_SCAN).
// cut: buf starts mid-file, so its first exchange may be cut short and is skipped. Pure C (tests/host).
static int chat_parse(char *buf, size_t n, bool cut, chat_ex_t *out, int max)
{
    char *ex[CHAT_EX_SCAN];
    int nex = 0;
    bool rolled = false;   // more than CHAT_EX_SCAN: the first (maybe cut) is already gone
    for (char *p = buf; p && *p; ) {
        if (p[0] == 'T' && p[1] == ' ' && (p == buf || p[-1] == '\n')) {
            if (nex < CHAT_EX_SCAN) ex[nex++] = p;
            else { memmove(ex, ex + 1, sizeof(ex[0]) * (CHAT_EX_SCAN - 1)); ex[CHAT_EX_SCAN - 1] = p; rolled = true; }
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    int first = cut && !rolled && nex ? 1 : 0;
    int got = 0;
    for (int i = first; i < nex; i++) {
        char *end = i + 1 < nex ? ex[i + 1] : buf + n;
        if (end > buf && end[-1] == '\n') end[-1] = 0;   // cut at the newline before the next exchange
        chat_ex_t e = { (time_t)strtoll(ex[i] + 2, NULL, 10), NULL, NULL, NULL, (long)(ex[i] - buf) };
        for (char *line = ex[i]; line && line < end; ) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = 0;
            if (line[0] == 'Y' && line[1] == ' ') e.you = line + 2;
            if (line[0] == 'C' && line[1] == ' ') e.claude = line + 2;
            if (line[0] == 'L' && line[1] == ' ') e.line = line + 2;
            if (line[0] == 'W' && line[1] == ' ') { e.card = line + 2; e.card_first = !e.claude; }
            line = nl ? nl + 1 : NULL;
        }
        if (!e.you || !e.claude) continue;
        chat_unescape(e.you);
        chat_unescape(e.claude);
        if (e.card) chat_unescape(e.card);
        if (e.line) chat_unescape(e.line);
        if (max <= 0) continue;
        if (got == max) { memmove(out, out + 1, sizeof(out[0]) * (max - 1)); got--; }
        out[got++] = e;
    }
    return got;
}

// the newest exchanges' words, read at boot (no rows, no pictures): one PSRAM block for their strings
static struct {
    char *mem;
    chat_ex_t ex[CHAT_FIRST_EX];
    int n;
    long from;   // the file offset of the oldest one's "T " line: the older ones are before it
    long size;   // the file's size then (another size at the open: read again there)
} s_ct;
// the older exchanges, added above them after the open
static EXT_RAM_BSS_ATTR chat_ex_t s_cf_ex[CHAT_MAX];   // (PSRAM: ~1 KB less internal RAM)
static struct {
    char *buf;            // the file's part before them (PSRAM); s_cf_ex's strings point into it
    int n;                // s_cf_ex[0..n-1] still to add, oldest first (added from n-1 down)
    long end;             // where that part ends in the file
    time_t top_t;         // the time of the exchange at the top of the list now
    bool pending, read;   // older ones to add; the part read
    lv_timer_t *timer;
    int64_t t0;           // first armed, for the log line
    int added, ticks;
} s_cf;

static void chat_text_free(void)
{
    heap_caps_free(s_ct.mem);
    s_ct.mem = NULL;
    s_ct.n = 0;
}

// The file past CHAT_KEEP: cut back to its newest CHAT_TAIL, from an exchange's start
static void chat_trim(void)
{
    FILE *f = fopen(CHAT_FILE, "r");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    char *buf = size > CHAT_TAIL ? heap_caps_malloc(CHAT_TAIL + 1, MALLOC_CAP_SPIRAM) : NULL;
    if (!buf) { fclose(f); return; }
    fseek(f, size - CHAT_TAIL, SEEK_SET);
    size_t n = fread(buf, 1, CHAT_TAIL, f);
    fclose(f);
    buf[n] = 0;
    char *start = strstr(buf, "\nT ");
    FILE *w = start ? fopen(CHAT_FILE ".new", "w") : NULL;
    if (w) {
        fputs(start + 1, w);
        fclose(w);
        remove(CHAT_FILE ".old");
        rename(CHAT_FILE, CHAT_FILE ".old");
        if (rename(CHAT_FILE ".new", CHAT_FILE) == 0) remove(CHAT_FILE ".old");
    }
    heap_caps_free(buf);
}

// At boot (CHAT_TEXT_MS after nav_init): the newest exchanges' words into s_ct. Text only: a few KB.
static void chat_text_read(void)
{
    int64_t t0 = esp_timer_get_time();
    struct stat st;
    if (stat(CHAT_FILE, &st) != 0) return;   // no history: the open shows the hint
    if (st.st_size > CHAT_KEEP) {
        chat_trim();
        if (stat(CHAT_FILE, &st) != 0) return;
    }
    long size = st.st_size;
    long from = size > CHAT_TAIL_TEXT ? size - CHAT_TAIL_TEXT : 0;
    FILE *f = fopen(CHAT_FILE, "r");
    if (!f) return;
    char *buf = heap_caps_malloc(CHAT_TAIL_TEXT + 1, MALLOC_CAP_SPIRAM);
    if (!buf) { fclose(f); return; }
    fseek(f, from, SEEK_SET);
    size_t n = fread(buf, 1, (size_t)(size - from), f);
    fclose(f);
    buf[n] = 0;
    chat_ex_t ex[CHAT_FIRST_EX];
    int k = chat_parse(buf, n, from > 0, ex, CHAT_FIRST_EX);
    size_t need = 0;
    for (int i = 0; i < k; i++) need += strlen(ex[i].you) + 1 + strlen(ex[i].claude) + 1 + (ex[i].card ? strlen(ex[i].card) + 1 : 0) + (ex[i].line ? strlen(ex[i].line) + 1 : 0);
    char *mem = k ? heap_caps_malloc(need, MALLOC_CAP_SPIRAM) : NULL;
    if (mem) {
        char *w = mem;
        for (int i = 0; i < k; i++) {
            char **s[4] = { &ex[i].you, &ex[i].claude, &ex[i].card, &ex[i].line };
            for (int j = 0; j < 4; j++) {
                if (!*s[j]) continue;
                size_t l = strlen(*s[j]) + 1;
                memcpy(w, *s[j], l);
                *s[j] = w;
                w += l;
            }
            s_ct.ex[i] = ex[i];
        }
        s_ct.mem = mem;
        s_ct.n = k;
        s_ct.from = from + ex[0].at;
        s_ct.size = size;
    }
    heap_caps_free(buf);
    ESP_LOGI("nav", "chat: the newest %d exchanges' text read (%u B, %d ms)", mem ? k : 0, (unsigned)need,
             (int)((esp_timer_get_time() - t0) / 1000));
}
static void chat_text_boot(lv_timer_t *t)
{
    (void)t;
    static int tries;
    if (s_chat_restored || s_ct.n || test_no_history()) return;
    if (!storage_ready()) {   // not mounted yet: a few more tries
        if (++tries < 6) lv_timer_set_repeat_count(lv_timer_create(chat_text_boot, 5000, NULL), 1);
        return;
    }
    chat_text_read();
}

// One exchange's rows at the end of the list (a timestamp first if stamp); returns how many, put in rows (5 at most)
static int chat_ex_rows(const chat_ex_t *e, bool stamp, lv_obj_t **rows)
{
    int k = 0;
    if (stamp) {
        char st[48];
        stamp_text(e->t, st, sizeof(st));
        lv_obj_t *row = chat_row(KIND_TIME);
        lv_obj_t *l = label(row, CHAT_FONT_STAMP, CHAT_C_STAMP, st);
        ui_backdrop_text_shadow(l);   // text straight on the gradient (13 Dec)
        lv_obj_set_width(l, LV_PCT(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        rows[k++] = row;
    }
    rows[k++] = lv_obj_get_parent(lv_obj_get_parent(bubble(e->you, true)));
    lv_obj_t *crow = NULL;
    int said = -1;   // the answer's place in rows, with a card after it
    if (e->card) {   // a weather answer: the card again, as it was shown
        if (card_with_words(e->card)) {   // a place, music: under its words, as in the talk
            lv_obj_t *l = bubble("", false);
            pal_text(l, e->claude);
            said = k;
            rows[k++] = lv_obj_get_parent(lv_obj_get_parent(l));
        }
        crow = chat_row(KIND_CARD);
        if (!chat_card_create(crow, e->card)) { lv_obj_delete(crow); crow = NULL; }
        else if (e->line && said >= 0) {   // its line, just above it (never without it)
            rows[k] = lv_obj_get_parent(lv_obj_get_parent(bubble(e->line, false)));
            lv_obj_move_to_index(rows[k++], lv_obj_get_index(crow));
        }
    }
    if (!crow && e->card && card_with_words(e->card)) return k;   // (its words are in)
    if (!crow) {
        lv_obj_t *l = bubble("", false);
        pal_text(l, e->claude);
        crow = lv_obj_get_parent(lv_obj_get_parent(l));
    }
    rows[k++] = crow;
    if (e->card_first && said >= 0) {   // it was above the answer: the answer goes last
        lv_obj_t *a = rows[said];
        lv_obj_move_to_index(a, lv_obj_get_index(crow));
        for (; said < k - 1; said++) rows[said] = rows[said + 1];
        rows[k - 1] = a;
    }
    return k;
}

// The older part of the file, [end - CHAT_TAIL, end), into s_cf.buf; its newest `max` exchanges into s_cf_ex
static int chat_read_before(long end, int max)
{
    heap_caps_free(s_cf.buf);
    s_cf.buf = NULL;
    if (end <= 0 || max <= 0) return 0;
    long from = end > CHAT_TAIL ? end - CHAT_TAIL : 0;
    FILE *f = fopen(CHAT_FILE, "r");
    if (!f) return 0;
    char *buf = heap_caps_malloc((size_t)(end - from) + 1, MALLOC_CAP_SPIRAM);
    if (!buf) { fclose(f); return 0; }
    fseek(f, from, SEEK_SET);
    size_t n = fread(buf, 1, (size_t)(end - from), f);
    fclose(f);
    buf[n] = 0;
    s_cf.buf = buf;
    return chat_parse(buf, n, from > 0, s_cf_ex, max < CHAT_MAX ? max : CHAT_MAX);
}

// No more older rows (all in, the list full, a close of the history): the timer and the part read go, once
static void chat_fill_done(void)
{
    if (s_cf.timer) { lv_timer_delete(s_cf.timer); s_cf.timer = NULL; }
    if (s_cf.pending && s_cf.t0)
        use_log("messages: %d older exchanges added after the open, %d ms, %d ticks, %d rows in all", s_cf.added,
                (int)((esp_timer_get_time() - s_cf.t0) / 1000), s_cf.ticks, s_chat_list ? (int)lv_obj_get_child_count(s_chat_list) : 0);
    s_cf.pending = false;
    heap_caps_free(s_cf.buf);
    s_cf.buf = NULL;
    s_cf.n = 0;
}
// Older exchanges above the top one, rows up to budget; what's on screen stays where it is
static void chat_fill_some(int budget)
{
    lv_obj_t *anchor = NULL;   // the first row that stays (not the top timestamp, which may go)
    uint32_t nc = lv_obj_get_child_count(s_chat_list);
    for (uint32_t i = 0; i < nc && !anchor; i++)
        if (kind_of(lv_obj_get_child(s_chat_list, i)) != KIND_TIME) anchor = lv_obj_get_child(s_chat_list, i);
    if (!anchor) { chat_fill_done(); return; }
    lv_obj_update_layout(s_chat_list);
    lv_area_t a0, a1;
    lv_obj_get_coords(anchor, &a0);
    int64_t last_msg = s_last_msg_ms;   // (bubble() sets it: these are old)
    int made = 0;
    while (s_cf.n > 0 && made < budget && s_chat_count < CHAT_MAX) {
        const chat_ex_t *e = &s_cf_ex[--s_cf.n];
        lv_obj_t *top = lv_obj_get_child(s_chat_list, 0);
        if (kind_of(top) == KIND_TIME && s_cf.top_t - e->t <= CHAT_CONV_GAP_MS / 1000) lv_obj_delete(top);   // one conversation: its stamp goes above this
        lv_obj_t *rows[5];
        int k = chat_ex_rows(e, true, rows);   // the top one always has its stamp
        for (int i = 0; i < k; i++) lv_obj_move_to_index(rows[i], i);
        s_cf.top_t = e->t;
        s_chat_count++;
        s_cf.added++;
        made += k;
    }
    s_last_msg_ms = last_msg;
    regroup();
    chat_pads_bottom();   // (lays the list out)
    lv_obj_update_layout(s_chat_list);
    lv_obj_get_coords(anchor, &a1);
    if (a1.y1 != a0.y1) lv_obj_scroll_by(s_chat_list, 0, -(a1.y1 - a0.y1), LV_ANIM_OFF);   // the same rows on screen
    if (!s_cf.n || s_chat_count >= CHAT_MAX) chat_fill_done();
}
static void chat_fill_read(void)
{
    s_cf.read = true;
    s_cf.n = chat_read_before(s_cf.end, CHAT_MAX - s_chat_count);
    if (!s_cf.n) chat_fill_done();
}
// Only with Messages settled fully out, nothing moving it: no finger down, no fling, no glide
static bool chat_fill_may(void)
{
    if (!chat_fully_out() || (atomic_load(&s_sheet_busy) & SB_MOVING(SHEET_CHAT)) || s_sm_which >= 0) return false;
    if (calm_rows_held(calm_call_live(live_state()), (int)lv_obj_get_scroll_top(s_chat_list))) return false;   // a call: after it, or as you scroll up to them
    if (nav_fold_settling()) return false;   // the Tell Puffs fold still landing (28 Dec)
    if (chat_finger_scroll() || ui_glide_off(s_chat_list)) return false;
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_type(i) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return false;
    return true;
}
static bool s_prac_on;                 // the talk practice has Messages to itself (nav_practice_rows)
static void chat_fill_tick(lv_timer_t *t)
{
    (void)t;
    if (s_prac_on) return;   // (the practice's Messages: only its own)
    if (!s_cf.pending) { chat_fill_done(); return; }
    if (lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN)) {   // shut mid-fill: on again at the next open (apply_sheet)
        lv_timer_delete(s_cf.timer);
        s_cf.timer = NULL;
        return;
    }
    if (!chat_fill_may()) return;
    s_cf.ticks++;
    if (!s_cf.read) { chat_fill_read(); return; }   // the SD read is this tick's work
    chat_fill_some(CHAT_FILL_ROWS);
}
static void chat_fill_arm(void)
{
    if (!s_cf.pending || s_cf.timer) return;
    if (!s_cf.t0) s_cf.t0 = esp_timer_get_time();
    s_cf.timer = lv_timer_create(chat_fill_tick, CHAT_FILL_MS, NULL);
}
// All of them now (the chatscroll test scrolls the whole history)
static void chat_fill_all(void)
{
    while (s_cf.pending) {
        if (!s_cf.read) chat_fill_read();
        else chat_fill_some(CHAT_MAX * 3);
    }
}

static void chat_restore_once(void)
{
    if (s_chat_restored || !s_chat_list || !storage_ready()) return;
    s_chat_restored = true;
    if (test_no_history() || s_chat_count) { chat_text_free(); open_log_rows(NAV_OPEN_MESSAGES); return; }   // a conversation already started this boot
    int64_t t0 = esp_timer_get_time();
    const chat_ex_t *ex = NULL;
    int n = 0;
    bool text = false;
    struct stat st;
    if (stat(CHAT_FILE, &st) != 0) chat_text_free();   // no history: the hint stays
    else if (s_ct.n && st.st_size == s_ct.size) {   // the words read at boot: the older ones after the slide
        ex = s_ct.ex;
        n = s_ct.n;
        text = true;
        s_cf.end = s_ct.from;
        s_cf.read = false;
        s_cf.pending = s_ct.from > 0;
    } else {   // none read at boot (or the file changed since): its end read now, the newest made, the rest after the slide
        chat_text_free();
        if (st.st_size > CHAT_KEEP) chat_trim();
        if (stat(CHAT_FILE, &st) == 0) {
            int all = chat_read_before(st.st_size, CHAT_MAX);
            n = all < CHAT_FIRST_EX ? all : CHAT_FIRST_EX;
            ex = s_cf_ex + (all - n);
            s_cf.n = all - n;
            s_cf.read = true;
            s_cf.pending = s_cf.n > 0;
        }
    }
    if (n) lv_obj_clean(s_chat_list);   // the "hold the button" hint
    for (int i = 0; i < n; i++) {
        lv_obj_t *rows[5];
        chat_ex_rows(&ex[i], i == 0 || ex[i].t - ex[i - 1].t > CHAT_CONV_GAP_MS / 1000, rows);
    }
    if (n) s_cf.top_t = ex[0].t;
    s_chat_count = n;
    s_last_msg_ms = 0;   // the next question opens with a fresh timestamp
    if (text) chat_text_free();   // the rows have their words
    if (!s_cf.pending) chat_fill_done();   // (the part read, if any, goes)
    if (n) {
        ESP_LOGI("nav", "chat: newest %d exchanges at the open (%s, %d ms), older ones after it: %s", n,
                 text ? "read at boot" : "read now", (int)((esp_timer_get_time() - t0) / 1000), s_cf.pending ? "yes" : "none");
        regroup();
        scroll_newest();
    }
    open_log_rows(NAV_OPEN_MESSAGES);
    chat_fill_arm();
}

static bool s_card_going;   // rows going as they should: the oldest (make_room), a replaced drawing, the practice's
static void make_room(void)
{
    chat_restore_once();
    s_card_going = true;
    if (s_chat_count == 0) {   // drop the "hold the button" hint (and any stray timestamp)
        lv_obj_clean(s_chat_list);
        s_last_msg_ms = 0;
    }
    while (s_chat_count >= CHAT_MAX) {   // keep the newest CHAT_MAX exchanges
        // the oldest exchange: your bubble and the reply under it. A timestamp
        // at the top stays unless the next exchange opens a conversation of its own.
        uint32_t at = kind_of(lv_obj_get_child(s_chat_list, 0)) == KIND_TIME ? 1 : 0;
        lv_obj_t *c;
        if ((c = lv_obj_get_child(s_chat_list, at)) && kind_of(c) == KIND_YOU) lv_obj_delete(c);
        while ((c = lv_obj_get_child(s_chat_list, at)) && (kind_of(c) == KIND_PAL || kind_of(c) == KIND_CARD || kind_of(c) == KIND_ACT || kind_of(c) == KIND_LINE || kind_of(c) == KIND_CALL)) lv_obj_delete(c);
        if (at && kind_of(lv_obj_get_child(s_chat_list, 1)) != KIND_YOU) lv_obj_delete(lv_obj_get_child(s_chat_list, 0));
        s_chat_count--;
        chat_fill_done();   // the top went: no older ones go above it now
    }
    s_card_going = false;
}

// A talk is over: the place's card it showed comes back into view whole, its top under the top fade, and stays there till the next talk (31 Dec:
// two more turns had pushed it off, and the finger that went looking for it pulled Messages down). Not under a finger
static void talk_card_back(void)
{
    lv_obj_t *row = s_talk_card;
    s_talk_card = NULL;
    if (s_card_held || !s_talk_place || !row || !lv_obj_is_valid(row)) return;   // (held: it is there)
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return;
    ui_glide_lift(s_chat_list);
    lv_obj_update_layout(s_chat_list);
    lv_area_t a, L;
    lv_obj_get_coords(row, &a);
    lv_obj_get_coords(s_chat_list, &L);
    const int down = L.y1 + CHAT_PAD_TOP_MIN - a.y1;
    if (down <= 0) return;   // in view, or they are reading older ones
    s_card_held = true;
    s_card_row = row;
    lv_obj_scroll_by_bounded(s_chat_list, 0, down, LV_ANIM_OFF);
}
static bool card_seen(void)
{
    if (!s_card_row || !lv_obj_is_valid(s_card_row)) return false;
    lv_area_t a, L;
    lv_obj_get_coords(s_card_row, &a);
    lv_obj_get_coords(s_chat_list, &L);
    return a.y2 > L.y1 + CHAT_PAD_TOP_MIN && a.y1 < L.y2 - CHAT_PAD_BOTTOM_MIN;
}
static void follow(void)
{
    if (s_card_held && !card_seen()) s_card_held = false;   // (only while it is on the glass)
    if (s_card_held) return;   // (a card shows its top)
    // follow along unless scrolled back (rows still gliding up aren't)
    if (lv_obj_get_scroll_bottom(s_chat_list) - ui_glide_off(s_chat_list) < 80) scroll_newest();
}
static void turn_newest(void)   // your new turn, a card, an answer to a turn: on to it wherever the list was, unless a finger has it
{
    s_card_held = false;
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED && lv_indev_get_scroll_obj(i) == s_chat_list) return;
    scroll_newest();
}

void nav_chat_grew(void)
{
    if (!s_live_call || s_card_held || chat_finger_scroll()) return;
    lv_obj_update_layout(s_chat_list);
    const int b = lv_obj_get_scroll_bottom(s_chat_list);
    if (b > 0 && b < 160) lv_obj_scroll_by(s_chat_list, 0, -b, LV_ANIM_OFF);
}

static int s_live_sents;   // words of the reply on screen so far (ui_micro_text_shown ticks as more show)
static void live_show(void)
{
    if (!s_live_shown) return;   // still the bouncing dots
    bool first = false;
    if (s_live_dots) {
        lv_obj_delete(s_live_dots);
        s_live_dots = NULL;
        lv_obj_remove_flag(s_live, LV_OBJ_FLAG_HIDDEN);
        first = true;
    }
    char buf[sizeof(s_live_text)];
    memcpy(buf, s_live_text, s_live_shown);
    buf[s_live_shown] = 0;
    // a tick whenever more of Puffs' words show, the same library as yours (21 Dec: a buzz with any text;
    // it was each new sentence only)
    if (first) s_live_sents = 0;
    ui_micro_text_shown(buf, &s_live_sents, true);
    pal_text(s_live, buf);
    s_last_msg_ms = esp_timer_get_time() / 1000;
    follow();
}

// Every way a turn's typing dots end goes through here (22 Dec: dots left under "Draw me a picture of the
// weather" after a call; live_row used to let go of an empty bubble without taking it out): the words so far shown at
// once, or, with none, the empty bubble taken out. Words shown (live_show), a card landing (nav_chat_weather, card_make),
// the turn ending, the call ending, or REPLY_DOTS_MAX_MS with no words. Display lock held
#define REPLY_DOTS_MAX_MS 90000
static void reply_dots_end(void)
{
    if (s_live && s_live_shown < s_live_len) { s_live_shown = s_live_len; live_show(); }
    if (s_live && !s_live_shown) row_delete(s_live);   // (the dots go with it)
    else if (s_live_dots) lv_obj_delete(s_live_dots);
    s_live = s_live_dots = NULL;
}
static void live_flush(void)
{
    if (s_live && s_live_shown < s_live_len) {
        s_live_shown = s_live_len;
        live_show();
    }
}

// The reply has arrived: if the chat is shut (asked from home), it slides
// down on the spring, opening at the newest message.
// Messages pops in (9 Dec: a pop with a bounce, more native than a
// slide): from 85 % on a springy, underdamped scale, pivot at the centre.
// The swipe-down sheet still slides when you open it by hand.
static float s_pop;
static void pop_apply(void *obj, int32_t v)
{
    // A scaled sheet renders through a full-screen layer (measured 231 ms a
    // step), so the pop is a short rise from below that overshoots and settles:
    // a plain move, ~12 ms a step.
    (void)obj;
    s_anim_steps++;
    lv_obj_set_style_translate_y(s_chat_sheet, v, 0);
}
static void pop_done(void *obj)
{
    (void)obj;
    lv_obj_set_style_translate_y(s_chat_sheet, 0, 0);
    sprites_hold(HOLD_SHEET, false);
    anim_clock_log("chat pop");
}
static void reply_arrived(void)
{
    chat_touched();
    if (s_v[SHEET_CHAT] >= 1.0f || s_drag == DRAG_CHAT || s_panel) return;
    watch_give_way("Messages opened");
    scroll_newest();
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_CHAT, 1.0f);   // in place at once, then dropped and bounced
    lv_obj_set_style_translate_y(s_chat_sheet, 90, 0);   // rises from below, as it opens (20 Dec)
    sprites_hold(HOLD_SHEET, true);
    anim_clock_start();
    gp_spring(&s_pop, pop_apply, pop_done, 90, 0, 0, 0.38f, 0.55f);
}

// your words while you speak them: 60 %, as the mock-up. By part, not as a see-through group: that draws through a layer
static void live_look(lv_obj_t *l, lv_opa_t opa)
{
    lv_obj_t *b = lv_obj_get_parent(l), *row = lv_obj_get_parent(b);
    lv_obj_set_style_bg_opa(b, opa, 0);
    lv_obj_set_style_text_opa(l, opa, 0);
    for (uint32_t i = 0; i < lv_obj_get_child_count(row); i++)
        if (lv_obj_get_child(row, i) != b) lv_obj_set_style_image_opa(lv_obj_get_child(row, i), opa, 0);   // its tail
}
static void live_solid(void)
{
    you_pace_flush();   // every end of your words' turn comes through here: whatever is still pacing shows now
    if (s_faint && lv_obj_is_valid(s_faint)) live_look(s_faint, LV_OPA_COVER);
    s_faint = NULL;
}

static void start_reply(void)
{
    live_solid();         // an answer: what you said is a message
    nav_chat_mid_end();   // you've stopped talking
    s_live = bubble("", false);
    lv_obj_add_flag(s_live, LV_OBJ_FLAG_HIDDEN);
    s_live_dots = typing_dots(lv_obj_get_parent(s_live));
    s_live_sents = 0;
    s_live_len = s_live_shown = 0;
    s_live_text[0] = 0;
    s_turn = TURN_REPLYING;
    s_reply_ms = esp_timer_get_time() / 1000;
    if (s_live_call && s_card_first) turn_newest();   // (its card came before it)
    s_card_first = false;
    follow();
}
static bool reply_held(void)   // Puffs' words wait: a weather ask's card may be a moment away
{
    return s_weather_ask && esp_timer_get_time() / 1000 - s_reply_ms < CHAT_WEATHER_HOLD_MS;
}

// Recordings waiting their turn (take_queue.h): their voice bubbles are in the chat already, oldest first
static struct { lv_obj_t *you, *dots; } s_waiting[TAKE_MAX];
static int s_waiting_n;
static bool s_waiting_next;
static bool queue_adopt(void)   // the oldest waiting bubble is this turn's; false: there's none
{
    if (!s_waiting_next) return false;
    s_waiting_next = false;
    if (!s_waiting_n) return false;
    s_you = s_waiting[0].you;
    s_you_dots = s_waiting[0].dots;
    memmove(s_waiting, s_waiting + 1, sizeof(s_waiting[0]) * --s_waiting_n);
    if (!lv_obj_is_valid(s_you)) return false;   // the chat was cleared meanwhile
    lv_obj_move_to_index(lv_obj_get_parent(lv_obj_get_parent(s_you)), -1);   // under whatever the last answer added...
    for (int i = 0; i < s_waiting_n; i++)                                    // ...and the later ones under it
        if (lv_obj_is_valid(s_waiting[i].you)) lv_obj_move_to_index(lv_obj_get_parent(lv_obj_get_parent(s_waiting[i].you)), -1);
    regroup();
    return true;
}
void nav_chat_queue_next(void) { s_waiting_next = true; }
void nav_chat_queue_add(void)
{
    bsp_display_lock(-1);
    chat_touched();
    if (s_waiting_n < TAKE_MAX) {
        lv_obj_t *you = s_you, *dots = s_you_dots;   // the turn being answered keeps its own
        you_typing();
        s_waiting[s_waiting_n].you = s_you;
        s_waiting[s_waiting_n++].dots = s_you_dots;
        s_you = you;
        s_you_dots = dots;
        regroup();
        scroll_newest();
    }
    bsp_display_unlock();
}
static bool chat_card_mid(const char *id);
static char s_fold_stay[24];         // the video's card stays in view as the mic opens (nav_chat_fold_in)
static int64_t s_fold_stay_at;
// Messages has slid to its place: right at the end, if a bubble grew meanwhile. Not under a finger
static void glide_rest(void)
{
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        if (lv_indev_get_state(i) == LV_INDEV_STATE_PRESSED) return;
    follow();
}
void nav_chat_listen(void)
{
    bsp_display_lock(-1);
    chat_touched();
    live_flush();
    make_room();
    bool stay = *s_fold_stay && esp_timer_get_time() - s_fold_stay_at < 5000000;   // Tell Puffs: the video stays, just above the waveform
    if (!stay) nav_chat_mid_end();
    if (!stay) maybe_timestamp();   // (nothing but the waveform under the video)
    reply_dots_end();   // (before your new bubble: the last answer's, never left as dots)
    if (!queue_adopt()) you_typing();
    s_tw_target[0] = 0;
    s_turn = TURN_LISTENING;
    s_said_by_card = false;
    s_weather_ask = false;
    s_chat_count++;
    if (!stay || !chat_card_mid(s_fold_stay)) scroll_newest_ms(0);   // (the strip comes up now: nothing glides under it)
    s_fold_stay[0] = 0;
    bsp_display_unlock();
}

// Talking from home (27 Dec): the turn starts on home under the glass bar; Messages waits for words (talk_home_logic.h)
// Over an open drawing it is the same (29 Dec: the talk button closed the Gallery): the drawing stays till then
static bool s_tw_draw;     // this turn began over a drawing: Messages opening for it closes the Gallery
static bool drawing_open(void) { return s_gallery && s_panel == s_gallery && gallery_drawing_up(); }
static bool tw_home_now(void) { return (!s_panel || drawing_open()) && s_v[SHEET_TRAY] <= 0 && s_v[SHEET_CHAT] <= 0; }
static void tw_leave_drawing(void)   // display lock held
{
    if (s_tw_draw && drawing_open()) panel_close_now();
    s_tw_draw = false;
}
// The drawing this talk began over, as your own first message (29 Dec):
// in once, just above your first words, never for a turn that heard nothing
static uint32_t s_tw_mine;
static lv_obj_t *s_prac_mine;          // the practice's, taken out after it
static void tw_mine_in(void)   // display lock held
{
    uint32_t id = s_tw_mine;
    if (!id) return;
    s_tw_mine = 0;
    lv_obj_t *words = s_you && lv_obj_is_valid(s_you) && s_turn == TURN_LISTENING ? lv_obj_get_parent(lv_obj_get_parent(s_you)) : NULL;
    if (!words) { make_room(); maybe_timestamp(); }   // (a call: your words' row comes right after)
    lv_obj_t *row = chat_row(KIND_YOU);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    gallery_talk_bubble(row, id, s_bubble_r);   // (alone in its row, its tail its own: regroup leaves it when your words follow)
    if (s_prac_on) s_prac_mine = row;
    if (words) lv_obj_move_to_index(row, lv_obj_get_index(words));
    regroup();
    gallery_talk_messages();
}
static void tw_open_locked(const char *why)   // display lock held
{
    if (!s_tw_wait) return;
    s_tw_wait = false;
    if (!tw_home_now() && s_v[SHEET_CHAT] <= 0) return;   // left home meanwhile: Messages doesn't pop over something else
    tw_leave_drawing();
    tw_mine_in();
    reply_arrived();   // Messages pops in under the same bar (it stays on the top layer), in place at once
    if (s_tw.on) s_tw.open_ms = esp_timer_get_time() / 1000;
    ESP_LOGI("nav", "talk from home: Messages in (%s)", why);
}
static void tdemo_clear(void);
static lv_timer_t *s_tdemo;
void nav_talk_home_begin(void)
{
    bsp_display_lock(-1);
    if (s_tdemo || s_tw_quiet) tdemo_clear();   // a real press: the show command's turn gives way
    s_tw_wait = true;
    s_tw_draw = drawing_open();
    s_tw_mine = s_tw_draw ? gallery_drawing_id() : 0;
    memset(&s_tw, 0, sizeof(s_tw));
    s_tw.t0 = esp_timer_get_time() / 1000;
    s_tw.on = true;
    s_tw_group_ms = 0;
    bsp_display_unlock();
}
bool nav_talk_home_waiting(void) { return s_tw_wait; }
void nav_talk_home_open(const char *why)
{
    bsp_display_lock(-1);
    tw_open_locked(why);
    bsp_display_unlock();
}
void nav_talk_home_cancel(void) { s_tw_wait = s_tw_draw = false; s_tw_mine = 0; }
void nav_talk_home_log(void)   // once a turn from home is over: the timings and counts, no words
{
    bsp_display_lock(-1);
    if (s_tw.on) {
        int64_t t0 = s_tw.t0;
        use_log("talk: home bar up, first words %d ms, messages open %d ms, %u groups, %u ticks",
                s_tw.words_ms ? (int)(s_tw.words_ms - t0) : -1, s_tw.open_ms ? (int)(s_tw.open_ms - t0) : -1,
                s_tw.groups, s_tw.ticks);
    }
    s_tw.on = false;
    s_tw_wait = false;
    s_tw_mine = 0;
    bsp_display_unlock();
}
static void tw_puffs_shows(const char *why)   // something of Puffs' for Messages while the turn waits on home: open now
{
    if (s_tw_wait && tw_event_opens(TW_EV_EXTRA, NULL)) tw_open_locked(why);
}

void nav_chat_partial(const char *text)
{
    bsp_display_lock(-1);
    // left home before any words (the drawer, an app, Alerts): Messages won't pop over it; the send opens it as ever
    if (s_tw_wait && tw_home_left(tw_home_now(), s_v[SHEET_CHAT] > 0, watch_active(), false)) s_tw_wait = false;
    tw_step_t st = tw_on_partial(s_turn == TURN_LISTENING && s_you, s_v[SHEET_CHAT] > 0, s_tw_wait, text);
    if (st == TW_OPEN_FILL) tw_open_locked("your words");
    if (st != TW_IGNORE) {
        you_pace(text);   // your blue bubble: the words a group at a time (nav_tick goes on with the rest)
        follow();
    } else ESP_LOGI("nav", "live caption not shown (turn %d, Messages %s)", (int)s_turn, s_v[SHEET_CHAT] > 0 ? "open" : "shut");
    bsp_display_unlock();
}

void nav_chat_heard(const char *you)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) nav_chat_listen();
    if (you && *you) tw_mine_in();
    if (s_turn == TURN_LISTENING) start_reply();
    // the Mac's transcript replaces the rough caption (the dots still below it)
    if (s_turn == TURN_REPLYING && s_you && you && *you) you_set(you);
    follow();
    bsp_display_unlock();
}

void nav_chat_released(void)
{
    bsp_display_lock(-1);
    chat_touched();
    if (s_turn == TURN_LISTENING) start_reply();   // the typing dots under your words
    bsp_display_unlock();
}

// ---- Watching alerts in the chat (11 Dec: one chat for everything)
typedef struct { char id[24], word[24]; lv_obj_t *row; } chat_pill_t;
static char s_tap_id[24], s_tap_word[24];
static volatile bool s_tap_new;
static void chat_pill_free_cb(lv_event_t *e) { free(lv_event_get_user_data(e)); }
static void chat_pill_cb(lv_event_t *e)
{
    chat_pill_t *p = lv_event_get_user_data(e);
    if (!p || s_tap_new) return;
    // the pills go grey and stop taking taps: the answer is in (Ask only opens the
    // mic, so the answer buttons stay)
    uint32_t n = strcmp(p->word, "Ask") && strcmp(p->word, "Tell Puffs") ? lv_obj_get_child_count(p->row) : 0;
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *b = lv_obj_get_child(p->row, i);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(b, b == lv_event_get_target(e) ? LV_OPA_70 : LV_OPA_20, 0);
    }
    strlcpy(s_tap_id, p->id, sizeof(s_tap_id));
    strlcpy(s_tap_word, p->word, sizeof(s_tap_word));
    s_tap_new = true;
    ui_micro_answer_play(lv_event_get_target(e));   // the tick / X / envelope / clock (17 Dec, 1 2 E G)
    if (!strcmp(p->word, "Done")) {   // a to-do's Done: its bubble just above gets ticked off (9)
        lv_obj_t *list = lv_obj_get_parent(p->row);
        int32_t at = lv_obj_get_index(p->row);
        lv_obj_t *above = at > 0 ? lv_obj_get_child(list, at - 1) : NULL;
        for (uint32_t i = 0; above && i < lv_obj_get_child_count(above); i++) {
            lv_obj_t *c = lv_obj_get_child(above, i);   // the bubble (beside its tail image)
            lv_obj_t *l = lv_obj_get_child_count(c) ? lv_obj_get_child(c, 0) : NULL;
            if (l && lv_obj_check_type(l, &lv_label_class)) { ui_micro_todo_done(l); break; }
        }
    }
    ESP_LOGI("nav", "chat pill tapped: %s on %s", p->word, p->id);
    app_post(EV_CHAT_TAP, 0);
}
// The shared button (iOS redesign 09, 12 Dec): one pill, 60 px tall, 150 px wide
// (170 alone), fully rounded, white Inter SemiBold 22; red every no, green every yes
#define PILL_H     60
#define PILL_W     150
#define PILL_W_ONE 170
static void chat_pill(lv_obj_t *row, const char *id, const char *word, uint32_t color)
{
    lv_obj_t *b = box(row, LV_SIZE_CONTENT, PILL_H, PILL_H / 2, color);
    lv_obj_set_style_min_width(b, PILL_W, 0);
    lv_obj_set_style_pad_hor(b, 22, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    ui_press_own_haptic(b);   // its one Click comes from ui_micro_answer_play (through haptic_tap_ok), not the tap hook
    lv_obj_t *l = label(b, &inter_semibold_22, 0xFFFFFF, word);
    lv_obj_center(l);
    // every red and green answer animates on its tap (17 Dec, 1 2 E G); Ask (grey) only clicks
    if (color == 0x30D158 || color == 0xFF453A) ui_micro_answer_attach(b, color == 0x30D158, l, word);
    chat_pill_t *p = calloc(1, sizeof(*p));
    if (!p) return;
    strlcpy(p->id, id, sizeof(p->id));
    strlcpy(p->word, word, sizeof(p->word));
    p->row = row;
    lv_obj_add_event_cb(b, chat_pill_cb, LV_EVENT_CLICKED, p);
    lv_obj_add_event_cb(b, chat_pill_free_cb, LV_EVENT_DELETE, p);
}
bool nav_chat_alert(const char *id, const char *text, const char *no, const char *yes)
{
    return nav_chat_alert3(id, text, no, yes, NULL);
}
// an alert opened from the stack: its two answers and a grey "Ask" that opens the mic
// about it (11 Dec)
static lv_obj_t *s_alert_top;   // an alert opened from the stack: its first line goes at the top
bool nav_chat_alert3(const char *id, const char *text, const char *no, const char *yes, const char *ask)
{
    lv_obj_t *top = NULL;
    s_alert_top = NULL;
    if (!id || !text || (!*text && !(no && *no) && !(yes && *yes))) return false;
    bsp_display_lock(-1);
    if (s_turn != TURN_NONE || (s_live && s_live_shown < s_live_len)) { bsp_display_unlock(); return false; }
    chat_touched();
    live_flush();
    if (*text) {   // empty: only the pills, under the reply already there (a watch's plan)
        make_room();
        maybe_timestamp();
        s_chat_count++;   // an exchange of its own: the oldest go first (make_room)
        top = lv_obj_get_parent(lv_obj_get_parent(bubble(text, false)));   // the bubble's row (a drawing on its way is under it)
    }
    if ((no && *no) || (yes && *yes)) {
        lv_obj_t *row = chat_row(KIND_ACT);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 12, 0);
        if (no && *no) chat_pill(row, id, no, 0xFF453A);    // every no is red,
        if (yes && *yes) chat_pill(row, id, yes, 0x30D158); // every yes green (9 Dec)
        if (!(ask && *ask)) {   // one or two answers (a watch's Cancel / Watch it): centred under the chat
            lv_obj_set_width(row, CHAT_COL_W);
            lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            if (lv_obj_get_child_count(row) == 1) lv_obj_set_style_min_width(lv_obj_get_child(row, 0), PILL_W_ONE, 0);
        }
        if (ask && *ask) {
            chat_pill(row, id, ask, 0x3A3A3C);   // Ask: grey
            s_alert_top = top;
            // three in a row: tighter pills, and a long word ("Stop watching") wraps to a second line
            lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
            lv_obj_set_style_pad_row(row, 10, 0);
            lv_obj_set_style_pad_column(row, 8, 0);
            for (uint32_t k = 0; k < lv_obj_get_child_count(row); k++) {
                lv_obj_set_style_min_width(lv_obj_get_child(row, k), 90, 0);
                lv_obj_set_style_pad_hor(lv_obj_get_child(row, k), 18, 0);
                lv_obj_set_height(lv_obj_get_child(row, k), 56);          // the alert's answers keep their look
                lv_obj_set_style_radius(lv_obj_get_child(row, k), 28, 0);
            }
        }
    }
    regroup();
    scroll_newest();
    if (s_alert_top) {   // a long alert starts at its first line, not its last (11 Dec)
        lv_area_t a, L;
        lv_obj_update_layout(s_chat_list);
        lv_obj_get_coords(s_alert_top, &a);
        lv_obj_get_coords(s_chat_list, &L);
        if (a.y1 - L.y1 < CHAT_PAD_TOP_MIN) lv_obj_scroll_by(s_chat_list, 0, -((a.y1 - L.y1) - CHAT_PAD_TOP_MIN), LV_ANIM_OFF);
        s_alert_top = NULL;
    }
    bsp_display_unlock();
    ESP_LOGI("nav", "alert %s in the chat (%d chars)", id, (int)strlen(text));
    return true;
}
// A camera alert in Messages (owner OK'd camera-surfaces.png, 18 Dec), and a drawing (draw.c): the media bubble
// (22 Dec; as a message bubble).
// The picture is the bubble: a Puffs message
// bubble at its widest (CHAT_BUBBLE_MAX) with its corners (s_bubble_r), 4:3, left like one, no box, no header, no words.
// A badge in its bottom-right corner says what it is (purple pencil: a drawing; blue play: a video). While it loads it's
// the dark bubble with a small spinner in the middle. A tap opens it full screen.
// The picture: the Mac's still (CAMCARD_SRC_PX square) made 366 wide, its middle 274 rows kept, or a
// drawing decoded straight to that (draw.c); the corners baked into an alpha plane (RGB565A8): no clip_corner or mask,
// which cost every frame. The big source goes at once.
#define CAMCARD_SRC_PX CAM_STILL_PX                    // what the worker hands in
#define CAMCARD_W      MEDIA_BUBBLE_W                  // the bubble: as wide as a Puffs text bubble can be
#define CAMCARD_H      MEDIA_BUBBLE_H
#define CAMCARD_IW     MEDIA_BUBBLE_IW                 // its picture: the tail's columns, then the bubble's
_Static_assert(MEDIA_BUBBLE_TAIL == CHAT_TAIL_OUT, "the media bubble's tail is a reply's");
_Static_assert(CAMCARD_W == CHAT_BUBBLE_MAX, "the media bubble is a text bubble at its widest");
#define CAMCARD_SPIN   44                              // the loading spinner, small, in the bubble's middle
#define CAMCARD_WAIT_BG DW_BG                          // the waiting bubble: dark purple (the coordinator's mockup), the picture over it
#define CAMCARD_BADGE  46                              // the badge's colour, with a 3 px rim in the chat's black round it
#define CAMCARD_RIM    3
#define CAMCARD_BADGE_IN 10                            // the badge's gap to the bubble's bottom and right edges
#define CAMCARD_DARK   0x111111                        // no picture yet
#define CAMCARD_C_DRAW 0xAF52DE
#define CAMCARD_C_PLAY 0x0A84FF
// Every camera alert is in Messages from the moment it arrives (18 Dec;
//  it loads ahead): opening the takeover or the alert jumps to its card, its picture
// already decoded here (the newest card) or on the SD card (older ones, decoded again on open).
// One video card holds pixels at a time (media_pic_t: four parts, 217 KB of PSRAM with its tail, the largest 78 KB; one
// 304 KB block until 22 Dec, when it didn't fit in a call). Drawings: the DRAW_PIC_KEEP most recently seen,
// while PSRAM's largest block stays over DRAW_PIC_FLOOR (draw_logic.h draw_pic_drop), so scrolling back never waits.
#define CAMCARDS 8
// A drawing (draw.c) is the same bubble (21 Dec). title and sub: the
// player's two lines for a video, now that the bubble shows no words. revealed: a drawing's one big reveal has been had
// (or skipped); had_px: a video's picture came once, so no spinner after it is dropped
static EXT_RAM_BSS_ATTR struct {
    char id[24], title[164], sub[164];
    lv_obj_t *clip, *im, *spin, *badge, *words, *ptail;   // ptail: the dark bubble's (or a failure's) tail
    lv_obj_t *wait, *rline;   // a drawing's waiting look (draw_wait.h: the tiles, the pencil and the bar) and its line
    lv_obj_t *part[MEDIA_PARTS];   // im holds the picture's four parts (cam_alert_logic.h media_part)
    media_pic_t pic;
    lv_image_dsc_t dsc[MEDIA_PARTS];
    lv_obj_t *small_im;   // a drawing's small picture, at its own size: shown while there's nothing better in memory, never black
    bool soft, lent;      // pic is that one enlarged, once (camcard_soften); draw.c is decoding its picture over it
    uint8_t *small;
    lv_image_dsc_t small_dsc;
    bool drawing, revealed, had_px;
    bool shown, noroom;   // a drawing's bubble is in the chat (hidden till its picture or its words); no room: "Tap to show"
    bool reveal_wait;     // its big reveal is due, once its bubble is in the chat (the reveal frees a waiting picture)
    int dstate;
    // a drawing's picture kept for scrolling back (draw_logic.h draw_pic_drop): last on the glass (the LRU's order), on
    // the glass at the last look, and since when it's been back there without its picture (0: not waiting)
    int64_t seen_at, back_us;
    bool on_glass;
} s_camcards[CAMCARDS];
static int s_camcard_n;
static bool camcard_px(int k) { return s_camcards[k].pic.p[0] != NULL; }
static int s_drawings_lost;   // drawings' bubbles taken out by anything but the chat's own trimming (s_card_going): never, for the log
static char s_camcard_newest[24];
static void camcard_spin_sync(int k)   // display lock held: a drawing loading, or the newest video before its picture
{
    if (!s_camcards[k].spin) return;
    bool on = s_camcards[k].drawing ? false   // a drawing waits with its tiles (draw_wait.h), never the spinner
                                    : !camcard_px(k) && !s_camcards[k].had_px && !strcmp(s_camcards[k].id, s_camcard_newest);
    if (on == lv_obj_has_flag(s_camcards[k].spin, LV_OBJ_FLAG_HIDDEN)) {
        if (on) lv_obj_remove_flag(s_camcards[k].spin, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_camcards[k].spin, LV_OBJ_FLAG_HIDDEN);
    }
}
// A drawing with nothing at its size in memory: its small picture in the middle of the dark bubble, as it is (never drawn
// enlarged: LVGL's scaling took Messages from 30 fps to 11, 31 Dec), else the dark bubble alone.
// Display lock held
static void camcard_bare(int k)
{
    bool s = s_camcards[k].small && s_camcards[k].small_im && !camcard_px(k);
    if (s_camcards[k].small_im) {
        if (s) lv_obj_remove_flag(s_camcards[k].small_im, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_camcards[k].small_im, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_camcards[k].clip) lv_obj_set_style_bg_opa(s_camcards[k].clip, LV_OPA_COVER, 0);
}
static void camcard_small_free(int k)   // display lock held
{
    if (!s_camcards[k].small) return;
    if (s_camcards[k].small_im) lv_image_set_src(s_camcards[k].small_im, NULL);
    lv_image_cache_drop(&s_camcards[k].small_dsc);
    heap_caps_free(s_camcards[k].small);
    s_camcards[k].small = NULL;
}
static void camcard_small_take(int k, uint8_t *b)   // display lock held: b is the card's now
{
    camcard_small_free(k);
    s_camcards[k].small = b;
    s_camcards[k].small_dsc = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565A8, .w = MEDIA_SMALL_W, .h = MEDIA_SMALL_H, .stride = MEDIA_SMALL_W * 2 },
        .data_size = MEDIA_SMALL_BYTES, .data = b };
    if (s_camcards[k].small_im) lv_image_set_src(s_camcards[k].small_im, &s_camcards[k].small_dsc);
}
static void camcard_drop_px(int k)   // display lock held
{
    if (!camcard_px(k)) return;
    camplay_stop(s_camcards[k].im);   // (no clip plays in Messages; kept so none could outlive its picture)
    for (int i = 0; i < MEDIA_PARTS; i++) {
        if (s_camcards[k].part[i]) lv_image_set_src(s_camcards[k].part[i], NULL);
        lv_image_cache_drop(&s_camcards[k].dsc[i]);
    }
    if (s_camcards[k].lent) s_camcards[k].pic = (media_pic_t){ 0 };   // draw.c is writing it: it gives it back (nav_chat_drawing_lent)
    else media_pic_free(&s_camcards[k].pic);   // a drawing's too: taken when shown, as a still's (21 Dec)
    s_camcards[k].soft = s_camcards[k].lent = false;
    camcard_bare(k);   // its small picture (a video: the dark bubble) again
    // its tail: a video's dark one; a drawing's waits for its picture (the dark placeholder alone, 22 Dec)
    if (s_camcards[k].ptail) {
        if (s_camcards[k].drawing && !s_camcards[k].noroom) lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);
    }
}
// The source (CAMCARD_SRC_PX square RGB565, taken) made into a bubble's pixels; the source is freed at once.
// false: no room (logged). Any task, no lock: a few ms of arithmetic, kept out of the display lock.
static bool camcard_bubble(uint16_t *src, media_pic_t *m)
{
    *m = (media_pic_t){ 0 };
    if (!src) return false;
    bool ok = media_pic_alloc(m, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT);
    if (ok) media_pic_make(m, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP, src, CAMCARD_SRC_PX);
    else use_log("media bubble: no room for its picture (PSRAM largest %u KB)", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    heap_caps_free(src);
    return ok;
}
static void camcard_fail_look(int, bool, const char *);
static void camcard_to_bottom(int);
static void camcard_reveal(int k);
static void camcard_show(int k, bool land)   // display lock held: a drawing's bubble into the chat (landing last)
{
    lv_obj_t *row = s_camcards[k].clip ? lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip)) : NULL;
    if (!row) return;
    bool was = s_camcards[k].shown;
    s_camcards[k].shown = true;
    if (lv_obj_has_flag(row, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
    regroup();
    if (land && !was) { camcard_to_bottom(k); scroll_newest(); }   // the newest, in view (22 Dec)
    if (s_camcards[k].reveal_wait && camcard_px(k)) camcard_reveal(k);
}
static void camcard_take(int k, media_pic_t *m)   // display lock held: the bubble's pixels (m emptied)
{
    // a video's: the only card's pixels. A drawing's: the videos' go, and the drawings' past DRAW_PIC_KEEP with this one,
    // the least recently seen first (22 Dec: two drawings in view took each other's pixels, round and round)
    if (!s_camcards[k].drawing) { for (int j = 0; j < CAMCARDS; j++) if (j != k) camcard_drop_px(j); }
    else {
        draw_pic_t c[CAMCARDS];
        for (int j = 0; j < CAMCARDS; j++) {
            if (j != k && !s_camcards[j].drawing) camcard_drop_px(j);
            c[j] = (draw_pic_t){ .px = j != k && s_camcards[j].drawing && camcard_px(j), .seen = s_camcards[j].on_glass, .at = s_camcards[j].seen_at };
        }
        unsigned drop = draw_pic_drop(c, CAMCARDS, DRAW_PIC_KEEP - 1, SIZE_MAX, 0);   // (the floor: at the look)
        for (int j = 0; j < CAMCARDS; j++) if (drop >> j & 1u) camcard_drop_px(j);
    }
    camcard_drop_px(k);
    s_camcards[k].pic = *m;
    *m = (media_pic_t){ 0 };
    bool first_px = !s_camcards[k].had_px;   // its picture's first time in the chat: where it lands
    s_camcards[k].had_px = true;
    for (int i = 0; i < MEDIA_PARTS; i++) {
        media_part_t q = media_part(i, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT);
        s_camcards[k].dsc[i] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = q.alpha ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565,
                        .w = q.w, .h = q.h, .stride = q.w * 2 },   // (the RGB565 plane's; a corner part's A8 follows it)
            .data_size = media_part_bytes(q), .data = s_camcards[k].pic.p[i] };
        if (s_camcards[k].part[i]) lv_image_set_src(s_camcards[k].part[i], &s_camcards[k].dsc[i]);
    }
    lv_obj_set_style_bg_opa(s_camcards[k].clip, LV_OPA_TRANSP, 0);   // the picture is the bubble now: nothing under it
    if (s_camcards[k].small_im) lv_obj_add_flag(s_camcards[k].small_im, LV_OBJ_FLAG_HIDDEN);
    if (s_camcards[k].ptail) lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);   // (and its tail: baked into it)
    if (s_camcards[k].noroom) { s_camcards[k].noroom = false; camcard_fail_look(k, false, NULL); }   // room at last
    camcard_spin_sync(k);
    if (s_camcards[k].drawing) {
        int64_t now = esp_timer_get_time();
        if (s_camcards[k].back_us && s_camcards[k].shown)   // scrolled back to it (or Messages opened at it): decoded again
            use_log("drawing %s: back on screen in %d ms (decoded)", s_camcards[k].id + 4, (int)((now - s_camcards[k].back_us) / 1000));   // (or its small one, enlarged)
        s_camcards[k].back_us = 0;
        s_camcards[k].seen_at = now;   // the newest picture: the last to go
        if (!s_camcards[k].shown) s_camcards[k].on_glass = true;   // landing: the chat goes to it now (no "back" line for it)
        // its picture appearing is the landing you see: the newest row, in view, whatever came under it while it
        // waited or sat dark under full screen.
        // After that it keeps its place (a re-decode on scroll-back never moves it)
        if (first_px && s_camcards[k].shown) { camcard_to_bottom(k); if (!chat_finger_scroll()) scroll_newest(); }   // (not under a finger)
        camcard_show(k, true);   // a drawing lands once its picture is whole
    }
}
// The newest card's still is decoded only while Messages is out (memory audit 19 Dec: a 242 KB copy was
// kept for good after the first camera alert). Asked for as Messages starts to open, or as the drawer's
// Chat tile is pressed, so it is there before the slide ends; given back when Messages hides.
static int64_t s_camcard_ask_us;   // when its pixels were asked for (0: not waiting)
static bool camcard_soften(const char *id);
static void camcards_prefetch(void)   // display lock held
{
    int k = -1;
    // the drawings that will be on the glass, enlarged before the slide takes its picture of the sheet; sharp once it's still
    for (int j = 0; j < CAMCARDS; j++)
        if (s_camcards[j].clip && s_camcards[j].drawing && s_camcards[j].shown && s_camcards[j].dstate == DC_PICTURE && !camcard_px(j) && !nav_chat_off(s_camcards[j].clip)) {
            const int64_t t = esp_timer_get_time();
            const bool in = camcard_soften(s_camcards[j].id);
            use_log("drawing %s: %s before Messages opens, %d ms", s_camcards[j].id + 4, in ? "enlarged" : "not enlarged", (int)((esp_timer_get_time() - t) / 1000));
        }
    for (int j = 0; j < CAMCARDS; j++) if (s_camcards[j].clip && !strcmp(s_camcards[j].id, s_camcard_newest)) k = j;
    if (k < 0 || camcard_px(k) || s_camcard_ask_us || s_camcards[k].drawing) return;   // (a drawing's: draw_tick's look)
    s_camcard_ask_us = esp_timer_get_time();
    watch_camera_prefetch(s_camcard_newest);
}
// A drawing on the glass without its picture: its small one enlarged into the bubble's own parts, once, off the display lock
// (some 40 ms of arithmetic). Its picture is decoded over it (draw.c show_card_picture): never two in memory. No room: the
// drawings off the glass let theirs go, then again in SOFT_AGAIN_MS; the small one stays meanwhile
#define SOFT_SPARE (64 * 1024)           // PSRAM left over for the rest
#define SOFT_AGAIN_US (1000 * 1000)
static int camcard_find(const char *id);
static bool soft_room(void)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= media_pic_largest(CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT) + PSRAM_ROOM_SPARE &&
           heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= media_pic_bytes(CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT) + MEDIA_SMALL_BYTES + SOFT_SPARE;
}
static bool camcard_soften(const char *id)   // the main loop, no lock held. true: it's in
{
    static int64_t again;
    if (!soft_room()) {
        if (esp_timer_get_time() < again) return false;
        again = esp_timer_get_time() + SOFT_AGAIN_US;
        bsp_display_lock(-1);
        for (int j = 0; j < CAMCARDS; j++) if (s_camcards[j].drawing && !s_camcards[j].on_glass) camcard_drop_px(j);
        bsp_display_unlock();
        if (!soft_room()) return false;
    }
    uint8_t *small = psram_malloc_if_room(MEDIA_SMALL_BYTES, PSRAM_ROOM_SPARE);
    if (!small) return false;
    media_pic_t m = { 0 };
    bsp_display_lock(-1);
    int k = camcard_find(id);
    bool ok = k >= 0 && s_camcards[k].small && !camcard_px(k);
    if (ok) memcpy(small, s_camcards[k].small, MEDIA_SMALL_BYTES);
    bsp_display_unlock();
    ok = ok && media_pic_alloc(&m, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT);
    if (ok) {
        media_soft_make(&m, small, MEDIA_SMALL_W, MEDIA_SMALL_H, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP);
        bsp_display_lock(-1);
        k = camcard_find(id);   // (looked up again: it could have gone meanwhile)
        ok = k >= 0 && s_camcards[k].drawing && s_camcards[k].dstate == DC_PICTURE && !camcard_px(k);
        if (ok) { camcard_take(k, &m); s_camcards[k].soft = true; }
        bsp_display_unlock();
        media_pic_free(&m);   // (empty if taken)
    }
    heap_caps_free(small);
    return ok;
}
bool nav_chat_drawing_lend(const char *id, media_pic_t *m)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    bool ok = k >= 0 && s_camcards[k].drawing && s_camcards[k].soft && !s_camcards[k].lent && camcard_px(k);
    if (ok) { *m = s_camcards[k].pic; s_camcards[k].lent = true; }
    bsp_display_unlock();
    return ok;
}
bool nav_chat_drawing_lent(const char *id, media_pic_t *m, bool ok)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    bool its = k >= 0 && s_camcards[k].lent && s_camcards[k].pic.p[0] == m->p[0];
    if (its) {
        s_camcards[k].lent = false;
        if (ok) {
            s_camcards[k].soft = false;
            for (int i = 0; i < MEDIA_PARTS; i++) {
                lv_image_cache_drop(&s_camcards[k].dsc[i]);
                if (s_camcards[k].part[i]) lv_obj_invalidate(s_camcards[k].part[i]);
            }
        }
        *m = (media_pic_t){ 0 };
    }
    bsp_display_unlock();
    media_pic_free(m);   // (let go while it was written)
    return its;
}
static char s_drawing_full[24];   // the drawing full screen now (nav_chat_drawing_small): its bubble's picture waits under it
static void camcards_release(bool all)   // display lock held: Messages hid (all: room wanted, every picture goes)
{
    gallery_talk_mine_room();   // your own drawings' too: read again when back in view
    // drawings keep theirs while PSRAM has room (22 Dec: every drawing came back black after Messages or a full
    // screen, each decoded again one at a time); videos' and the rest go as before
    draw_pic_t c[CAMCARDS] = { 0 };
    int kept = 0;
    bool full = cam_alert_showing() || cam_alert_waiting();
    for (int k = 0; k < CAMCARDS; k++) {
        s_camcards[k].on_glass = false;
        s_camcards[k].back_us = 0;
        if (all || !s_camcards[k].drawing) camcard_drop_px(k);
        else c[k] = (draw_pic_t){ .px = camcard_px(k), .seen = full && !strcmp(s_camcards[k].id, s_drawing_full), .at = s_camcards[k].seen_at };
    }
    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    unsigned drop = draw_pic_drop(c, CAMCARDS, DRAW_PIC_KEEP, largest, DRAW_PIC_FLOOR);
    for (int k = 0; k < CAMCARDS; k++) {
        if (drop >> k & 1u) camcard_drop_px(k);
        else kept += c[k].px;
    }
    if (kept || drop) use_log("drawings: Messages away, %d pictures kept, %d let go (PSRAM largest %u KB)", kept, __builtin_popcount(drop), (unsigned)(largest / 1024));
    place_cards_release();   // a place card's map too (it comes again when its card is on screen)
    s_camcard_ask_us = 0;
}
// Messages closed (31 Dec: up to 650 KB of drawings stayed as long as memory allowed): their pictures go too, all that the
// SD card can bring back; the bubbles, their small pictures and the words stay. Not under a player: it folds back into them
static void camcards_closed(void)   // display lock held
{
    int gone = 0, held = 0;
    if (!cam_alert_showing() && !cam_alert_waiting())
        for (int k = 0; k < CAMCARDS; k++) {
            if (!s_camcards[k].drawing || !camcard_px(k)) continue;
            if (!draw_card_reloads(s_camcards[k].id)) { held++; continue; }
            camcard_drop_px(k);
            gone++;
        }
    if (gone || held) use_log("drawings: Messages closed, %d pictures freed, %d only in memory kept (PSRAM largest %u KB)", gone, held,
                              (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    camcards_release(false);
}
static void camcard_free_cb(lv_event_t *e)
{
    lv_obj_t *clip = lv_event_get_current_target(e);
    for (int k = 0; k < CAMCARDS; k++)
        if (s_camcards[k].clip == clip) {
            s_drawings_lost += s_camcards[k].drawing && !s_card_going;
            s_camcards[k].im = NULL;   // going with the card: nothing to clear on it
            for (int i = 0; i < MEDIA_PARTS; i++) s_camcards[k].part[i] = NULL;
            s_camcards[k].clip = NULL;
            s_camcards[k].small_im = NULL;
            camcard_drop_px(k);
            camcard_small_free(k);
            s_camcards[k].spin = s_camcards[k].badge = s_camcards[k].words = s_camcards[k].ptail = NULL;
            s_camcards[k].wait = s_camcards[k].rline = NULL;
            if (s_wait_clip == clip) s_wait_clip = NULL;
            s_camcards[k].id[0] = s_camcards[k].title[0] = s_camcards[k].sub[0] = 0;
            s_camcards[k].drawing = s_camcards[k].revealed = s_camcards[k].had_px = false;
        }
    free(lv_event_get_user_data(e));
}
static char s_reveal_later[24];       // a drawing whose reveal waits: for the player that's up, or (noroom) the call's end
static int64_t s_reveal_later_us;
static bool s_reveal_later_noroom;
static int camcard_find(const char *id)
{
    for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].clip && id && !strcmp(s_camcards[k].id, id)) return k;
    return -1;
}
// One camera player, stills everywhere else (19 Dec): Messages' bubble is a still
// with a play badge; a tap opens the full-screen player (cam_alert.c), where the clip plays
static void camcard_tap_cb(lv_event_t *e)
{
    lv_obj_t *clip = lv_event_get_current_target(e);
    for (int k = 0; k < CAMCARDS; k++)
        if (s_camcards[k].clip == clip && s_camcards[k].drawing) {   // open, or try again
            if (!strcmp(s_reveal_later, s_camcards[k].id)) s_reveal_later[0] = 0;   // opened by hand: no reveal after it
            draw_card_tap(s_camcards[k].id);
            return;
        }
        else if (s_camcards[k].clip == clip) {
            watch_open_camera(s_camcards[k].id, s_camcards[k].title, s_camcards[k].sub);
            return;
        }
}
bool nav_chat_camera_has(const char *id) { return camcard_find(id) >= 0; }
bool nav_chat_camera_has_px(const char *id) { int k = camcard_find(id); return k >= 0 && camcard_px(k); }
// The camera player covers everything (cam_alert.c player mode): the bubble's pixels (217 KB) go;
// opening the alert in Messages decodes it again from the SD card (watch.c, J_CAMSTILL). Display lock held.
void nav_chat_camera_drop_px(void) { camcards_release(false); }   // the same as Messages hiding (nav.c camcards_release)
void nav_chat_media_drop_all(void) { bsp_display_lock(-1); camcards_release(true); bsp_display_unlock(); }   // any task
int nav_chat_bubble_r(void) { return s_bubble_r; }

// The worker's decoded still (and the second line, once Claude's is in) for a card: px is taken, made into the bubble
// and freed here
void nav_chat_camera_set(const char *id, uint16_t *px, const char *sub)
{
    media_pic_t m;
    bool b = camcard_bubble(px, &m);   // (before the lock: the 242 KB still goes at once)
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k < 0) { bsp_display_unlock(); media_pic_free(&m); return; }
    if (b && lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN) && s_camcard_ask_us == 0 && !nav_chat_open()) {
        media_pic_free(&m);   // Messages closed before it came: not kept (it comes again at the next open)
        b = false;
    }
    if (b) {
        if (s_camcard_ask_us) {   // how long the picture took, and whether Messages was already showing
            use_log("camera card: still in %d ms after the ask, %s", (int)((esp_timer_get_time() - s_camcard_ask_us) / 1000),
                    camcard_ready_word(s_v[SHEET_CHAT], lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN)));
            s_camcard_ask_us = 0;
        }
        camcard_take(k, &m);
    }
    if (sub && *sub) snprintf(s_camcards[k].sub, sizeof(s_camcards[k].sub), "%s", sub);
    bsp_display_unlock();
}

// Opening the alert: its card, already in Messages, comes into view resting above the grabber
// (19 Dec: it was pinned to the top with the bottom half empty)
bool nav_chat_camera_focus(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k < 0) { bsp_display_unlock(); return false; }
    lv_obj_t *row = lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip));
    chat_pads_bottom();
    chat_show_row(row);
    bsp_display_unlock();
    ESP_LOGI("nav", "camera alert %s: its card in view%s", id, camcard_px(k) ? "" : " (picture from the SD card)");
    return true;
}
// Tell Puffs on a video: while you talk its message rests just above the waveform, as far from it as two bubbles are
// from each other (20 Dec; its bottom was at mid-screen), and below that is only the
// waveform. So it's the last thing in the chat, and the end of the chat is held up there by the bottom pad
// (chat_pads_bottom puts that back). (The bubble has no words to hide meanwhile, 22 Dec.)
#define VIDEO_REST_Y (VC_CAP_TOP - CHAT_GAP_GROUP)
static char s_mid_id[24];
// You're talking about this video: its Tell Puffs button has done its job and goes for good (20 Dec).
// The still still
// opens the player, which has its own.
void nav_chat_camera_told(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k >= 0) {
        lv_obj_t *row = lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip));
        lv_obj_t *act = lv_obj_get_child(s_chat_list, lv_obj_get_index(row) + 1);
        if (act && kind_of(act) == KIND_ACT) { lv_obj_delete(act); regroup(); }
    }
    bsp_display_unlock();
}
void nav_chat_mid_end(void)
{
    bsp_display_lock(-1);
    int k = *s_mid_id ? camcard_find(s_mid_id) : -1;
    s_mid_id[0] = 0;
    if (k >= 0) chat_pads_bottom();
    bsp_display_unlock();
}
static bool chat_card_mid(const char *id)   // display lock held
{
    int k = camcard_find(id);
    if (k < 0) return false;
    ui_glide_lift(s_chat_list);
    if (*s_mid_id && strcmp(s_mid_id, id)) nav_chat_mid_end();   // another video's
    lv_obj_t *card = lv_obj_get_parent(s_camcards[k].clip), *row = lv_obj_get_parent(card);
    if (strcmp(s_mid_id, id)) {
        nav_chat_camera_told(id);
        lv_obj_move_to_index(row, -1);   // an older video: what you talk about now is the newest
        regroup();
        snprintf(s_mid_id, sizeof(s_mid_id), "%s", id);
    }
    int want = lv_obj_get_height(s_chat_list) - VIDEO_REST_Y;   // (above the strip: the list runs under it)
    if (lv_obj_get_style_pad_bottom(s_chat_list, 0) != want) lv_obj_set_style_pad_bottom(s_chat_list, want, 0);
    lv_obj_update_layout(s_chat_list);
    lv_area_t a, L;
    lv_obj_get_coords(card, &a);
    lv_obj_get_coords(s_chat_list, &L);
    lv_obj_scroll_by(s_chat_list, 0, -((a.y2 + 1 - L.y1) - VIDEO_REST_Y), LV_ANIM_OFF);
    return true;
}
// A drawing landing in a call (21 Dec: no card until the call ended): Puffs' turn on screen ends here,
// its words so far a message of their own above the bubble, and the next words start a new bubble under it (as
// nav_chat_live_card does for a weather card). Not while you're still speaking: your words stay in your bubble (ending
// that turn made a second one under the card). Out of a call nothing is ended: an answer still typing goes on above
// the bubble. Display lock held
static void drawing_turn_end(void)
{
    if (!s_live_call || s_turn == TURN_LISTENING || (s_turn == TURN_NONE && !s_live)) return;
    live_solid();
    reply_dots_end();
    s_turn = TURN_NONE;
}
// A drawing's waiting look (29 Dec: tiles and a busy pencil; 31 Dec: a bar, nothing under it): tiles fill the
// dark bubble as it gets closer, a pencil scribbles in its purple badge, and under it the whole prompt, wrapped and
// centred, at most CAMCARD_WAIT_LINES lines ("…" past them), then the bar (tiles, pencil and bar are draw_wait.c's; how
// far: draw_logic.h draw_bar). One line: the pencil's middle at y 98, the title on y 168, the bar at y 194; each line more
// moves the pencil up and the bar down by half a line, centred as before. Display lock held
#define CAMCARD_WAIT_LINES 4
static void camcard_wait_fit(lv_obj_t *wait, lv_obj_t *rline, const char *line)   // line: its words whole (the label's own may end in "…" already)
{
    if (!wait || !rline) return;
    int lh = lv_font_get_line_height(&inter_semibold_22);
    lv_point_t sz;
    lv_text_get_size(&sz, line, &inter_semibold_22, 0, 0, CAMCARD_W - 2 * CHAT_PAD_H, LV_TEXT_FLAG_NONE);
    int lines = draw_wait_lines(sz.y, lh, CAMCARD_WAIT_LINES), up = (lines - 1) * lh / 2;
    draw_wait_place(wait, 98 - DW_BADGE / 2 - up, 194 + (lines - 1) * lh - up);
    lv_obj_set_height(rline, lines * lh);
    lv_obj_set_y(rline, 168 - (lh - inter_semibold_22.base_line) - up);
}
// The tiles and the pencil move only while they can be watched: Messages on the glass and still (its own slide or
// scroll first), nothing over it
static bool camcard_wait_seen(void) { return sheet_open(SHEET_CHAT) && !s_panel && !cam_alert_showing() && !ui_frost_moving(); }
static void camcard_wait_make(lv_obj_t *clip, const char *line, lv_obj_t **wait_out, lv_obj_t **rline_out)
{
    lv_obj_t *wait = draw_wait_make(clip, CAMCARD_W, CAMCARD_H, s_bubble_r, camcard_wait_seen);
    if (!wait) return;   // (no memory: a plain dark bubble)
    lv_obj_add_flag(wait, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_t *rline = label(wait, &inter_semibold_22, 0xFFFFFF, line);
    lv_obj_set_width(rline, CAMCARD_W - 2 * CHAT_PAD_H);
    lv_obj_set_x(rline, CHAT_PAD_H);
    lv_label_set_long_mode(rline, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(rline, LV_TEXT_ALIGN_CENTER, 0);
    camcard_wait_fit(wait, rline, line);
    *wait_out = wait;
    *rline_out = rline;
}
// One bubble for camera videos and drawings (21 Dec: a drawing in the style of the video card;
//  the simple loading icon; 22 Dec: the media bubble; a full message bubble). The row: a box
// the bubble's size at CHAT_COL_X, where a Puffs bubble's edge is; in it the bubble (clip: the dark bubble, then the
// picture), the small loading spinner in its middle, and the badge in its bottom-right corner. No Tell Puffs under it
// (21 Dec)
static bool card_make(const char *id, const char *title, const char *sub, const char *when, bool focus, bool drawing)
{
    (void)when;   // (no time on the bubble: the conversation's timestamp has it)
    if (!id || !*id || !title) return false;
    bsp_display_lock(-1);
    // A drawing never waits for a turn (22 Dec: shown once it's ready, at the
    // bottom): it's made only once it's ready (draw.c), the newest row at the end of the chat. In a call Puffs' words so
    // far stay a message above it and the next words start a new bubble under it (drawing_turn_end)
    if (drawing) drawing_turn_end();
    else if (s_turn != TURN_NONE || (s_live && s_live_shown < s_live_len)) { bsp_display_unlock(); return false; }
    chat_touched();
    live_flush();
    make_room();
    maybe_timestamp();
    s_chat_count++;
    lv_obj_t *row = chat_row(KIND_CARD);
    lv_obj_t *c = box(row, CAMCARD_W, CAMCARD_H, 0, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_x(c, CHAT_COL_X);   // the bubble's left edge on a Puffs bubble's
    lv_obj_add_flag(c, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_OVERFLOW_VISIBLE);   // (the tail sticks out)
    lv_obj_add_event_cb(c, row_room_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);   // drawn that far out, as its row: 0 cut the tail off, its corner square all the same (31 Dec)
    lv_obj_refresh_ext_draw_size(c);

    // a Puffs reply's tail (22 Dec), bottom-left as a text bubble's: on the dark bubble (and a failure's
    // white one) this picture, behind it; once the picture is in, the tail is baked into the picture itself
    const lv_image_dsc_t *pt = nav_tail(CAMCARD_DARK, s_bubble_r, true);
    lv_obj_t *ptail = lv_image_create(c);
    lv_obj_remove_flag(ptail, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ptail, LV_OBJ_FLAG_FLOATING);
    if (pt) lv_image_set_src(ptail, pt);
    lv_obj_align(ptail, LV_ALIGN_BOTTOM_LEFT, -CHAT_TAIL_OUT, 0);
    lv_obj_t *clip = box(c, CAMCARD_W, CAMCARD_H, s_bubble_r, CAMCARD_DARK);   // a text bubble's corners; dark until the picture lands
    lv_obj_center(clip);
    // the picture, its tail's columns sticking out left of the bubble, over the dark bubble (no clip: its shape is baked),
    // in its four parts (media_part: the corner rows with alpha, the middle two plain), each a plain blit
    lv_obj_t *im = box(c, CAMCARD_IW, CAMCARD_H, 0, 0);
    lv_obj_set_style_bg_opa(im, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(im, LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_set_pos(im, -CHAT_TAIL_OUT, 0);
    lv_obj_add_flag(im, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_t *small_im = NULL;
    if (drawing) {   // its small picture, under the parts, in the bubble's middle at its own size
        small_im = lv_image_create(im);
        lv_image_set_inner_align(small_im, LV_IMAGE_ALIGN_CENTER);
        lv_obj_set_size(small_im, CAMCARD_IW, CAMCARD_H);
        lv_obj_remove_flag(small_im, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(small_im, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t *part[MEDIA_PARTS];
    for (int i = 0; i < MEDIA_PARTS; i++) {
        media_part_t q = media_part(i, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT);
        part[i] = lv_image_create(im);
        lv_obj_set_pos(part[i], q.x, q.y);
        lv_obj_set_size(part[i], q.w, q.h);
        lv_obj_remove_flag(part[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(part[i], LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    }
    lv_obj_t *words = NULL;
    if (drawing) {   // a failure's words (camcard_fail_look: then a normal Puffs text bubble)
        words = label(clip, &inter_semibold_20, 0xFFFFFF, "");
        lv_obj_set_width(words, CAMCARD_W - 2 * CHAT_PAD_H);
        lv_label_set_long_mode(words, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(words, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(words);
        lv_obj_add_flag(words, LV_OBJ_FLAG_HIDDEN);
    }
    char *cid = strdup(id);
    if (cid) lv_obj_add_event_cb(clip, camcard_free_cb, LV_EVENT_DELETE, cid);
    lv_obj_add_flag(clip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);   // tap the bubble: full screen
    lv_obj_add_event_cb(clip, camcard_tap_cb, LV_EVENT_CLICKED, NULL);

    // loading: a small spinner in the dark bubble's middle, thin, white, round-ended, on a faint track (only its own
    // 44 px square redraws as it turns)
    lv_obj_t *spin = lv_spinner_create(c);
    lv_obj_set_size(spin, CAMCARD_SPIN, CAMCARD_SPIN);
    lv_obj_center(spin);
    lv_obj_remove_flag(spin, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(spin, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_arc_width(spin, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(spin, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(spin, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_arc_width(spin, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(spin, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(spin, true, LV_PART_INDICATOR);
    lv_obj_add_flag(spin, LV_OBJ_FLAG_HIDDEN);   // camcard_spin_sync shows it

    // the badge, in the bubble's bottom-right corner, its rim the chat's black; LVGL's own FontAwesome glyphs
    const int bd = CAMCARD_BADGE + 2 * CAMCARD_RIM;
    lv_obj_t *badge = box(c, bd, bd, LV_RADIUS_CIRCLE, drawing ? CAMCARD_C_DRAW : CAMCARD_C_PLAY);
    lv_obj_set_pos(badge, CAMCARD_W - CAMCARD_BADGE_IN - bd, CAMCARD_H - CAMCARD_BADGE_IN - bd);
    lv_obj_set_style_border_width(badge, CAMCARD_RIM, 0);
    lv_obj_set_style_border_color(badge, lv_color_black(), 0);
    lv_obj_set_style_border_opa(badge, LV_OPA_COVER, 0);
    lv_obj_add_flag(badge, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_t *glyph = label(badge, &lv_font_montserrat_22, 0xFFFFFF, drawing ? LV_SYMBOL_EDIT : LV_SYMBOL_PLAY);
    lv_obj_align(glyph, LV_ALIGN_CENTER, drawing ? 0 : 2, 0);   // the triangle's weight, centred

    lv_obj_t *wait = NULL, *rline = NULL;
    if (drawing) {
        camcard_wait_make(clip, title, &wait, &rline);
        lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);   // (the corner badge: the picture's)
        lv_obj_set_style_bg_color(clip, lv_color_hex(CAMCARD_WAIT_BG), 0);
    }   // (the corner badge: the picture's)

    if (cid) {   // remembered by id: opening the alert jumps here; the worker brings its picture
        int k = s_camcard_n++ % CAMCARDS;
        if (s_camcards[k].clip) {   // a ninth card: the oldest's slot (its bubble stays, dark)
            camcard_drop_px(k);
            camcard_small_free(k);
            if (s_camcards[k].spin) lv_obj_add_flag(s_camcards[k].spin, LV_OBJ_FLAG_HIDDEN);
        }
        snprintf(s_camcards[k].id, sizeof(s_camcards[k].id), "%s", id);
        snprintf(s_camcards[k].title, sizeof(s_camcards[k].title), "%s", title);
        snprintf(s_camcards[k].sub, sizeof(s_camcards[k].sub), "%s", sub ? sub : "");
        snprintf(s_camcard_newest, sizeof(s_camcard_newest), "%s", id);   // its pixels come as Messages opens
        s_camcards[k].clip = clip;
        s_camcards[k].im = im;
        s_camcards[k].small_im = small_im;
        for (int i = 0; i < MEDIA_PARTS; i++) s_camcards[k].part[i] = part[i];
        s_camcards[k].spin = spin;
        s_camcards[k].badge = badge;
        s_camcards[k].words = words;
        s_camcards[k].ptail = ptail;
        s_camcards[k].drawing = drawing;
        s_camcards[k].wait = wait;
        s_camcards[k].rline = rline;
        s_camcards[k].revealed = s_camcards[k].had_px = false;
        s_camcards[k].shown = true;   // a drawing's bubble too: in the chat from the start, waiting
        s_camcards[k].noroom = s_camcards[k].reveal_wait = s_camcards[k].on_glass = false;
        s_camcards[k].seen_at = s_camcards[k].back_us = 0;
        if (drawing) { lv_obj_add_flag(ptail, LV_OBJ_FLAG_HIDDEN); s_wait_clip = clip; }
        s_camcards[k].dstate = drawing ? DC_LOADING : DC_NONE;
        for (int j = 0; j < CAMCARDS; j++) camcard_spin_sync(j);   // only the newest video can be loading
    }
    regroup();
    // arriving while you read Messages: the view stays where you are (it's below, the newest). A drawing is brought into
    // view as it shows (camcard_show), even scrolled back (22 Dec);
    // with Messages closed it's at the bottom when it opens
    if (focus || drawing || !sheet_open(SHEET_CHAT)) scroll_newest();   // a drawing's waiting bubble: in view (it's the news)
    bsp_display_unlock();
    ESP_LOGI("nav", "%s %s in the chat%s", drawing ? "drawing" : "camera alert", id, focus ? "" : " (ahead of time)");
    return true;
}
bool nav_chat_camera(const char *id, const char *title, const char *sub, const char *when, bool focus)
{
    return card_make(id, title, sub, when, focus, false);
}

// ---- drawings (draw.c): the bubble, its state, and its picture
// draw.c makes it only once it's drawn or has failed (the status pill says it's on its way till then), so it's the newest row
bool nav_chat_drawing(const char *id, const char *subject, const char *when)
{
    bsp_display_lock(-1);
    tw_puffs_shows("a drawing");
    bsp_display_unlock();
    return card_make(id, subject, "", when, false, true);
}
// Every landing goes through here (camcard_show): the bubble the newest row, at the end of the chat, whatever came after
// its row was made: a drawing tried again (its old row, hidden while it drew), "Tap to show the drawing", a failure.
// Words still coming in don't hold it back (until 22 Dec they did, and it stayed where it was asked for: in line with the request).
// The caller scrolls to it. Display lock held
static void camcard_to_bottom(int k)
{
    if (!s_camcards[k].clip) return;
    drawing_turn_end();
    lv_obj_t *row = lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip));
    if (lv_obj_get_index(row) == (int32_t)lv_obj_get_child_count(s_chat_list) - 1) return;
    lv_obj_move_to_index(row, -1);
    regroup();
}
// The big reveal (22 Dec, the media bubble): a new drawing opens full screen by itself, as a tap would, once it
// has landed and scrolled into view, and stays up till a tap or a swipe closes it (22 Dec).
// In a call too, over any
// screen; the call goes on under it. Once per drawing (revealed), only as it first turns into a picture: never on
// scroll-back, a decode from the SD card, or for a video. Later only if a player is already up, or there's no room
// for its picture (draw.c open_one: then once the call or ask is over, when memory comes back)
static bool reveal_ok(void) { return !cam_alert_showing(); }
#define REVEAL_LATER_US (10LL * 60 * 1000000)   // not after 10 minutes: by then it's old news
// A failed drawing says so in a normal Puffs text bubble, white with black ink like any reply (22 Dec):
// the media bubble itself becomes that bubble (still the tap to try
// again), the spinner and badge hidden; back to the dark media bubble when it draws again. Display lock held
static void camcard_fail_look(int k, bool fail, const char *words)
{
    lv_obj_t *clip = s_camcards[k].clip, *c = clip ? lv_obj_get_parent(clip) : NULL, *w = s_camcards[k].words;
    if (!c || !w) return;
    lv_label_set_text(w, fail ? words : "");
    if (fail) {
        lv_obj_add_flag(s_camcards[k].badge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_camcards[k].im, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_x(c, CHAT_COL_X);
        lv_obj_set_size(clip, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_align(clip, LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(clip, 0, 0);
        lv_obj_set_style_radius(clip, s_bubble_r, 0);
        lv_obj_set_style_bg_color(clip, lv_color_hex(CHAT_C_PAL), 0);
        lv_obj_set_style_bg_opa(clip, LV_OPA_COVER, 0);
        const lv_image_dsc_t *t = nav_tail(CHAT_C_PAL, s_bubble_r, true);   // a reply's own tail, white
        if (s_camcards[k].ptail && t) lv_image_set_src(s_camcards[k].ptail, t);
        if (s_camcards[k].ptail) lv_obj_remove_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_max_width(clip, CHAT_BUBBLE_MAX, 0);
        lv_obj_set_style_pad_hor(clip, CHAT_PAD_H, 0);
        lv_obj_set_style_pad_ver(clip, CHAT_PAD_V, 0);
        lv_obj_set_style_text_font(w, &s_chat_font, 0);
        lv_obj_set_style_text_color(w, lv_color_hex(CHAT_C_PAL_INK), 0);
        lv_obj_set_style_text_align(w, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_line_space(w, CHAT_LINE_GAP, 0);
        lv_obj_set_width(w, LV_SIZE_CONTENT);
        lv_obj_set_style_max_width(w, CHAT_BUBBLE_MAX - 2 * CHAT_PAD_H, 0);
        lv_obj_set_align(w, LV_ALIGN_TOP_LEFT);
        lv_obj_remove_flag(w, LV_OBJ_FLAG_HIDDEN);
    } else {   // the media bubble again
        lv_obj_add_flag(w, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_camcards[k].badge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_camcards[k].im, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(c, CAMCARD_W, CAMCARD_H);
        lv_obj_set_x(c, CHAT_COL_X);
        lv_obj_set_style_pad_all(clip, 0, 0);
        lv_obj_set_style_max_width(clip, LV_COORD_MAX, 0);
        lv_obj_set_size(clip, CAMCARD_W, CAMCARD_H);
        lv_obj_center(clip);
        lv_obj_set_style_radius(clip, s_bubble_r, 0);
        lv_obj_set_style_bg_color(clip, lv_color_hex(CAMCARD_DARK), 0);
        const lv_image_dsc_t *t = nav_tail(CAMCARD_DARK, s_bubble_r, true);
        if (s_camcards[k].ptail && t) lv_image_set_src(s_camcards[k].ptail, t);
        if (s_camcards[k].ptail && !camcard_px(k)) lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);   // dark, no tail
    }
}
void nav_chat_drawing_state(const char *id, int state, const char *words)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k >= 0 && s_camcards[k].drawing) {
        bool pic = state == DC_PICTURE, loading = state == DC_LOADING, failed = !pic && !loading;
        bool reveal = draw_reveal_due((dcard_t)s_camcards[k].dstate, (dcard_t)state, &s_camcards[k].revealed);
        bool landed = s_camcards[k].dstate == DC_LOADING && !loading;
        s_camcards[k].dstate = state;
        camcard_spin_sync(k);
        // a failure: its words in a normal Puffs bubble; a tap tries again (draw_card_next DE_TAP)
        camcard_fail_look(k, failed && words && *words, words);
        if (!pic) camcard_drop_px(k);
        // waiting: the tiles, the pencil and their words, the corner badge hidden; anything else: they go
        if (s_camcards[k].wait) {
            if (loading) lv_obj_remove_flag(s_camcards[k].wait, LV_OBJ_FLAG_HIDDEN);
            else { draw_wait_stop(s_camcards[k].wait); lv_obj_add_flag(s_camcards[k].wait, LV_OBJ_FLAG_HIDDEN); }
        }
        if (loading && s_camcards[k].clip) lv_obj_set_style_bg_color(s_camcards[k].clip, lv_color_hex(CAMCARD_WAIT_BG), 0);   // (fail_look made it dark)
        if (loading && s_camcards[k].badge) lv_obj_add_flag(s_camcards[k].badge, LV_OBJ_FLAG_HIDDEN);
        else if (pic && s_camcards[k].badge) lv_obj_remove_flag(s_camcards[k].badge, LV_OBJ_FLAG_HIDDEN);
        if (loading) {   // drawn again (a tap after a failure): waiting at the bottom, its tiles from the start
            s_camcards[k].noroom = false;
            if (s_camcards[k].wait) draw_wait_progress(s_camcards[k].wait, 0);
            s_wait_clip = s_camcards[k].clip;
            camcard_to_bottom(k);
        } else if (s_wait_clip == s_camcards[k].clip) s_wait_clip = NULL;
        regroup();
        if (failed) camcard_show(k, true);   // "Couldn't draw that, tap to try again", the newest
        else if (landed && s_camcards[k].shown) { camcard_to_bottom(k); scroll_newest(); }
        if (reveal) { s_camcards[k].reveal_wait = true; if (s_camcards[k].shown && camcard_px(k)) camcard_reveal(k); }
    }
    bsp_display_unlock();
}
// How far the wait is and its line (draw_tick, about once a second): the words only if changed; the tiles and the bar keep
// count off the glass too, and move only on it (camcard_wait_seen)
void nav_chat_drawing_wait(const char *id, int permille, const char *line)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k >= 0 && s_camcards[k].drawing && s_camcards[k].wait && s_camcards[k].dstate == DC_LOADING) {
        if (line && strcmp(lv_label_get_text(s_camcards[k].rline), line)) {
            lv_label_set_text(s_camcards[k].rline, line);
            camcard_wait_fit(s_camcards[k].wait, s_camcards[k].rline, line);
        }
        draw_wait_progress(s_camcards[k].wait, permille);
    }
    bsp_display_unlock();
}
// Replaced by a newer ask while it drew: its waiting bubble goes (the newer one's comes in at the bottom)
void nav_chat_drawing_forget(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k >= 0 && s_camcards[k].drawing && s_camcards[k].clip) {
        lv_obj_t *row = lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip));
        if (s_wait_clip == s_camcards[k].clip) s_wait_clip = NULL;
        s_card_going = true;
        if (row) { lv_obj_delete(row); s_chat_count--; regroup(); }
        s_card_going = false;
    }
    bsp_display_unlock();
}
// Its big reveal, once its bubble is in the chat with its picture (not before: opening it would take the picture
// waiting for the bubble). Display lock held
static void reveal_later(const char *id, bool noroom)   // display lock held
{
    snprintf(s_reveal_later, sizeof(s_reveal_later), "%s", id);
    s_reveal_later_us = esp_timer_get_time();
    s_reveal_later_noroom = noroom;
}
static void camcard_reveal(int k)
{
    const char *id = s_camcards[k].id;
    s_camcards[k].reveal_wait = false;
    if (reveal_ok()) draw_card_reveal(id);   // draw.c logs "revealed" (or "later" with no room) once it's up
    else {
        reveal_later(id, false);
        use_log("drawing %s: later (the player is up)", id + 4);
    }
}
const char *nav_chat_scroll_why(void) { return s_scroll_why; }   // the last scroll_newest, for draw.c's log line
// No room for its full-screen picture (draw.c open_one): revealed once the call or ask is over. Any task
void nav_chat_drawing_reveal_later(const char *id)
{
    bsp_display_lock(-1);
    if (camcard_find(id) >= 0) reveal_later(id, true);
    bsp_display_unlock();
}
// Its full screen is up (draw.c full_show, before its bubble's picture): its card goes into the chat under it now, the
// small picture at its size (dark only if there was no memory even for that), and the chat goes to it. Its whole picture
// comes the same tick when there was room to make it from the full screen's, else once that closes (draw_tick's look). Never revealed a second time. Display lock taken
void nav_chat_drawing_placeholder(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k >= 0 && s_camcards[k].drawing && s_camcards[k].clip) {
        s_camcards[k].reveal_wait = false;   // it's full screen already
        if (!camcard_px(k)) camcard_bare(k);
        if (s_camcards[k].ptail) lv_obj_add_flag(s_camcards[k].ptail, LV_OBJ_FLAG_HIDDEN);
        camcard_show(k, true);
        s_camcards[k].had_px = true;   // landed, seen full screen: its picture never moves it under what's said meanwhile (30 Dec)
    }
    bsp_display_unlock();
}
// Full screen is opening with this picture (px, side x side): the bubble's small one is made from it, before anything can
// be seen without one. The draw task
static uint8_t *small_make(const uint16_t *px, int side, const media_pic_t *m)
{
    uint8_t *b = psram_malloc_if_room(MEDIA_SMALL_BYTES, PSRAM_ROOM_SPARE);
    if (b) media_small_make(b, MEDIA_SMALL_W, MEDIA_SMALL_H, px, side, m, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP);
    return b;
}
void nav_chat_drawing_small(const char *id, const uint16_t *px, int side)
{
    bsp_display_lock(-1);
    snprintf(s_drawing_full, sizeof(s_drawing_full), "%s", id);
    int k = camcard_find(id);
    bool need = k >= 0 && s_camcards[k].drawing && !s_camcards[k].small;
    bsp_display_unlock();
    uint8_t *b = need ? small_make(px, side, NULL) : NULL;   // (outside the lock: a few ms)
    if (!b) return;
    bsp_display_lock(-1);
    if ((k = camcard_find(id)) >= 0 && s_camcards[k].drawing) { camcard_small_take(k, b); b = NULL; if (s_camcards[k].dstate == DC_PICTURE && !camcard_px(k)) camcard_bare(k); }
    bsp_display_unlock();
    heap_caps_free(b);
}
// What its bubble shows: 2 its picture, 1 the small one, 0 nothing (black), -1 it has none
int nav_chat_drawing_shows(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id), r = k < 0 || !s_camcards[k].drawing || s_camcards[k].dstate != DC_PICTURE || s_camcards[k].noroom ? -1
                                  : camcard_px(k) && !s_camcards[k].soft ? 2 : camcard_px(k) || s_camcards[k].small ? 1 : 0;
    bsp_display_unlock();
    return r;
}
// Its reveal closed by a finger (cam_alert.c): Messages, if that is what was under it, at the drawing. Home and any app stay as
// they were, and nothing is done in a talk or while anything moves (31 Dec). The card stays where it landed, in time order
// (22 Dec: moving it last after the call's rows lost it); it's brought into view there, and its picture is
// decoded again by draw_tick's look once it's on the glass. Display lock held
void nav_chat_drawing_closed(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    const bool stay = s_panel || s_v[SHEET_CHAT] < 1.0f || live_busy() || talk_busy() || nav_sheets_moving();
    if (!stay && k >= 0 && s_camcards[k].drawing && s_camcards[k].clip && s_camcards[k].shown) {
        chat_pads_bottom();
        chat_show_row(lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip)));
        use_log("drawing %s: full screen closed, Messages at it (%s)", id + 4, camcard_px(k) ? "its picture in" : "its picture coming");
    }
    bsp_display_unlock();
}
// The drawings in Messages, top to bottom, as "1 2 3, 0 lost" (numbers only): each keeps its place and its number, a new one
// comes last, none goes but the chat's oldest. draw.c logs it as each lands and as full screen closes; gallery_talk.py reads it
void nav_chat_drawing_order(char *out, size_t n)
{
    size_t at = 0;
    out[0] = 0;
    bsp_display_lock(-1);
    for (uint32_t i = 0; s_chat_list && i < lv_obj_get_child_count(s_chat_list); i++)
        for (int k = 0; k < CAMCARDS; k++)
            if (s_camcards[k].clip && s_camcards[k].drawing && s_camcards[k].dstate == DC_PICTURE &&
                lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip)) == lv_obj_get_child(s_chat_list, i) && at < n)
                at += snprintf(out + at, n - at, "%s%s", at ? " " : "", s_camcards[k].id + 4);
    if (at < n) snprintf(out + at, n - at, "%s%d lost", at ? ", " : "none, ", s_drawings_lost);
    bsp_display_unlock();
}
void nav_chat_drawing_drop_all(void)   // full screen is opening: one decoded drawing at a time (21 Dec: no room to
{                                      // open after a call); the card's comes back from the SD card when it's seen again
    bsp_display_lock(-1);
    for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].drawing) camcard_drop_px(k);
    bsp_display_unlock();
}
void nav_chat_drawing_drop_others(const char *id)   // full screen is opening: every drawing's picture but this one's
{
    bsp_display_lock(-1);
    for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].drawing && strcmp(s_camcards[k].id, id)) camcard_drop_px(k);
    bsp_display_unlock();
}
// its picture: the bubble's four parts, their RGB565 decoded by draw.c at the bubble's size (centre crop); its
// corners' alpha is made here and it becomes the card's bubble as it is: no second copy
bool nav_chat_drawing_bind(const char *id, media_pic_t *pic)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    bool took = k >= 0 && s_camcards[k].drawing && s_camcards[k].dstate == DC_PICTURE && pic && media_pic_ok(pic);
    bool small = took && !s_camcards[k].small;   // (it never was full screen: no room then)
    bsp_display_unlock();
    if (!took) return false;
    media_pic_round(pic, CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT, CHAT_TAIL_UP);   // (outside the lock: the corners' alpha, in place)
    uint8_t *b = small ? small_make(NULL, 0, pic) : NULL;
    bsp_display_lock(-1);
    k = camcard_find(id);   // (looked up again: it could have gone meanwhile)
    if (b && k >= 0 && s_camcards[k].drawing) { camcard_small_take(k, b); b = NULL; }
    if (k >= 0 && s_camcards[k].drawing && s_camcards[k].dstate == DC_PICTURE) camcard_take(k, pic);
    bsp_display_unlock();
    media_pic_free(pic);   // (empty if taken)
    heap_caps_free(b);
    return true;
}
// An animated drawing (draw.c): its badge's pencil becomes a play mark (the approved mockup), the same purple; a tap
// opens it full screen, where it loops
void nav_chat_drawing_anim(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    lv_obj_t *b = k >= 0 && s_camcards[k].drawing ? s_camcards[k].badge : NULL;
    lv_obj_t *g = b ? lv_obj_get_child(b, 0) : NULL;
    if (g) {
        lv_label_set_text(g, LV_SYMBOL_PLAY);
        lv_obj_align(g, LV_ALIGN_CENTER, 2, 0);   // the triangle's weight, centred (as a video's)
    }
    bsp_display_unlock();
}
// Still no room for its picture after the calm tries (draw.c): the white bubble "Tap to show the drawing" lands at the
// bottom; a tap tries again (draw_card_tap). Its picture, when it comes, makes it the media bubble again
void nav_chat_drawing_noroom(const char *id)
{
    bsp_display_lock(-1);
    int k = camcard_find(id);
    if (k >= 0 && s_camcards[k].drawing && !camcard_px(k)) {
        s_camcards[k].noroom = true;
        camcard_fail_look(k, true, "Tap to show the drawing");
        camcard_show(k, true);
    }
    bsp_display_unlock();
}
// Messages open, ~3x a second (draw_tick): a drawing's pixels go once its card is off the glass (owner's memory rule:
// re-decoded from the SD card when it's back), and the first drawn card in view without them is named in want
bool nav_chat_drawing_look(char *want, size_t n)
{
    if (want && n) want[0] = 0;
    char soft[24] = "";   // on the glass, only its small picture: enlarged below, off the lock
    static int missed;   // looks the scrolling LVGL task kept the lock through (22 Dec: drawings black for seconds)
    if (bsp_display_lock(20) != ESP_OK) { missed++; return false; }   // up to a frame: while a finger scrolls it's always held
    bool open = !lv_obj_has_flag(s_chat_sheet, LV_OBJ_FLAG_HIDDEN) && nav_chat_open();
    if (s_reveal_later[0] && esp_timer_get_time() - s_reveal_later_us > REVEAL_LATER_US) s_reveal_later[0] = 0;
    bool later_ok = reveal_ok() && (!s_reveal_later_noroom || (!live_busy() && !talk_busy()));
    if (s_reveal_later[0] && later_ok) {   // the player gone, or the call or ask over: the drawing's big reveal, once
        int k = camcard_find(s_reveal_later);
        if (k >= 0 && s_camcards[k].drawing && s_camcards[k].dstate == DC_PICTURE) {
            draw_card_reveal(s_reveal_later);
            use_log("drawing %s: big reveal %d s later", s_reveal_later + 4, (int)((esp_timer_get_time() - s_reveal_later_us) / 1000000));
        }
        s_reveal_later[0] = 0;
    }
    int64_t now = esp_timer_get_time();
    int near = -1, near_off = 0;   // the nearest out of view without its picture
    draw_pic_t c[CAMCARDS] = { 0 };
    const bool still = !nav_chat_moving();   // the SD card and its JPEG only while nothing moves
    bool off_held = false;   // a picture kept off the glass: only then is PSRAM's floor asked about
    for (int k = 0; k < CAMCARDS; k++) {
        if (!s_camcards[k].drawing || !s_camcards[k].clip) continue;
        const int off = open ? nav_chat_off(s_camcards[k].clip) : 0;
        const bool seen = open && !off;
        if (!s_camcards[k].shown) continue;   // (not in the chat yet: draw.c brings its picture)
        bool px = camcard_px(k), back = seen && !s_camcards[k].on_glass;
        s_camcards[k].on_glass = seen;
        if (seen) s_camcards[k].seen_at = now;
        else s_camcards[k].back_us = 0;   // gone again before its picture came
        if (back && px && s_camcards[k].dstate == DC_PICTURE)   // kept: there the moment it's back
            use_log("drawing %s: back on screen in 0 ms (cached)", s_camcards[k].id + 4);
        else if (back && !px && s_camcards[k].dstate == DC_PICTURE) {   // logged again as it binds
            s_camcards[k].back_us = now;
            use_log("drawing %s: back on screen without its picture, asked (%d looks missed; PSRAM free %u KB, largest %u KB)",
                    s_camcards[k].id + 4, missed, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                    (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
            missed = 0;
        }
        c[k] = (draw_pic_t){ .px = px, .seen = seen, .far = off > DRAW_PIC_FAR, .at = s_camcards[k].seen_at };
        off_held |= px && !seen;
        if (s_camcards[k].dstate != DC_PICTURE) continue;
        if (!seen) {
            if (open && (!px || s_camcards[k].soft) && off <= DRAW_PIC_NEAR && (near < 0 || off < near_off)) { near = k; near_off = off; }
            continue;
        }
        if (!px && s_camcards[k].small) { if (!soft[0]) strlcpy(soft, s_camcards[k].id, sizeof(soft)); }
        else if ((!px || s_camcards[k].soft) && still && want && !want[0]) strlcpy(want, s_camcards[k].id, n);
    }
    // off the glass, the most recently seen keep their pictures while PSRAM has room (draw_logic.h draw_pic_drop)
    if (off_held) {
        size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
        unsigned drop = draw_pic_drop(c, CAMCARDS, DRAW_PIC_KEEP, largest, DRAW_PIC_FLOOR);
        for (int k = 0; k < CAMCARDS; k++) if (drop >> k & 1u) {
            camcard_drop_px(k);
            use_log("drawing %s: picture let go off screen (%s; PSRAM largest %u KB)", s_camcards[k].id + 4,
                    c[k].far ? "a screen away" : largest < DRAW_PIC_FLOOR ? "memory" : "more than kept", (unsigned)(largest / 1024));
            c[k].px = false;
        }
    }
    // those on the glass have theirs: the next one to come into view, so it's there before it is
    if (near >= 0 && !soft[0] && !(want && want[0])) {
        if (c[near].px) { if (still && want) strlcpy(want, s_camcards[near].id, n); }   // enlarged already: its picture over it, no more memory
        else if (draw_pic_near(c, CAMCARDS, DRAW_PIC_KEEP, near_off, heap_caps_get_free_size(MALLOC_CAP_SPIRAM), heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                               media_pic_bytes(CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT), media_pic_largest(CAMCARD_IW, CAMCARD_H, s_bubble_r, CHAT_TAIL_OUT))) {
            if (s_camcards[near].small) strlcpy(soft, s_camcards[near].id, sizeof(soft));
            else if (still && want) strlcpy(want, s_camcards[near].id, n);
        }
    }
    bsp_display_unlock();
    if (soft[0] && camcard_soften(soft) && still && want && !want[0]) strlcpy(want, soft, n);   // its picture over it next
    return want && want[0];
}

void nav_chat_watch_pills_gone(void)
{
    bsp_display_lock(-1);
    for (int i = s_chat_list ? (int)lv_obj_get_child_count(s_chat_list) - 1 : -1; i >= 0; i--) {
        lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
        if (kind_of(row) != KIND_ACT) continue;
        lv_obj_t *b = lv_obj_get_child(row, -1);    // Watch it is the last of the two
        bool its = false;
        for (uint32_t k = 0; b && k < lv_obj_get_child_count(b); k++) {
            lv_obj_t *l = lv_obj_get_child(b, k);
            its |= lv_obj_check_type(l, &lv_label_class) && !strcmp(lv_label_get_text(l), "Watch it");
        }
        // tapped already: greyed, it stays as the record of your answer
        if (its && lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE)) { lv_obj_delete(row); regroup(); break; }
    }
    bsp_display_unlock();
}

// A reminder put away anywhere else (Now, by voice, Clear all, its swipe) keeps no Snooze / Done in Messages (31 Dec).
// A tapped answer stays, grey, as the record of it. Display lock held
void nav_chat_reminders_gone(bool (*up)(const char *id))
{
    bool any = false;
    for (int i = s_chat_list ? (int)lv_obj_get_child_count(s_chat_list) - 1 : -1; i >= 0; i--) {
        lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
        if (kind_of(row) != KIND_ACT) continue;
        lv_obj_t *b = lv_obj_get_child(row, 0);
        const chat_pill_t *p = NULL;   // (the button's own user data is its tick's: ui_micro_answer_attach)
        for (uint32_t k = b ? lv_obj_get_event_count(b) : 0; k-- && !p;) {
            lv_event_dsc_t *d = lv_obj_get_event_dsc(b, k);
            if (lv_event_dsc_get_cb(d) == chat_pill_cb) p = lv_event_dsc_get_user_data(d);
        }
        if (!p || !remind_id(p->id) || !lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE) || up(p->id)) continue;
        lv_obj_delete(row);
        any = true;
    }
    if (any) regroup();
}

void nav_chat_tap_inject(const char *id, const char *word)
{
    if (!id || !word || s_tap_new) return;
    strlcpy(s_tap_id, id, sizeof(s_tap_id));
    strlcpy(s_tap_word, word, sizeof(s_tap_word));
    s_tap_new = true;
    ESP_LOGI("nav", "chat pill tapped: %s on %s (Tell Puffs)", word, id);
    app_post(EV_CHAT_TAP, 0);
}

bool nav_chat_take_tap(char *id, size_t idn, char *word, size_t wn)
{
    if (!s_tap_new) return false;
    strlcpy(id, s_tap_id, idn);
    strlcpy(word, s_tap_word, wn);
    s_tap_new = false;
    return true;
}

void nav_chat_show(void)
{
    bsp_display_lock(-1);
    tw_leave_drawing();
    reply_arrived();
    bsp_display_unlock();
}

bool nav_chat_open(void) { return s_v[SHEET_CHAT] > 0; }
// Messages is on its way down: what sits over it on the top layer (the call's strip) goes now, not after it has gone
// (21 Dec)
bool nav_chat_leaving(void) { return s_chat_falling && s_v[SHEET_CHAT] > 0; }
// Voice chat (beta, voicechat.c): Messages in place at once, under its record screen as you send
void nav_chat_open_now(void)
{
    bsp_display_lock(-1);
    tw_leave_drawing();
    chat_touched();
    if (s_v[SHEET_CHAT] < 1.0f && s_drag != DRAG_CHAT && !s_panel) {
        watch_give_way("Messages opened");
        scroll_newest();
        stop_settle(SHEET_CHAT);
        apply_sheet(SHEET_CHAT, 1.0f);
    }
    bsp_display_unlock();
}
static bool s_pushing;   // Messages coming in from the right (nav_chat_push)
// Tell Puffs on a full-screen video (cam_alert.c, 20 Dec): Messages rises on the sheets' spring while the
// caller moves the video's frame into its card, step(v) with the same v. Everything is laid out before the first step:
// the card made if it isn't there, its picture (still: taken) in, resting where it will be. An app open under the
// player goes first (from Cameras, Messages never opened at all). done() at the end; the pictures match, so no swap shows.
static void (*s_fold_step)(float v, const uint16_t *still, bool drawn);
static void (*s_fold_done)(void);
// the video's frame (CAM_STILL_PX square), ours while it moves: the bubble's picture is made from it as it lands
// (nav_chat_fold_landed), so the two big pictures are never held together (22 Dec, the media bubble)
static uint16_t *s_fold_px;
static bool s_fold_rise;             // Messages comes up too (it wasn't open already)
static int s_fold_prep, s_fold_laid; // ms to the first step: all of it, and before Messages' picture
// Messages moves as one picture of itself on black, made just before the first step (20 Dec: a bit jerky:
// every step drew its live rows, up to 47 ms, and home beside them, under the video's repainted frame). The
// real sheet waits below the screen until it lands. No room for the picture: the live sheet moves, as before.
// 22 fps. Each frame the video was scaled into PSRAM, read back out of it, and drawn over the sheet's picture.
// Now both are written once, together, straight into LVGL's draw buffer (cam_fold_row), and nothing else is drawn.
static lv_obj_t *s_fold_back;
// In bands like an open's (ui_shot.h, 28 Dec): one 450 KB piece was rarely free coming out of the camera player, and
// the fold then drew its live sheet (19:06:17: 2269 kpx a frame, ~3x normal)
static EXT_RAM_BSS_ATTR ui_shot_t s_fold_pic;
static bool fold_held(void) { return s_fold_pic.n > 0; }
// the fold moving and settling (calm_fold_settling), read by the face's task: since when, and when it ended (ms; 0: not)
static _Atomic int64_t s_fold_t0_ms, s_fold_t1_ms;
static int64_t fold_now_ms(void) { return esp_timer_get_time() / 1000; }
bool nav_fold_settling(void) { return calm_fold_settling(atomic_load(&s_fold_t0_ms), atomic_load(&s_fold_t1_ms), fold_now_ms()); }
static void fold_mark_end(void) { if (atomic_load(&s_fold_t0_ms) && !atomic_load(&s_fold_t1_ms)) atomic_store(&s_fold_t1_ms, fold_now_ms()); }
static int s_fold_top, s_fold_vx, s_fold_vy, s_fold_w, s_fold_h, s_fold_tx, s_fold_ty;   // the sheet's top; the video now; where it lands
static void fold_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t c;
    if (!fold_held() || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_RGB565) return;
    if (!lv_area_intersect(&c, &layer->_clip_area, &s_fold_back->coords)) return;
    if (!ui_layer_drain(layer, "sheet fold")) return;   // what's under it, drawn first (as ui_backdrop.c)
    const uint16_t *still = s_fold_px;
    int ext = ((int)lv_area_get_width(&s_fold_pic.area) - 466) / 2;   // what the sheet draws past its edges
    for (int y = c.y1; y <= c.y2; y++) {
        uint16_t *d = (uint16_t *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride) + (c.x1 - layer->buf_area.x1);
        const uint16_t *sheet = y < s_fold_top ? NULL
            : (const uint16_t *)ui_shot_row(&s_fold_pic, y - s_fold_top + ext);
        if (sheet) sheet += ext;
        cam_fold_row(d, c.x1, c.x2, y, sheet, still, s_fold_vx, s_fold_vy, s_fold_w, s_fold_h);
    }
}
static void fold_cover_cb(lv_event_t *e)   // opaque: nothing under it is drawn
{
    lv_cover_check_info_t *info = lv_event_get_param(e);
    if (info->res != LV_COVER_RES_MASKED && fold_held() && lv_area_is_in(lv_event_get_cover_area(e), &s_fold_back->coords, 0))
        info->res = LV_COVER_RES_COVER;
}
static void fold_shot_drop(void)     // display lock held
{
    if (s_fold_back) lv_obj_delete(s_fold_back);
    s_fold_back = NULL;
    if (!fold_held()) return;
    ui_shot_free(&s_fold_pic);
    atomic_fetch_and(&s_sheet_busy, ~SB_FOLD_PIC);
}
static void fold_shot_place(int32_t px)
{
    s_fold_top = s_fold_rise ? 466 - px : 0;
    if (s_fold_top < 0) s_fold_top = 0;
    s_fold_w = cam_fold_at(px / SHEET_D, s_fold_tx, s_fold_ty, &s_fold_vx, &s_fold_vy, &s_fold_h);
    lv_obj_invalidate(s_fold_back);
}
static void fold_shot_take(void)
{
    fold_shot_drop();
    // as an open's picture (open_shot_take): Alerts' made-ahead picture first, then one piece, or bands with PSRAM's
    // floor kept (always bands in a call)
    int bands = ui_slide_bands(live_busy());
    if (!bands || !ui_shot_take(&s_fold_pic, s_chat_sheet, bands)) {
        use_log("tell puffs fold: no picture (%d bands): live", bands);
        return;
    }
    atomic_fetch_or(&s_sheet_busy, SB_FOLD_PIC);
    int32_t sw = lv_area_get_width(&s_fold_pic.area), sh = lv_area_get_height(&s_fold_pic.area);
    if (sw < 466 || sh < sw) { fold_shot_drop(); return; }
    s_fold_back = lv_obj_create(lv_obj_get_parent(s_chat_sheet));
    lv_obj_remove_style_all(s_fold_back);
    lv_obj_set_size(s_fold_back, 466, 466);
    lv_obj_remove_flag(s_fold_back, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_fold_back, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
    lv_obj_add_event_cb(s_fold_back, fold_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_fold_back, fold_cover_cb, LV_EVENT_COVER_CHECK, NULL);
    lv_obj_update_layout(s_fold_back);
    fold_shot_place(0);
}
static void fold_apply(void *o, int32_t px)
{
    (void)o;
    s_anim_steps++;
    if (fold_held()) { fold_shot_place(px); if (s_fold_rise) s_v[SHEET_CHAT] = px / SHEET_D; }
    else if (s_fold_rise) apply_sheet(SHEET_CHAT, px / SHEET_D);
    s_fold_step(px / SHEET_D, s_fold_px, fold_held());
}
static void fold_end(void *o)
{
    (void)o;
    int ms = (int)((esp_timer_get_time() - s_sm_t0) / 1000);
    if (ms > 0) use_log("tell puffs fold: %.1f fps (%d frames in %d ms, max %d ms, Messages %s, %s; ready in %d ms, %d before its picture)", s_sm_frames * 1000.0f / ms,
                        s_sm_frames, ms, s_sm_max, s_fold_rise ? "rising" : "already open", fold_held() ? (s_fold_pic.n > 1 ? "one picture in bands" : "one picture") : "live", s_fold_prep, s_fold_laid);
    sheet_meas_end(SHEET_CHAT);
    atomic_fetch_and(&s_sheet_busy, ~SB_MOVING(SHEET_CHAT));
    sprites_hold(HOLD_SHEET, false);
    fold_mark_end();   // settling from now (calm_fold_settling)
    s_fold_done();
}
void nav_chat_open_over(void)   // Messages in place at once, whatever app is open
{
    bsp_display_lock(-1);
    fold_mark_end();   // (a fold cut short: settling from now)
    fold_shot_drop();
    panel_close_now();
    stop_settle(SHEET_TRAY);
    apply_sheet(SHEET_TRAY, 0);
    s_drag = DRAG_NONE;
    nav_chat_open_now();
    bsp_display_unlock();
}
void nav_chat_fold_landed(void)   // display lock held: the player is gone; the pal stays covered under Messages
{
    if (s_v[SHEET_CHAT] > 0) apply_sheet(SHEET_CHAT, 1.0f);
    int k = s_fold_px ? camcard_find(s_fold_stay) : -1;
    media_pic_t m;
    bool b = camcard_bubble(s_fold_px, &m);   // the frame that moved, now the bubble's picture (s_fold_px freed)
    s_fold_px = NULL;
    if (b && k >= 0) camcard_take(k, &m);
    media_pic_free(&m);
    fold_shot_drop();   // the real sheet is where its picture was
    sprites_hold(HOLD_SHEET, false);
    fold_mark_end();
}
bool nav_chat_fold_moving(void) { return gp_spring_running(&s_v[SHEET_CHAT]); }   // display lock held
bool nav_chat_fold_in(const char *id, const char *title, const char *sub, uint16_t *still, int *cx, int *cy,
                      void (*step)(float v, const uint16_t *still, bool drawn), void (*done)(void))   // display lock held
{
    int64_t t0 = esp_timer_get_time();
    stop_settle(SHEET_CHAT);
    gp_spring_stop(&s_pop);
    if (s_turn != TURN_NONE || s_pushing) { heap_caps_free(still); return false; }
    heap_caps_free(s_fold_px);   // (one before that never landed)
    s_fold_px = NULL;
    s_fold_rise = s_v[SHEET_CHAT] < 1.0f;
    if (camcard_find(id) < 0) nav_chat_camera(id, title, sub, "", true);   // an older video: its card, made now
    int k = camcard_find(id);
    if (k < 0) { heap_caps_free(still); return false; }
    panel_close_now();
    stop_settle(SHEET_TRAY);
    apply_sheet(SHEET_TRAY, 0);
    s_drag = DRAG_NONE;
    chat_touched();
    s_camcard_ask_us = esp_timer_get_time();   // its picture is here: none read from the card meanwhile
    if (s_fold_rise) apply_sheet(SHEET_CHAT, 0.002f);   // shown, still below the screen: its first-time work now, not mid-move
    s_camcard_ask_us = 0;
    s_fold_px = still;   // its bubble is made as it lands; till then the dark bubble, under the moving frame
    s_camcards[k].had_px = true;   // (no loading spinner where it lands)
    camcard_spin_sync(k);
    chat_card_mid(id);
    lv_area_t a;
    lv_obj_update_layout(s_chat_sheet);
    lv_obj_get_coords(s_camcards[k].clip, &a);
    *cx = a.x1 - CHAT_TAIL_OUT + CAMCARD_IW / 2;   // the picture's middle: the bubble with its tail
    *cy = (a.y1 + a.y2 + 1) / 2 - lv_obj_get_style_translate_y(s_chat_sheet, 0);   // where it will rest, the sheet up
    snprintf(s_fold_stay, sizeof(s_fold_stay), "%s", id);
    s_fold_stay_at = esp_timer_get_time();
    atomic_store(&s_fold_t1_ms, 0);
    atomic_store(&s_fold_t0_ms, fold_now_ms());   // moving: the face's return and the older rows wait till it settles
    s_fold_step = step;
    s_fold_done = done;
    s_fold_tx = *cx; s_fold_ty = *cy;
    s_fold_laid = (int)((esp_timer_get_time() - t0) / 1000);
    fold_shot_take();
    s_fold_prep = (int)((esp_timer_get_time() - t0) / 1000);
    sheet_meas_begin(SHEET_CHAT);
    s_sm_fold = true;   // "tear: messages sheet fold open" (tear meter, 27 Dec)
    sheet_meas_release(SHEET_CHAT);
    sprites_hold(HOLD_SHEET, true);
    anim_clock_start();
    atomic_fetch_or(&s_sheet_busy, SB_MOVING(SHEET_CHAT));
    fold_apply(NULL, 1);
    gp_spring(&s_v[SHEET_CHAT], fold_apply, fold_end, 1, SHEET_D, 0, DRAG_SHEET_RESPONSE, DRAG_SHEET_DAMPING);
    return true;
}
// as the voice message folds in: in place at once. Gliding under it redrew Messages every frame (the fold: 26 -> 15 fps, 20 Dec)
void nav_chat_newest(void) { bsp_display_lock(-1); scroll_newest_ms(0); bsp_display_unlock(); }

// Messages is all the way in, the drop-and-bounce done and no finger on it: only then do alerts
// and pills get built into it (17 Dec: an alert opened, stalled halfway down for a
// second, then carried on: its bubble and three pills were built mid-bounce)
bool nav_chat_settled(void)
{
    return s_v[SHEET_CHAT] >= 0.999f && s_drag != DRAG_CHAT && !gp_spring_running(&s_v[SHEET_CHAT]) &&
           !gp_spring_running(&s_pop) && !s_pushing;
}

// An alert opened from the alerts list or stack (17 Dec): an iOS push, the 250 ms
// ease-out slide the Haptics pages and its back to the drawer use. Messages comes in from the right
// and the alerts move off to the left with it, edge to edge (they're on the top layer, over Messages,
// so they can't stay behind it at -30 %); under(x) moves them, done() closes them once it's in.
static void (*s_push_under)(int32_t x);
static void (*s_push_done)(void);
static void push_exec(void *o, int32_t v)
{
    (void)o;
    s_anim_steps++;
    lv_obj_set_style_translate_x(s_open_back ? s_open_back : s_chat_sheet, 466 - v, 0);
    if (s_push_under) s_push_under(-v);
}
static void push_end(lv_anim_t *a)
{
    (void)a;
    open_shot_drop();
    lv_obj_set_style_translate_x(s_chat_sheet, 0, 0);
    s_pushing = false;
    if (s_push_done) s_push_done();
    s_push_under = NULL;
    s_push_done = NULL;
    anim_clock_log("alert push");
}
bool nav_chat_push(void (*begin)(void), void (*under)(int32_t x), void (*done)(void), const char *card)
{
    bsp_display_lock(-1);
    chat_touched();
    bool ok = s_v[SHEET_CHAT] <= 0 && s_drag == DRAG_NONE && !s_panel && !s_pushing;
    if (ok) {
        // Everything first, then one move: the card is in its place and both screens are pictures of themselves
        // (31 Dec: the card came 1-2 s after Messages had landed, and both moved live)
        const int64_t t0 = esp_timer_get_time();
        stop_settle(SHEET_CHAT);
        s_pushing = true;
        nav_chat_bands_take();
        apply_sheet(SHEET_CHAT, 0.002f);   // shown, still off the glass: its first-time work now
        if (card) nav_chat_card_now(card);
        scroll_newest_ms(0);
        const int64_t t1 = esp_timer_get_time();
        begin();
        const int64_t t2 = esp_timer_get_time();
        const int bands = ui_slide_bands(live_busy());
        if (bands) open_shot_make(bands, false);
        if (s_open_back) lv_obj_set_style_translate_y(s_chat_sheet, 466, 0);   // the live one waits below the glass
        apply_sheet(SHEET_CHAT, 1.0f);
        use_log("messages push: %d ms before it moves (Messages %d, picture of the other %d, its own %d in %d pieces)", (int)((esp_timer_get_time() - t0) / 1000),
                (int)((t1 - t0) / 1000), (int)((t2 - t1) / 1000), (int)((esp_timer_get_time() - t2) / 1000), s_open_pic.pic.n);
        sprites_hold(HOLD_SHEET, true);
        s_push_under = under;
        s_push_done = done;
        push_exec(NULL, 0);
        anim_clock_start();
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, &s_pushing);
        lv_anim_set_exec_cb(&a, push_exec);
        lv_anim_set_values(&a, 0, 466);
        lv_anim_set_duration(&a, 250);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_completed_cb(&a, push_end);
        lv_anim_start(&a);
    }
    bsp_display_unlock();
    return ok;
}

// For the guide's screenshots (POST /api/show): open a screen the way a tap would,
// with no sound and no listening. Returns false for an unknown name.
// Scroll test (POST /api/show "chatscroll"): scrolls the open chat up and down
// for 4 s, as a finger would, and logs frames drawn and render time. It is how
// the choppy chat scrolling was measured (10 Dec).
static int64_t s_st_t0, s_st_render, s_st_start;
static int s_st_frames, s_st_steps, s_st_max;
static lv_timer_t *s_st_timer;
static lv_obj_t *s_st_hidden[160];
static int s_st_nhidden, s_st_variant;
static bool s_st_opaque;   // the sheet was made opaque for this run: put back after
static void st_hide(lv_obj_t *o)
{
    if (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) && s_st_nhidden < 160) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        s_st_hidden[s_st_nhidden++] = o;
    }
}
static int64_t s_st_wait, s_st_wait0, s_st_flush_t, s_st_flush0;
static int s_st_flushes;
static void st_render_cb(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_FLUSH_WAIT_START: s_st_wait0 = now; return;
    case LV_EVENT_FLUSH_WAIT_FINISH: if (s_st_wait0) s_st_wait += now - s_st_wait0; s_st_wait0 = 0; return;
    case LV_EVENT_FLUSH_START: s_st_flush0 = now; s_st_flushes++; return;
    case LV_EVENT_FLUSH_FINISH: if (s_st_flush0) s_st_flush_t += now - s_st_flush0; s_st_flush0 = 0; return;
    default: break;
    }
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { s_st_start = now; return; }
    if (!s_st_start) return;
    int ms = (int)((now - s_st_start) / 1000);
    s_st_render += now - s_st_start;
    s_st_start = 0;
    s_st_frames++;
    if (ms > s_st_max) s_st_max = ms;
}
static void st_tick(lv_timer_t *t)
{
    int64_t now = esp_timer_get_time();
    if (now - s_st_t0 > 4000000 || !s_chat_list) {
        lv_display_t *d = lv_display_get_default();
        lv_display_remove_event_cb_with_user_data(d, st_render_cb, NULL);
        for (int i = 0; i < s_st_nhidden; i++) lv_obj_remove_flag(s_st_hidden[i], LV_OBJ_FLAG_HIDDEN);
        if (s_st_opaque && !lv_obj_has_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN)) lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_TRANSP, 0);
        s_st_opaque = false;
        s_st_nhidden = 0;
        ui_meas_end("messages chatscroll");
        ESP_LOGI("nav", "chatscroll %d: %d frames in 4 s (%.1f fps), render avg %d ms, max %d ms, %d steps; "
                 "per frame %.1f flushes, %.1f ms waiting for the panel, %.1f ms in flush calls",
                 s_st_variant, s_st_frames, s_st_frames / 4.0f, s_st_frames ? (int)(s_st_render / 1000 / s_st_frames) : 0, s_st_max, s_st_steps,
                 s_st_frames ? (float)s_st_flushes / s_st_frames : 0, s_st_frames ? s_st_wait / 1000.0f / s_st_frames : 0,
                 s_st_frames ? s_st_flush_t / 1000.0f / s_st_frames : 0);
        perf_note("{\"k\":\"chatscroll\",\"variant\":%d,\"frames\":%d,\"fps\":%.1f,\"ravg\":%.1f,\"rmax\":%d,\"steps\":%d,"
                  "\"flushes\":%.1f,\"wait\":%.1f,\"flush\":%.1f,\"rows\":%d,\"scroll_px\":%d}",
                  s_st_variant, s_st_frames, s_st_frames / 4.0f, s_st_frames ? s_st_render / 1000.0f / s_st_frames : 0, s_st_max, s_st_steps,
                  s_st_frames ? (float)s_st_flushes / s_st_frames : 0, s_st_frames ? s_st_wait / 1000.0f / s_st_frames : 0,
                  s_st_frames ? s_st_flush_t / 1000.0f / s_st_frames : 0, (int)lv_obj_get_child_count(s_chat_list),
                  (int)(lv_obj_get_scroll_top(s_chat_list) + lv_obj_get_scroll_bottom(s_chat_list)));
        lv_timer_delete(t);
        s_st_timer = NULL;
        return;
    }
    // 24 px a step, turning every 20 steps
    lv_obj_scroll_by(s_chat_list, 0, (s_st_steps / 20) % 2 ? -24 : 24, LV_ANIM_OFF);
    s_st_steps++;
}
// variant 0: the chat as it is; 1: the floor, nothing but plain black;
// 2: no backdrop picture (plain black sheet); 3: no edge fades; 4: no bubbles
// (10 Dec: 16.5 fps -> 22 fps with one drawing thread and 48-line strips (40 since 28 Dec);
// the floor is ~48 fps. Hiding the weather card, the text or the tails each
// changed little: the cost is every object drawn again in every strip.)
static void chat_scroll_test(int variant)
{
    if (s_st_timer || !s_chat_list) return;
    chat_fill_all();   // the whole history, as before last-rows-first (a fill mid-test would move what it scrolls)
    s_st_variant = variant;
    s_st_nhidden = 0;
    // 2 and 4 hide one thing each (13 Dec): the backdrop, the bubbles. (3 hid the edge fades, now gone.)
    // What a variant gains over 0 is what that one thing costs a frame.
    if (variant == 1 || variant == 2) {
        st_hide(s_chat_bg);
        s_st_opaque = lv_obj_get_style_bg_opa(s_chat_sheet, 0) != LV_OPA_COVER;
        lv_obj_set_style_bg_opa(s_chat_sheet, LV_OPA_COVER, 0);
    }
    if (variant == 1 || variant == 4)
        for (uint32_t i = 0; i < lv_obj_get_child_count(s_chat_list); i++) st_hide(lv_obj_get_child(s_chat_list, i));
    s_st_t0 = esp_timer_get_time();
    s_st_render = 0; s_st_frames = 0; s_st_steps = 0; s_st_max = 0; s_st_start = 0;
    s_st_wait = s_st_flush_t = 0; s_st_flushes = 0; s_st_wait0 = s_st_flush0 = 0;
    lv_display_t *d = lv_display_get_default();
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_RENDER_START, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_RENDER_READY, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_START, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_FINISH, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_WAIT_START, NULL);
    lv_display_add_event_cb(d, st_render_cb, LV_EVENT_FLUSH_WAIT_FINISH, NULL);
    s_st_timer = lv_timer_create(st_tick, 16, NULL);
    ui_meas_begin("messages chatscroll");   // the 4 s test scroll (tear meter, 27 Dec)
    for (int32_t i = (int32_t)lv_obj_get_child_count(s_chat_list) - 1; i >= 0; i--) {   // weather has no screen of its own:
        lv_obj_t *row = lv_obj_get_child(s_chat_list, i);                              // its card in view says so (28 Dec)
        lv_area_t a;
        lv_obj_get_coords(row, &a);
        if (a.y2 < 0) break;
        if (a.y1 < 466 && kind_of(row) == KIND_CARD) { ui_meas_tag("over a card", NULL); break; }
    }
}

#if CONFIG_PUFFS_TEST_HOOKS
static bool s_handsfree;   // (defined with the chat's hands-free code below)
// the first label's text under o (a bubble row), for the test state dump
static const char *row_text(lv_obj_t *o)
{
    if (lv_obj_check_type(o, &lv_label_class)) return lv_label_get_text(o);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        const char *t = row_text(lv_obj_get_child(o, i));
        if (t && *t) return t;
    }
    return NULL;
}
void nav_test_dump(cJSON *o)
{
    bsp_display_lock(-1);
    cJSON_AddBoolToObject(o, "chat_open", nav_chat_open());
    cJSON_AddBoolToObject(o, "panel_open", nav_panel_open());
    cJSON_AddBoolToObject(o, "on_home", nav_on_home());
    cJSON_AddNumberToObject(o, "chat_turn", s_turn);
    cJSON_AddBoolToObject(o, "chat_handsfree_badge", s_handsfree);
    cJSON_AddBoolToObject(o, "pal_dots", s_live_dots != NULL);
    cJSON_AddBoolToObject(o, "you_dots", s_you_dots != NULL);
    cJSON *rows = cJSON_AddArrayToObject(o, "rows");
    static const char *kinds[] = { "none", "hint", "time", "you", "pal", "card" };
    uint32_t n = s_chat_list ? lv_obj_get_child_count(s_chat_list) : 0;
    for (uint32_t i = n > 10 ? n - 10 : 0; i < n; i++) {
        lv_obj_t *r = lv_obj_get_child(s_chat_list, i);
        int k = kind_of(r);
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "kind", k >= 0 && k <= 5 ? kinds[k] : "?");
        const char *t = row_text(r);
        char buf[161];
        snprintf(buf, sizeof(buf), "%s", t ? t : "");
        cJSON_AddStringToObject(e, "text", buf);
        cJSON_AddBoolToObject(e, "hidden", lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN));
        cJSON_AddItemToArray(rows, e);
    }
    bsp_display_unlock();
}
#endif

// Perf runs (13 Dec): made-up exchanges in the open chat so there is something to scroll.
// In memory only: nothing is saved to the card, "chatseed 0" (or a restart) takes them out.
static lv_obj_t *s_seed_rows[40];
static int s_seed_n;
static void chat_seed(int pairs)
{
    if (!s_chat_list) return;
    uint32_t n = lv_obj_get_child_count(s_chat_list);
    for (int k = 0; k < s_seed_n; k++)   // only rows still in the list (a new question may have cleared it)
        for (uint32_t i = 0; i < n; i++)
            if (lv_obj_get_child(s_chat_list, i) == s_seed_rows[k]) { lv_obj_delete(s_seed_rows[k]); n--; break; }
    s_seed_n = 0;
    static const char *you[] = { "What's the weather like on Saturday?", "Remind me what I said about the boat trip", "How long do I boil an egg?" };
    static const char *pal[] = {
        "Saturday looks dry and bright, around 14 degrees by the afternoon, with a light wind from the west.",
        "You said the boat trip needs booking before Friday, and that Sam is bringing the life jackets and the lunch.",
        "Six minutes for a soft yolk, nine for a firm one. Start timing once the water is back at a rolling boil." };
    if (pairs > 20) pairs = 20;
    if (pairs < 0) s_seed_rows[s_seed_n++] = lv_obj_get_parent(lv_obj_get_parent(bubble("Can you draw a happy fox in a meadow?", true)));   // what the practice's sample drawing shows
    for (int i = 0; i < pairs; i++) {
        s_seed_rows[s_seed_n++] = lv_obj_get_parent(lv_obj_get_parent(bubble(you[i % 3], true)));
        s_seed_rows[s_seed_n++] = lv_obj_get_parent(lv_obj_get_parent(bubble(pal[i % 3], false)));
    }
    regroup();
    scroll_newest();
}

static lv_obj_t *nav_chat_live_line_locked(const char *text);
// "placetalk 1".."4", "0": a made-up talk through the talk's own row steps, in the open chat, its bar up (no mic, no network but its card's map,
// no sound, nothing kept): 1 an older card for the same place, a question, the answer, its line and its card; 2 your next words, their wave
// first; 3 the next answer; 4 the talk's end; 0 its rows out again (31 Dec)
static lv_obj_t *s_ptalk_last;   // the row it began under
static int s_ptalk_step, s_ptalk_added, s_ptalk_lent;   // exchanges it counted; room lent so none of the real ones goes for it
static bool place_talk(int k)   // display lock held
{
    static const char CARD[] = "{\"place\":1,\"name\":\"Example Cafe\",\"addr\":\"1 Example Way\",\"hours\":\"Open until 9 PM\",\"map\":\"pe5a0000001\",\"chips\":[\"Cafe\"]}";
    if (!nav_chat_open() || live_busy() || talk_busy() || (!s_ptalk_step && s_turn != TURN_NONE)) return false;
    if (k && k != s_ptalk_step + 1) return false;
    int was = s_chat_count;
    if (k == 1) {
        chat_restore_once();
        s_ptalk_last = s_wait_clip ? NULL : lv_obj_get_child(s_chat_list, -1);   // (a waiting drawing stays under every new row: nothing would be after it, 31 Dec)
        if (!s_ptalk_last) return false;
        s_ptalk_added = 0;
        s_ptalk_lent = s_chat_count > 4 ? 4 : 0;
        s_chat_count -= s_ptalk_lent;
        was = s_chat_count;
        nav_chat_card_now(CARD);
        nav_chat_live_break();
        nav_chat_live_call(true);
        voicechat_demo(true);
        nav_chat_live_you("Where could we go after the museum?", false);
        nav_chat_live_say("How about Example Cafe? It's close by, and it's open until nine tonight.");
        live_flush();
        nav_chat_live_draft("Here's the spot:");
        s_card_preview = true;
        nav_chat_live_card(CARD);
        s_card_preview = false;
    } else if (k == 2) {
        s_turn = TURN_NONE;
        nav_chat_live_wave();
        nav_chat_live_you("Great, do they have", false);
        nav_chat_live_you("Great, do they have hot chocolate for all of us?", false);
    } else if (k == 3) {
        nav_chat_live_say("They do, and it's a short walk from the museum.");
        live_flush();
    } else if (k == 4) {
        voicechat_demo(false);
        nav_chat_live_line_locked("Call ended");
        nav_chat_live_call(false);
    } else if (!k && s_ptalk_step) {
        voicechat_demo(false);
        if (s_live_call) nav_chat_live_call(false);
        s_talk_card = s_card_row = NULL;
        s_card_held = false;
        s_you = s_you_dots = s_wave_you = s_live = s_live_dots = NULL;
        s_tw_target[0] = 0;
        lv_obj_t *wr = s_wait_clip ? lv_obj_get_parent(lv_obj_get_parent(s_wait_clip)) : NULL;   // a drawing asked for since: real, it stays
        if (lv_obj_is_valid(s_ptalk_last))
            for (lv_obj_t *o; (o = lv_obj_get_sibling(s_ptalk_last, 1)) && (o != wr || (o = lv_obj_get_sibling(wr, 1))); ) lv_obj_delete(o);
        s_chat_count += s_ptalk_lent - s_ptalk_added;
        was = s_chat_count;
        regroup();
        scroll_newest();
    } else return false;
    s_ptalk_added += s_chat_count - was;
    s_ptalk_step = k;
    return true;
}

// "face <name>" (26 Dec): a face shown on home to read its placement (its "face NAME: art ... shown at" line comes
// with the switch, voicechat.c bake), never saved as the owner's choice: no NVS write, no settings change. Back to the
// saved face after 60 s, at any touch, or with "face back". Unknown, hidden (moved out to sprites-retired) or retired
// names are refused. State and its timer under the display lock.
static face_show_t s_face_show;
static lv_timer_t *s_face_show_t;
static void face_show_end(int act)   // display lock held
{
    if (act == FACE_ACT_NONE) return;   // still showing (or nothing shown)
    if (s_face_show_t) { lv_timer_delete(s_face_show_t); s_face_show_t = NULL; }
    const char *saved = sprites_saved_pal();
    bool ok = act == FACE_ACT_BACK && sprites_preview_pal(saved);   // the saved one again: already saved, not written
    use_log("face back: %s%s", act == FACE_ACT_BACK ? saved : sprites_pal(),
            act == FACE_ACT_END ? " (another face came meanwhile)" : ok ? "" : " (FAILED: stays)");
}
static void face_show_tick_cb(lv_timer_t *t)
{
    (void)t;
    face_show_end(face_show_tick(&s_face_show, sprites_pal(), esp_timer_get_time() / 1000,
                                 (long long)lv_display_get_inactive_time(NULL)));
}
static bool face_show_cmd(const char *arg)
{
    bsp_display_lock(-1);
    bool ok = false;
    if (!strcmp(arg, "back")) {
        face_show_end(face_show_back(&s_face_show, sprites_pal()));
        ok = true;   // nothing shown: nothing to do
    } else {
        sprites_log_loops_for(120000);   // two minutes of loop, late-frame and restart lines, also for the saved face
        int c = face_show_check(arg, true, false);   // the name's shape first: nothing else reads a bad one
        if (c == FACE_OK) c = face_show_check(arg, sprites_pal_present(arg), false);   // hidden faces are off the card's scanned folder
        if (c != FACE_OK)
            use_log("face show: %.24s refused (%s)", arg, c == FACE_RETIRED ? "retired" : c == FACE_UNKNOWN ? "not on the card" : "bad name");
        else if (!sprites_preview_pal(arg))
            use_log("face show: %.24s refused (no room to switch)", arg);
        else {
            face_show_begin(&s_face_show, arg, esp_timer_get_time() / 1000);
            if (!s_face_show_t) s_face_show_t = lv_timer_create(face_show_tick_cb, 250, NULL);
            use_log("face show: %s (not saved)", arg);
            ok = true;
        }
    }
    bsp_display_unlock();
    return ok;
}

static void m_show(int page);
static bool remote_touch_blocked(void)   // the music task's state is read under the display lock
{
    bsp_display_lock(-1);
    bool on = nav_music_open();
    bsp_display_unlock();
    return on;
}
// nav_show "talkbar 1" / "talkbar 0" / "talkdemo" (27 Dec): talking from home for a screenshot, with no mic, no network
// and no buzz. talkbar 1: the glass bar on home with a made-up voice; talkdemo: that, then made-up words 1.2 s in that
// open Messages and fill your bubble a group at a time, the bar going 1.5 s after the last; talkbar 0: all of it gone
// (the made-up bubble out of Messages, Messages shut if it opened for it). Nothing is sent, kept or said.
static const char *const TDEMO_WORDS[] = {
    "What's", "What's the", "What's the weather", "What's the weather like",
    "What's the weather like tomorrow", "What's the weather like tomorrow morning?",
};
#define TDEMO_N        (int)(sizeof(TDEMO_WORDS) / sizeof(TDEMO_WORDS[0]))
#define TDEMO_FIRST_MS 1200
#define TDEMO_EVERY_MS 500
static int64_t s_tdemo_t0;
static int s_tdemo_i;
static lv_obj_t *s_tdemo_row;
static bool s_tdemo_opened;
static void tdemo_clear(void)   // display lock held
{
    if (s_tdemo) { lv_timer_delete(s_tdemo); s_tdemo = NULL; }
    voicechat_demo(false);
    if (s_tdemo_row && lv_obj_is_valid(s_tdemo_row)) {
        if (s_you && lv_obj_is_valid(s_you) && lv_obj_get_parent(lv_obj_get_parent(s_you)) == s_tdemo_row) {
            s_you = NULL; s_you_dots = NULL; s_turn = TURN_NONE;
        }
        lv_obj_delete(s_tdemo_row);
        if (s_chat_count > 0) s_chat_count--;
        regroup();
    }
    s_tdemo_row = NULL;
    s_tw_target[0] = 0;
    s_tw_quiet = false;
    s_tw_wait = false;
    s_tw.on = false;
}
static void tdemo_tick(lv_timer_t *t)
{
    (void)t;
    int64_t ms = esp_timer_get_time() / 1000 - s_tdemo_t0;
    if (s_tdemo_i < TDEMO_N && ms >= TDEMO_FIRST_MS + s_tdemo_i * TDEMO_EVERY_MS) {
        if (s_tdemo_i == 0) {   // your turn, as nav_chat_listen makes it: the blue bubble, waiting in a shut Messages
            if (s_turn != TURN_NONE) { tdemo_clear(); return; }   // a real turn came first: the demo gives way
            chat_touched();
            live_flush();
            make_room();
            nav_chat_mid_end();
            reply_dots_end();
            you_typing();
            s_turn = TURN_LISTENING;
            s_chat_count++;
            s_tdemo_row = lv_obj_get_parent(lv_obj_get_parent(s_you));
        }
        const char *w = TDEMO_WORDS[s_tdemo_i++];
        tw_step_t st = tw_on_partial(s_turn == TURN_LISTENING && s_you, s_v[SHEET_CHAT] > 0, s_tw_wait, w);
        if (st == TW_OPEN_FILL) { s_tdemo_opened = true; tw_open_locked("talkdemo"); }
        if (st != TW_IGNORE) { you_pace(w); follow(); }
    } else if (s_tdemo_i >= TDEMO_N && ms >= TDEMO_FIRST_MS + TDEMO_N * TDEMO_EVERY_MS + 1500) {
        voicechat_demo(false);   // the bar goes; the bubble stays for the picture (talkbar 0 takes it out)
        you_pace_flush();
        if (s_turn == TURN_LISTENING) s_turn = TURN_NONE;
        s_you = NULL; s_you_dots = NULL;
        s_tw_quiet = false;
        lv_timer_delete(s_tdemo);
        s_tdemo = NULL;
    }
}
static bool s_tdemo_call;   // the practice's, in a call that holds memory only (gallery_talk.c)
static bool tdemo_cmd(const char *what)
{
    if (talk_busy() || (live_busy() && !s_tdemo_call)) return false;   // never over a real turn
    bool ok = true, home = false;
    bsp_display_lock(-1);
    if (!strcmp(what, "talkbar 0")) {
        home = s_tdemo_opened && s_v[SHEET_CHAT] > 0;
        s_tdemo_opened = false;
        tdemo_clear();
        ui_frost_freeze_blur(false);
    } else if (!strcmp(what, "talkbar 1")) {
        voicechat_demo(true);
    } else if (!strncmp(what, "talkbar wave ", 13) || !strncmp(what, "talkbar blur ", 13)) {
        // (27 Dec) splitting the bar's cost over a face: "wave 0" holds the strip still, "blur 0" keeps every glass's
        // last blur; 1 lets it go again. Silent: no mic, no network, no buzz
        bool on = what[13] == '1';
        if (what[8] == 'w') voicechat_demo_wave(on);
        else ui_frost_freeze_blur(!on);
    } else {   // talkdemo
        if (s_tdemo || s_turn != TURN_NONE || s_v[SHEET_CHAT] > 0 || !tw_home_now()) ok = false;   // from a resting home only
        else {
            tdemo_clear();
            s_tdemo_opened = false;
            s_tw_quiet = true;
            s_tw_wait = true;
            s_tw_draw = drawing_open();
            s_tw_mine = s_tw_draw ? gallery_drawing_id() : 0;
            memset(&s_tw, 0, sizeof(s_tw));
            s_tw_group_ms = 0;
            s_tdemo_i = 0;
            s_tdemo_t0 = esp_timer_get_time() / 1000;
            voicechat_demo(true);
            s_tdemo = lv_timer_create(tdemo_tick, 50, NULL);
        }
    }
    bsp_display_unlock();
    if (home) nav_home();
    use_log("remote: %s%s", what, ok ? "" : " refused");
    return ok;
}

void nav_talk_practice(bool on)
{
    s_tdemo_call = true;
    tdemo_cmd(on ? "talkdemo" : "talkbar 0");
    s_tdemo_call = false;
}
// The practice's Messages: the real rows hidden and their cards put aside while it runs (no screenshot of it has one, and
// its own cards take none of their places), then its rows deleted and the real ones back as they were. An alert that
// came meanwhile stays. false: a turn is under way, or no room
int nav_chat_rows(void)   // the rows Messages shows, hidden ones not counted
{
    int n = 0;
    bsp_display_lock(-1);
    for (uint32_t i = 0; s_chat_list && i < lv_obj_get_child_count(s_chat_list); i++) n += !lv_obj_has_flag(lv_obj_get_child(s_chat_list, i), LV_OBJ_FLAG_HIDDEN);
    bsp_display_unlock();
    return n;
}
bool nav_practice_rows(bool on)
{
    static typeof(s_camcards[0]) *keep;
    static int count, cam_n;
    static int64_t last;
    static char newest[sizeof(s_camcard_newest)];
    bsp_display_lock(-1);
    bool ok = on ? !s_prac_on && s_turn == TURN_NONE && s_chat_list != NULL : s_prac_on;
    if (ok && on) {
        chat_restore_once();
        camcards_release(true);
        ok = (keep = heap_caps_malloc(sizeof(s_camcards), MALLOC_CAP_SPIRAM)) != NULL;
        if (ok) {
            memcpy(keep, s_camcards, sizeof(s_camcards));
            memset(s_camcards, 0, sizeof(s_camcards));
            memcpy(newest, s_camcard_newest, sizeof(newest));
            s_camcard_newest[0] = 0;
            cam_n = s_camcard_n;
            count = s_chat_count;
            last = s_last_msg_ms;
            s_chat_count = 1;   // (never 0, which cleans the list; never enough to let a real one go)
            for (uint32_t i = 0; i < lv_obj_get_child_count(s_chat_list); i++) {
                lv_obj_t *r = lv_obj_get_child(s_chat_list, i);
                if (!lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_USER_4);
                else lv_obj_add_flag(r, LV_OBJ_FLAG_USER_3);   // (hidden before: it stays so)
            }
            s_prac_mine = NULL;
            s_prac_on = true;
        }
    } else if (ok) {
        tdemo_clear();
        if (s_prac_mine && lv_obj_is_valid(s_prac_mine)) lv_obj_delete(s_prac_mine);
        s_prac_mine = NULL;
        camcards_release(true);
        s_card_going = true;
        for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].clip && s_camcards[k].drawing) lv_obj_delete(lv_obj_get_parent(lv_obj_get_parent(s_camcards[k].clip)));
        s_card_going = false;
        for (int i = (int)lv_obj_get_child_count(s_chat_list) - 1; i >= 0; i--) {
            lv_obj_t *r = lv_obj_get_child(s_chat_list, i);
            if (lv_obj_has_flag(r, LV_OBJ_FLAG_USER_4)) lv_obj_remove_flag(r, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_USER_4);
            else if (lv_obj_has_flag(r, LV_OBJ_FLAG_USER_3)) lv_obj_remove_flag(r, LV_OBJ_FLAG_USER_3);
            else if (kind_of(r) == KIND_TIME) lv_obj_delete(r);
        }
        bool alert = false;
        for (int k = 0; k < CAMCARDS; k++) if (s_camcards[k].clip) {   // an alert's, come meanwhile
            typeof(s_camcards[0]) *to = &keep[cam_n++ % CAMCARDS];
            *to = s_camcards[k];
            memcpy(newest, to->id, sizeof(newest));
            count++;
            alert = true;
        }
        memcpy(s_camcards, keep, sizeof(s_camcards));
        memcpy(s_camcard_newest, newest, sizeof(newest));
        s_camcard_n = cam_n;
        s_chat_count = count;
        if (!alert) s_last_msg_ms = last;
        heap_caps_free(keep);
        keep = NULL;
        s_prac_on = false;
        regroup();
    }
    bsp_display_unlock();
    return ok;
}
static bool tiles_join(const char *name, bool in) { (void)name; use_log("tiles: a made-up room %s", in ? "in" : "out"); return in; }
static void tiles_take(const char *name) { (void)name; use_log("tiles: a made-up room taken over"); }
static void tiles_vol(const char *room, int v, int from, bool last) { if (last) use_log("tiles: made-up %s %d -> %d", *room ? "room" : "bar", from, v); }
static void tiles_watch(lv_timer_t *t)   // the made-up sheet went: the pal moves again
{
    if (speaker_tiles_up()) return;
    lv_obj_remove_local_style_prop(lv_layer_top(), LV_STYLE_OPA, 0);
    for (uint32_t i = 0; i < lv_obj_get_child_count(lv_layer_top()); i++) lv_obj_remove_local_style_prop(lv_obj_get_child(lv_layer_top(), i), LV_STYLE_OPA_LAYERED, 0);
    sprites_hold(HOLD_COVER, false);
    lv_timer_delete(t);
}
static bool show_do(const char *what)
{
    if (!strcmp(what, "press") || !strcmp(what, "press firm")) { press_force_act(what[5]); return true; }   // then a "stroke" that stays
    if (!strncmp(what, "gtalk ", 6)) return gallery_talk_practice(atoi(what + 6));   // a talk about a drawing, silent (gallery_talk.c)
    // "draw:<subject>": a drawing into Messages as if asked for in a call (22 Dec: the owner asked for two lost ones again)
    if (!strncmp(what, "draw:", 5)) return what[5] && draw_start(what + 5);
    // "drawgif:<subject>": an animated drawing from the sample GIF the Mac holds (tools/puffs_draw_test.py), no request
    if (!strncmp(what, "drawgif:", 8)) return what[8] && draw_test_gif(what + 8);
    if (what[0] == 'm' && (what[1] == ':' || isdigit((unsigned char)what[1]))) {   // "m:<cmd>", "m3000:<cmd>": that command, every frame timed
        int ms = what[1] == ':' ? 1500 : atoi(what + 1);
        const char *cmd = strchr(what, ':');
        if (!cmd || ms < 100 || ms > 20000) return false;
        cmd++;
        if (!strncmp(cmd, FIRST_ROOM_CMD, sizeof(FIRST_ROOM_CMD) - 1)) return false;   // nothing to time, and its name stays out of the meter's lines
        bsp_display_lock(-1);
        bool ok = perf_meter_begin(cmd, ms);
        bsp_display_unlock();
        if (!ok) return false;
        int64_t t0 = esp_timer_get_time();
        ok = nav_show(cmd);
        perf_meter_cmd_ms((int)((esp_timer_get_time() - t0) / 1000));
        return ok;
    }
    // no remote finger on Music: a stroke there can reach real speakers (volume, play, the group). Refused while
    // Music is the panel, whatever is over it (26 Dec)
    if ((!strncmp(what, "stroke ", 7) || !strncmp(what, "fpsswipe ", 9)) && remote_touch_blocked()) {
        use_log("remote: refused \"%.24s\": Music is open (its touches reach the speakers)", what);
        return false;
    }
    if (!strcmp(what, "awake")) {   // counts as a touch: the screen wakes and stays (no finger sent)
        bsp_display_lock(-1); lv_display_trigger_activity(NULL); bsp_display_unlock(); return true;
    }
    if (!strcmp(what, "wait")) return true;   // "m2000:wait": meter what is on screen, change nothing
    if (!strncmp(what, "face ", 5)) return face_show_cmd(what + 5);   // "face <name>", "face back": shown, never saved
    if (!strncmp(what, "heap", 4) && (!what[4] || what[4] == ' ')) { perf_heap_report(what[4] ? what + 5 : ""); return true; }
    if (!strcmp(what, "swapbench")) { perf_swap_bench(); return true; }
    if (!strncmp(what, "stroke ", 7)) {
        int x0, y0, x1, y1, ms;
        if (sscanf(what + 7, "%d %d %d %d %d", &x0, &y0, &x1, &y1, &ms) != 5) return false;
        bsp_display_lock(-1); bool r = ui_fps_stroke(x0, y0, x1, y1, ms); bsp_display_unlock(); return r;
    }
    if (!strncmp(what, REST_LEVEL_CMD, sizeof(REST_LEVEL_CMD) - 1)) return rest_level_cmd(what + sizeof(REST_LEVEL_CMD) - 1);   // no wake, no touch
    if (!strncmp(what, FIRST_ROOM_CMD, sizeof(FIRST_ROOM_CMD) - 1)) { bool kept; return !first_room_cmd(what + sizeof(FIRST_ROOM_CMD) - 1, &kept); }
    if (!strncmp(what, "camera ", 7)) { watch_camera(what); return true; }   // the bridge: a camera alert, now (cam_alert.h)
    if (!strncmp(what, "camseed ", 8)) return camapp_seed(atoi(what + 8));
    if (!strncmp(what, "camlist ", 8)) return watch_cam_practice(atoi(what + 8));
    if (!strncmp(what, "alertseed", 9)) { watch_perf_seed(atoi(what + 9)); return true; }
    if (!strcmp(what, "alertpos")) { watch_perf_pos(); return true; }
    // the screen pass, no call: a voice message waiting for its words ("livewave"), its words ("livewords:<text>"), and
    // gone again ("liveclear"). Its look only: no fold (that needs the call's strip), nothing kept or sent
    if (!strcmp(what, "livewave")) {
        nav_chat_live_open();
        bsp_display_lock(-1);
        bool idle = s_turn == TURN_NONE && !s_live_call;
        bsp_display_unlock();
        if (!idle) return false;
        voicechat_wave_sample(true);
        nav_chat_live_wave();
        voicechat_wave_sample(false);
        bsp_display_lock(-1);
        s_test_wave_row = s_wave_you ? lv_obj_get_parent(lv_obj_get_parent(s_wave_you)) : NULL;
        bsp_display_unlock();
        return s_test_wave_row != NULL;
    }
    if (!strncmp(what, "livewords:", 10)) {
        if (!s_test_wave_row || !what[10]) return false;
        nav_chat_live_you(what + 10, false);
        nav_chat_live_break();
        return true;
    }
    if (!strcmp(what, "liveclear")) {
        bsp_display_lock(-1);
        bool had = s_test_wave_row && lv_obj_is_valid(s_test_wave_row);
        if (had) {
            if (s_wave_you && lv_obj_get_parent(lv_obj_get_parent(s_wave_you)) == s_test_wave_row) s_wave_you = NULL;
            lv_obj_delete(s_test_wave_row);
            s_you = NULL; s_you_dots = NULL; s_turn = TURN_NONE;
            regroup();
        }
        s_test_wave_row = NULL;
        bsp_display_unlock();
        return had;
    }
    if (!strcmp(what, "talkbar 1") || !strcmp(what, "talkbar 0") || !strcmp(what, "talkdemo") ||
        !strcmp(what, "talkbar wave 0") || !strcmp(what, "talkbar wave 1") || !strcmp(what, "talkbar blur 0") ||
        !strcmp(what, "talkbar blur 1")) return tdemo_cmd(what);
    if (!strcmp(what, "calagain")) return mailcal_look_again();   // its calendars, looked for again in Fastmail (mailcal.h)
    if (!strncmp(what, "donetest ", 9)) return watch_done_practice(atoi(what + 9));
    if (!strncmp(what, "callsim drop ", 13)) { int s = atoi(what + 13); return s >= 1 && s <= 20 && live_sim_drop(s); }   // Wi-Fi really off for s seconds in it
    if (!strncmp(what, "callsim dead ", 13)) { int s = atoi(what + 13); return s >= 1 && s <= 20 && live_sim_dead(s); }   // the same, and its link never wakes up
    if (!strncmp(what, "callsim ", 8)) { int kb = atoi(what + 8); return kb >= 40 && kb <= 1000 && live_sim_start_full(3000, kb); }   // the same with slow memory squeezed to that
    if (!strcmp(what, "callsim")) return live_sim_start();   // a call's memory, silent, no network (27 Dec soak)
    if (!strcmp(what, "homeerr") || !strcmp(what, "homeerr long")) {   // (27 Dec) a failed call's line on home, for a
        // screenshot: the toast only, made-up words, no buzz, no sound, no call
        if (!nav_on_home()) return false;
        nav_toast(what[7] ? "That was ten minutes, so I ended the call. Your Mac took too long to answer that one."
                          : "Call didn't start. Try again.");
        return true;
    }
    if (!strcmp(what, "camplayer")) return watch_test_player();   // the screen pass: the Nest player, silent, marks nothing
    if (!strncmp(what, "musicpage ", 10) || !strncmp(what, "musicsheet ", 11)) {
        bsp_display_lock(-1); bool r = music_perf_show(what); bsp_display_unlock(); return r;
    }
    if (!strcmp(what, "state")) {   // is someone using it? (ms since the last touch), and what is up
        bsp_display_lock(-1);
        uint32_t idle = lv_display_get_inactive_time(NULL);
        uint32_t rows = s_chat_list ? lv_obj_get_child_count(s_chat_list) : 0;
        bsp_display_unlock();
        perf_note("{\"k\":\"state\",\"touch_idle_ms\":%u,\"incognito\":%s,\"chat_open\":%s,\"on_home\":%s,\"panel_open\":%s,"
                  "\"talk_busy\":%s,\"note_active\":%s,\"amb_active\":%s,\"chat_rows\":%u,\"uptime_s\":%u}",
                  (unsigned)idle, audio_incognito() ? "true" : "false", nav_chat_open() ? "true" : "false",
                  nav_on_home() ? "true" : "false", nav_panel_open() ? "true" : "false", talk_busy() ? "true" : "false",
                  audio_note_active() ? "true" : "false", audio_ambient_active() ? "true" : "false", (unsigned)rows,
                  (unsigned)(esp_timer_get_time() / 1000000));
        return true;
    }
    if (!strncmp(what, "arcbar ", 7)) { ui_arcbar_enable(what[7] != '0'); return true; }   // the screen pass: scroll fps with the curved bar off, then on
    if (!strncmp(what, "tiles ", 6)) {   // the Speakers sheet over home with made-up rooms: nothing behind it, no speaker is asked anything. 0: away
        static const st_room_t R[ST_ROOMS] = {
            { "Kitchen", "", ST_IN, false, 24, 45 }, { "Living Room", "", ST_IN, false, 45, 45 }, { "Upstairs Reading Room", "", ST_IN, false, 23, 45 }, { "Den", "", ST_IN, false, 0, 45 },
            { "Garage", "", ST_IN, false, 12, 45 }, { "Workshop", "", ST_IN, false, 36, 60 }, { "Patio", "", ST_QUIET, false, 0, 45 }, { "The Very Large Sunroom by the Garden", "", ST_QUIET, false, 0, 45 },
            { "Basement", "Playing the TV", ST_OTHER, true }, { "Guest Room", "Playing Morning Jazz", ST_OTHER, false } };
        static const uint32_t COL[3] = { 0xA0603C, 0x7C4A78, 0x2E5A78 };
        static const st_ask_t ASK = { tiles_join, tiles_take, tiles_vol };
        const int n = atoi(what + 6);
        if (n && (s_panel || !nav_on_home())) return false;
        bsp_display_lock(-1);
        if (n && !speaker_tiles_up()) {
            speaker_tiles_group(23, 60);
            speaker_tiles_open(lv_screen_active(), COL, R, n > ST_ROOMS ? ST_ROOMS : n, &ASK);
            sprites_hold(HOLD_COVER, true);   // (on the screen itself: over it, LVGL draws home under it every frame, which Music never does)
            lv_timer_create(tiles_watch, 100, NULL);
        }
        else if (!n && !s_panel) speaker_tiles_close(true);
        bsp_display_unlock();
        return true;
    }
    if (!strncmp(what, "tilecost ", 9)) {   // what a scroll of the made-up tiles costs by part: bits 1 no words, 2 no fills, 4 no colours behind, 8 home's own buttons away
        if (s_panel || !speaker_tiles_up()) return false;
        const int x = atoi(what + 9);
        bsp_display_lock(-1);
        speaker_tiles_cost(x);
        for (uint32_t i = 0; i < lv_obj_get_child_count(lv_layer_top()); i++) lv_obj_set_style_opa_layered(lv_obj_get_child(lv_layer_top(), i), x & 8 ? 0 : LV_OPA_COVER, 0);   // (a screenshot draws the layer whatever its own opacity)
        lv_obj_set_style_opa(lv_layer_top(), x & 8 ? 0 : LV_OPA_COVER, 0);   // (never HIDDEN: a screen has no parent, taking that flag off it crashes. Back as the sheet goes: tiles_watch)
        bsp_display_unlock();
        use_log("tiles: without %d", x);
        return true;
    }
    if (!strncmp(what, "chatexp ", 8)) {   // Messages scroll cost by part (20 Dec): bits 1 text, 2 bubble fills, 4 backdrop, 8 tails
        int x = atoi(what + 8);            // hidden / see-through while set; 0 puts all back. Test hooks only, nothing kept
        bsp_display_lock(-1);
        if (s_chat_bg) { if (x & 4) lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN); else if (ui_backdrop_ready(&s_chat_bd)) lv_obj_remove_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN); }
        for (uint32_t i = 0; s_chat_list && i < lv_obj_get_child_count(s_chat_list); i++) {
            lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
            if (kind_of(row) != KIND_YOU && kind_of(row) != KIND_PAL) continue;
            for (uint32_t j = 0; j < lv_obj_get_child_count(row); j++) {
                lv_obj_t *c = lv_obj_get_child(row, j);
                if (lv_obj_check_type(c, &lv_image_class)) {   // the tail (shown again by regroup: only where a run ends)
                    if (x & 8) lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
                    continue;
                }
                lv_obj_set_style_bg_opa(c, x & 2 ? LV_OPA_TRANSP : LV_OPA_COVER, 0);   // the bubble
                for (uint32_t k = 0; k < lv_obj_get_child_count(c); k++) {
                    lv_obj_t *l = lv_obj_get_child(c, k);
                    if (x & 1) lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
                }
            }
        }
        if (s_chat_list && !(x & 8)) regroup();
        lv_obj_invalidate(lv_screen_active());
        bsp_display_unlock();
        return true;
    }
    if (!strcmp(what, "chatplain 1") || !strcmp(what, "chatplain 0")) {   // the chat on plain black: the same picture every time (checksums)
        bsp_display_lock(-1);
        if (s_chat_bg && s_chat_sheet) {
            bool plain = what[10] == '1';
            if (plain || !ui_backdrop_ready(&s_chat_bd)) lv_obj_add_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(s_chat_bg, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_opa(s_chat_sheet, plain || !ui_backdrop_ready(&s_chat_bd) ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        bsp_display_unlock();
        return true;
    }
    if (!strncmp(what, "chatseed", 8)) { bsp_display_lock(-1); chat_seed(atoi(what + 8)); bsp_display_unlock(); return true; }
    if (!strncmp(what, "placetalk ", 10)) { bsp_display_lock(-1); const bool ok = place_talk(atoi(what + 10)); bsp_display_unlock(); return ok; }
    if (!strcmp(what, "weathercard")) {   // a made-up one, in Messages: its look on the glass itself
        bsp_display_lock(-1);
        const bool in = nav_chat_open();
        if (in) nav_chat_card_now("{\"city\":\"Example\",\"temp\":44,\"cond\":\"Rain\",\"kind\":\"rain\",\"hi\":47,\"lo\":39,\"daily\":[{\"d\":\"Today\",\"k\":\"rain\",\"lo\":39,\"hi\":47},{\"d\":\"Tue\",\"k\":\"sun\",\"lo\":41,\"hi\":52},{\"d\":\"Wed\",\"k\":\"cloud\",\"lo\":40,\"hi\":50}]}");
        bsp_display_unlock();
        return in;
    }
    if (!strcmp(what, "chatcard")) {   // the newest weather card's last rows in view
        bsp_display_lock(-1);
        for (int i = (int)lv_obj_get_child_count(s_chat_list) - 1; i >= 0; i--) {
            lv_obj_t *row = lv_obj_get_child(s_chat_list, i);
            lv_obj_t *card = kind_of(row) == KIND_CARD ? lv_obj_get_child(row, 0) : NULL;
            if (card && lv_obj_get_child_count(card)) {
                lv_obj_scroll_to_view_recursive(lv_obj_get_child(card, lv_obj_get_child_count(card) - 1), LV_ANIM_OFF);
                break;
            }
        }
        bsp_display_unlock();
        return true;
    }
    if (!strcmp(what, "chatfit") && s_chat_list) {   // the newest row's bottom near the screen's bottom (guide shots)
        bsp_display_lock(-1);
        uint32_t n = lv_obj_get_child_count(s_chat_list);
        if (n) {
            lv_area_t a;
            lv_obj_get_coords(lv_obj_get_child(s_chat_list, n - 1), &a);
            lv_obj_scroll_by(s_chat_list, 0, 400 - a.y2, LV_ANIM_OFF);
        }
        bsp_display_unlock();
        return true;
    }
    if (!strcmp(what, "chatdown")) { bsp_display_lock(-1); if (s_chat_list) lv_obj_scroll_by(s_chat_list, 0, -420, LV_ANIM_OFF); bsp_display_unlock(); return true; }
    // overnight work with the household asleep (11 Dec): Incognito on or off
    // from the Mac (saved; no chime, voice or beep while on)
    if (!strcmp(what, "quiet") || !strcmp(what, "loud")) {
        ESP_LOGI("nav", "incognito was %s", audio_incognito() ? "on" : "off");
        audio_set_incognito(!strcmp(what, "quiet"));
        return true;
    }
    if (!strncmp(what, "remindtest ", 11)) return remind_practice(atoi(what + 11));
    if (!strcmp(what, "alerts")) { nav_home(); watch_show_stack(); return true; }
    if (!strcmp(what, "now")) { nav_home(); bsp_display_lock(-1); watch_open_now(); bsp_display_unlock(); return true; }
    if (!strncmp(what, "nowseed ", 8)) { bsp_display_lock(-1); now_seed(atoi(what + 8)); bsp_display_unlock(); return true; }   // made-up cards; 0: the real ones
    if (!strncmp(what, "eventcard ", 10)) {   // made-up events for the calendar card ("eventcard 3 p0123456789": which, and a map the Mac has); in Messages: there at once
        bsp_display_lock(-1); now_seed_event(atoi(what + 10), strchr(what + 10, ' ') ? strchr(what + 10, ' ') + 1 : ""); bsp_display_unlock(); return true;
    }
    if (!strcmp(what, "alertdrag")) { nav_home(); watch_drag_test(); return true; }
    if (!strncmp(what, "mem", 3) && (!what[3] || what[3] == ' ')) {   // "mem <step>": what is free, and who has the rest
        const char *w = what[3] ? what + 4 : "asked";
        mem_note(w);
        mem_map(w);
        mem_census(w);
        return true;
    }
    if (!strcmp(what, "fbtrace on") || !strcmp(what, "fbtrace off")) {   // read-only: copies what's flushed
        bsp_display_lock(-1); bool r = fbtrace_set(what[9] == 'n'); bsp_display_unlock(); return r;
    }
    if (!strncmp(what, "fpsswipe ", 9)) { bsp_display_lock(-1); bool r = ui_fps_swipe(what + 9); bsp_display_unlock(); return r; }
    if (!strncmp(what, "chatscroll", 10)) { bsp_display_lock(-1); chat_scroll_test(atoi(what + 10)); bsp_display_unlock(); return true; }
    bool ok = true;
    bsp_display_lock(-1);
    if (!strcmp(what, "home")) {
        bsp_display_unlock();
        nav_home();
        watch_close_now("remote home");   // Alerts and Watching too: left up, all that came next was drawn behind it at half speed (28 Dec)
        return true;
    }
    // the picker's four sizes or two (screen pass, 27 Dec): from its next open; back to two at once. RAM only
    if (!strcmp(what, "palsizes 4") || !strcmp(what, "palsizes 2")) {
        bsp_display_unlock();
        s_pal_sizes_ask = what[9] - '0';
        if (s_pal_sizes_ask == 2) s_pal_sizes = 2;
        use_log("pass: picker %d sizes", s_pal_sizes_ask);
        return true;
    }
    // the picker over Wi-Fi, for the swipe test (11 Dec: swiping, not only
    // open/close); before the panel_close_now below, which would close the picker
    if (!strncmp(what, "pal", 3) && strcmp(what, "pals")) {
        ok = s_pals && s_panel == s_pals;   // (Faces made at its first open: no panel is not Faces, 28 Dec)
        if (ok && (!strcmp(what, "palnext") || !strcmp(what, "palprev"))) {
            s_pal_go = what[3] == 'n' ? 1 : -1;
            pal_glide_done(NULL);
            ui_meas_for("pals change", 400);   // no glide: the next pal at once (tear meter, 27 Dec)
        } else if (ok && (!strcmp(what, "palswipe 1") || !strcmp(what, "palswipe -1"))) {   // a real glide, no finger
            pal_live_stop();   // (27 Dec: the TE hold's measure; its line at the end, "pals glide: ... fps, TE ...")
            lv_anim_delete(s_pal_row, pal_slide_exec);
            s_pal_go = what[9] == '-' ? -1 : 1;
            s_pal_cmd = true;   // silent: no Click as it lands
            ui_meas_begin("pals glide");   // as a finger's (28 Dec): its fps and tear lines too, ended by pal_glide_done
            pal_glide(0);
        } else if (ok && !strcmp(what, "palpick")) pals_choose_cb(NULL);
        else ok = false;
        bsp_display_unlock();
        return ok;
    }
    if (!strcmp(what, "picker")) {   // as the hold opens it, from home only
        ok = !hold_not() && picker_open();
        bsp_display_unlock();
        return ok;
    }
    if (!strncmp(what, "picker ", 7)) {
        ok = s_pick && s_panel == s_pick && home_picker_cmd(what + 7);
        bsp_display_unlock();
        return ok;
    }
    // inside the open Gallery, so before the close below
    if (!strcmp(what, "gallery open") || !strcmp(what, "gallery close")) {   // the grow and the play (screen pass)
        ok = what[8] == 'o' ? gallery_test_open() : (gallery_test_close(), true);
        bsp_display_unlock();
        return ok;
    }
    if (!strncmp(what, "gallery ", 8) && s_gallery && s_panel == s_gallery && gallery_test_push(what + 8)) {   // push, push open, delete, undo, back
        bsp_display_unlock();
        return true;
    }
    if (!strcmp(what, "wifilook")) {   // a look for a better access point within 5 s, if the signal is weak: what it costs the screen
        sync_look_soon(LOOK_AFTER_MOVING);   // (as after a walk: every channel)
        bsp_display_unlock();
        return true;
    }
#if CONFIG_PUFFS_SONOS_DIRECT
    if (!strcmp(what, "searchtalk 0") || !strcmp(what, "searchtalk 1")) {   // music looked for while they still talk (sonos_find.h): off or on
        bsp_display_unlock();
        sonos_find_early_set(what[11] == '1');
        return true;
    }
#endif
    if (!strcmp(what, "sigprobe")) {        // the touch chip's own signal map, no finger (touch_sig.h): to /puffs/sig.log
        ok = tsig_look();
        bsp_display_unlock();
        return ok;
    }
    if (!strncmp(what, "barsay ", 7)) {     // the bar at the top of home with music's words, made up (0: gone); never over a real request
        static const char *const SAY[] = { NULL, "Starting\xE2\x80\xA6\nStarting", "Didn't start\nFailed", "Volume is 0\nMuted",
                                           "Playing in the Very Large Upstairs Sunroom by the Garden Door", "Playinginaroomwithoutanyspacesinitsname" };
        bsp_display_unlock();
        int i = atoi(what + 7);
        if (i < 0 || i >= (int)(sizeof(SAY) / sizeof(SAY[0])) || music_later_waiting()) return false;
        ui_status_music(SAY[i], i >= 4, NULL);
        return true;
    }
    if (!strncmp(what, "musicask ", 9)) {   // the thin music card in the open Messages, made up (-1: over, and the card goes)
        int st = atoi(what + 9);
        lv_obj_t *c = st < 0 ? music_ask_card_last() : NULL;
        ok = st < 0 || s_v[SHEET_CHAT] >= 0.99f;
        bsp_display_unlock();
        if (ok) music_ask_demo(st);
        bsp_display_lock(-1);
        if (c && c == music_ask_card_last()) { lv_obj_delete(lv_obj_get_parent(c)); regroup(); }   // (its row; row_delete takes a bubble's label)
        else if (ok) music_ask_card_look();
        bsp_display_unlock();
        return ok;
    }
    panel_close_now();
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_CHAT, 0);
    if (!strcmp(what, "apps")) settle(SHEET_TRAY, true);
    else if (!strcmp(what, "chat")) tile_open(TILE_CHAT);
    else if (!strcmp(what, "pals")) tile_open(TILE_PALS);

    else if (!strcmp(what, "settings")) tile_open(TILE_SETTINGS);
    else if (!strcmp(what, "guide")) tile_open(TILE_GUIDE);
    else if (!strcmp(what, "drawedit 1")) { if (!lv_obj_has_flag(s_apps, LV_OBJ_FLAG_HIDDEN)) drawer_edit_begin(); }   // the wiggle, for its fps (screen pass; moves nothing)
    else if (!strcmp(what, "drawedit 0")) drawer_edit_end();
    else if (!strcmp(what, "gallery")) tile_open(TILE_GALLERY);   // the Gallery (screen pass, captures)   // the Guide QR page (screen captures)
    else if (!strcmp(what, "force")) tile_open(TILE_FORCE);
    else if (!strcmp(what, "notes")) tile_open(TILE_NOTES);   // voice notes: the list (captures)
    else if (!strcmp(what, "settings:sound")) { tile_open(TILE_SETTINGS); m_show_sound(); }   // the longest page (perf runs)
    else if (!strcmp(what, "sound")) { tile_open(TILE_SETTINGS); m_show(MP_SOUND); lv_obj_scroll_to_y(s_set_scroll, 260, LV_ANIM_OFF); }
    else if (!strncmp(what, "haptics", 7) && (!what[7] || what[7] == ':')) {   // "haptics", "haptics:make", "haptics:feel:3"
        app_open(&s_hlab);   // its back goes to Settings, as when opened from there
        ok = hlab_show(what[7] ? what + 8 : "");
    }
    else if (!strcmp(what, "music")) { bsp_display_unlock(); nav_home(); bsp_display_lock(-1); music_open_panel(); }
    else if (!strcmp(what, "watching")) { bsp_display_unlock(); nav_home(); bsp_display_lock(-1); tile_open(TILE_WATCH); }
    else ok = false;
    bsp_display_unlock();
    return ok;
}
// Every remote command leaves the display lock as it found it (29 Dec: a made-up status text kept it, the screen
// hung for 20 s and Puffs restarted). One that forgets is put right here, and named in the log.
bool nav_show(const char *what)
{
    int held = lockwatch_mine();
    bool ok = show_do(what);
    int left = lockwatch_mine() - held;
    if (left > 0) use_log("show %.9s: kept the display lock, given back", what);   // (9: no name after "firstroom")
    while (left-- > 0) bsp_display_unlock();
    return ok;
}

#ifdef CONFIG_PUFFS_SPEAKER
#define NAV_SPEAKER 1
#else
#define NAV_SPEAKER 0
#endif
#define TYPE_CHARS_PER_TICK 3.2f   // no voice to keep pace with: ~32 characters a second (30% slower, 9 Dec)

void nav_chat_say(const char *sentence, int ms)
{
    bsp_display_lock(-1);
    if (s_said_by_card) { bsp_display_unlock(); return; }   // narrating the weather card: spoken, not typed
    if (s_turn == TURN_LISTENING) start_reply();
    // no reply_arrived() here: the chat pops once, from main (EV_TALK_SPEAKING),
    // so a chat you swiped away doesn't spring back for every sentence
    if (s_turn == TURN_REPLYING) {
        // with the voice, the previous sentence has finished playing by now;
        // without it, sentences arrive at network speed and queue up to type
        if (NAV_SPEAKER && !reply_held()) live_flush();
        size_t n = strlen(sentence);
        if (s_live_len && s_live_len + 1 + n >= sizeof(s_live_text)) {   // a long answer (a recipe) goes on in the next bubble
            live_flush();
            start_reply();
            if (sentence[0] == '\n') { sentence++; n--; }
        }
        // a piece starting a list line ("\n• item", "\n1. step") brings its own line break
        if (s_live_len && sentence[0] != '\n' && s_live_len + 1 < sizeof(s_live_text)) s_live_text[s_live_len++] = ' ';
        if (n > sizeof(s_live_text) - 1 - s_live_len) n = sizeof(s_live_text) - 1 - s_live_len;
        memcpy(s_live_text + s_live_len, sentence, n);
        s_live_len += n;
        s_live_text[s_live_len] = 0;
        int ticks = ms / 100;
        s_live_rate = NAV_SPEAKER ? (float)(s_live_len - s_live_shown) / (ticks > 1 ? ticks : 1) : TYPE_CHARS_PER_TICK;
        if (NAV_SPEAKER) s_live_carry = 0;
    }
    bsp_display_unlock();
}

// ---- a live call (live_chat.c): the words come in pieces that already have their spaces
static void live_row(void)             // a new turn's place in the chat; no empty bubble while nobody has spoken
{
    you_pace_flush();
    chat_touched();
    live_flush();
    nav_chat_mid_end();
    make_room();
    maybe_timestamp();
    reply_dots_end();   // (the last turn's bubble: its words, or gone if it had none)
    s_you = s_you_dots = NULL;
    s_said_by_card = false;   // a new turn
    s_weather_ask = false;
    s_chat_count++;
}
void nav_chat_live_open(void)
{
    bsp_display_lock(-1);
    if (s_v[SHEET_CHAT] < 1.0f && s_drag != DRAG_CHAT && !s_panel && !gp_spring_running(&s_v[SHEET_CHAT])) {
        chat_touched();
        scroll_newest();
        settle(SHEET_CHAT, true);
    }
    bsp_display_unlock();
}
void nav_chat_live_call(bool on)
{
    bsp_display_lock(-1);
    live_solid();
    s_live_call = on;
    if (on) s_wave_you = NULL;   // an earlier call's voice message stays as it is (its words never came)
    if (!on) { reply_dots_end(); s_turn = TURN_NONE; }   // the call is over: no dots, no turn left open
    if (on) { s_talk_card = NULL; s_card_held = false; scroll_newest(); }
    else { follow(); talk_card_back(); }   // back down over the mic as the waveform goes
    bool wait = s_tw_wait;
    bsp_display_unlock();
    if (on && !wait) nav_chat_live_open();   // from home: Messages waits for the first words (27 Dec)
}
void nav_chat_live_sent(void)
{
    bsp_display_lock(-1);
    live_solid();
    follow();
    bsp_display_unlock();
}
void nav_chat_live_break(void)
{
    bsp_display_lock(-1);
    live_solid();
    if (s_turn == TURN_REPLYING && s_live && !s_live_len) reply_dots_end();   // over with no words: no bubble (words
                                                                              // still typing finish; live_row flushes)
    s_turn = TURN_NONE;                // (live_row starts the next one, and counts it)
    s_said_by_card = false;
    s_weather_ask = false;
    bsp_display_unlock();
}
void nav_chat_live_wave(void)
{
    bsp_display_lock(-1);
    if (s_wave_you && lv_obj_is_valid(s_wave_you)) {   // the same turn again (a pause, or more voice): the same bubble
        bsp_display_unlock();
        return;
    }
    s_wave_you = NULL;
    if (s_turn == TURN_NONE || (s_turn == TURN_REPLYING && !s_live_dots && s_live_shown >= s_live_len)) {
        live_row();
        s_you = bubble("", true);
        lv_obj_add_flag(s_you, LV_OBJ_FLAG_HIDDEN);
        s_you_dots = voicechat_wave_bubble(lv_obj_get_parent(s_you));
        if (!s_you_dots) s_you_dots = typing_dots_c(lv_obj_get_parent(s_you), 0xFFFFFF, false);
        s_turn = TURN_LISTENING;
        s_wave_you = s_you;
        chat_touched();
        turn_newest();
        voicechat_wave_fold();   // out of the strip into it (Messages showing, and the memory there)
    }
    bsp_display_unlock();
}
void nav_chat_live_wave_lost(const char *line)   // its words can't come now (the line is down): one line in its place
{
    bsp_display_lock(-1);
    if (s_wave_you && lv_obj_is_valid(s_wave_you)) {
        lv_obj_t *bub = lv_obj_get_parent(s_wave_you);
        for (int32_t i = (int32_t)lv_obj_get_child_count(bub) - 1; i >= 0; i--)
            if (lv_obj_get_child(bub, i) != s_wave_you) lv_obj_delete(lv_obj_get_child(bub, i));   // the wave
        if (s_you == s_wave_you) s_you_dots = NULL;
        lv_label_set_text(s_wave_you, line);
        lv_obj_remove_flag(s_wave_you, LV_OBJ_FLAG_HIDDEN);
        live_look(s_wave_you, LV_OPA_60);
        s_wave_you = NULL;
    }
    bsp_display_unlock();
}
bool nav_chat_live_waiting(void)   // a voice message still waits for its words
{
    return s_wave_you != NULL;
}
bool nav_chat_live_turn_none(void) { return s_turn == TURN_NONE || s_turn == TURN_REPLYING; }   // your words would start a row
static unsigned s_old_fills;
unsigned nav_chat_live_old_fills(void) { unsigned n = s_old_fills; s_old_fills = 0; return n; }
void nav_chat_live_you(const char *all, bool faint)
{
    all += strspn(all, " \n");   // (as bubble)
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE && s_wave_you && lv_obj_is_valid(s_wave_you)) {   // a late transcript: its own row
        s_old_fills++;   // (never now: the bubble comes with its words)
        s_you = s_wave_you;
        s_you_dots = lv_obj_get_child(lv_obj_get_parent(s_you), -1) != s_you ? lv_obj_get_child(lv_obj_get_parent(s_you), -1) : NULL;
        s_turn = TURN_LISTENING;
    }
    if (s_turn == TURN_NONE) {
        tw_mine_in();   // (Messages opened some other way first)
        live_row();
        s_you = bubble("", true);
        s_turn = TURN_LISTENING;
        if (faint) { s_faint = s_you; live_look(s_you, LV_OPA_60); }
        turn_newest();
    }
    bool waved = s_you && s_you == s_wave_you;
    if (s_you && waved) you_set(all);
    else if (s_you) you_pace(all);   // a group of words at a time, one tick each (27 Dec)
    if (waved && faint && s_you) { s_faint = s_you; live_look(s_you, LV_OPA_60); }   // as any words while you speak
    chat_touched();
    follow();
    bsp_display_unlock();
}
void nav_chat_live_say(const char *more)
{
    bsp_display_lock(-1);
    if (more && *more) tw_puffs_shows("Puffs spoke");
    if (s_turn == TURN_NONE) live_row();   // Puffs spoke first
    if (s_said_by_card) { bsp_display_unlock(); return; }   // narrating the weather card: no bubble, no ticks
    if (s_turn != TURN_REPLYING || !s_live) start_reply();   // (a card came: the words go on under it)
    size_t n = strlen(more);
    if (s_live_len + n >= sizeof(s_live_text)) {   // a long answer goes on in the next bubble
        live_flush();
        start_reply();
    }
    if (n >= sizeof(s_live_text)) n = sizeof(s_live_text) - 1;
    memcpy(s_live_text + s_live_len, more, n);
    s_live_len += n;
    s_live_text[s_live_len] = 0;
    s_live_rate = (float)(s_live_len - s_live_shown) / 3;   // in over the next ~0.3 s, about as it is said
    bsp_display_unlock();
}
// An email draft made in a call (21 Dec): the
// whole text, To / Subject / body, as one Puffs bubble the way the talk path shows it, never a spoken paraphrase.
// One tick as it appears (the text library's own, so none at night), then Puffs' words go on under it.
void nav_chat_live_draft(const char *text)
{
    bsp_display_lock(-1);
    tw_puffs_shows("a draft");
    if (s_turn == TURN_NONE) live_row();
    s_turn = TURN_REPLYING;
    live_solid();
    reply_dots_end();   // what was said before it stays, as a message of its own (or the dots go)
    bubble(text, false);
    const bool one = strlen(text) < sizeof(s_card_line) && !strchr(text, '\n');   // (an email's draft is several lines: never kept)
    strcpy(s_card_line, one ? text : "");
    ui_micro_text_tick(true);
    s_last_msg_ms = esp_timer_get_time() / 1000;
    follow();
    bsp_display_unlock();
}
// A list for their screen in a call (show_text: 22 Dec, a recipe's ingredients and steps). The audio
// transcript can't carry one, so GPT shows it with the tool and says a short version: the list stands in for that
// turn's transcript bubble (what was said before it goes with the dots, and the words about it are spoken only, as
// with the weather card). One tick as it appears
void nav_chat_live_text(const char *md)
{
    bsp_display_lock(-1);
    tw_puffs_shows("a list");
    if (s_turn == TURN_NONE) live_row();
    live_solid();
    if (s_live) {
        row_delete(s_live);
        s_live = s_live_dots = NULL;
        s_live_len = s_live_shown = 0;
        s_live_text[0] = 0;
    }
    s_turn = TURN_REPLYING;
    s_said_by_card = true;
    pal_text(bubble("", false), md);
    ui_micro_text_tick(true);
    s_last_msg_ms = esp_timer_get_time() / 1000;
    follow();
    bsp_display_unlock();
}
void nav_chat_live_card(const char *json)
{
    bsp_display_lock(-1);
    tw_puffs_shows("a card");
    if (s_turn == TURN_NONE) live_row();
    if (s_turn != TURN_LISTENING) s_turn = TURN_REPLYING;   // (nav_chat_weather, once it has seen whose words it is under)
    live_solid();
    // the weather card is the whole answer: what was said before it ("Let me look") goes with the dots
    // (nav_chat_weather deletes s_live); another card (music, a place) keeps it as a message of its own
    if (s_live && s_live_len && card_with_words(json)) reply_dots_end();
    nav_chat_weather(json);
    bsp_display_unlock();
}
void nav_chat_live_done(void)          // it ended with no answer to keep: your words stay
{
    bsp_display_lock(-1);
    live_solid();
    if (s_turn != TURN_NONE) reply_dots_end();
    s_turn = TURN_NONE;
    s_said_by_card = false;
    s_weather_ask = false;
    notes_flush();
    follow();
    bsp_display_unlock();
}
void nav_chat_live_fail(const char *msg)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) { live_row(); start_reply(); }
    nav_chat_fail(NULL, msg);
    bsp_display_unlock();
}

// every word of the answer so far, now (the voice was interrupted)
void nav_chat_flush(void)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_REPLYING && s_live_len > s_live_shown) s_live_rate = (float)(s_live_len - s_live_shown);
    bsp_display_unlock();
}

// A talk's turn is over: into the history, and its rows stay as they are. nav_chat_end draws a turn it finds no row for, which put a second
// copy of the question and the answer under a card, the card then above it all (31 Dec)
void nav_chat_live_saved(const char *you, const char *claude)
{
    bsp_display_lock(-1);
    s_from_talk = true;
    chat_save(you, claude);
    s_from_talk = false;
    if (s_turn == TURN_REPLYING) {   // (your next words' row may be up already: it stays the turn)
        nav_chat_mid_end();
        s_turn = TURN_NONE;
        s_said_by_card = false;
        s_weather_ask = false;
    }
    notes_flush();
    follow();
    bsp_display_unlock();
}
void nav_chat_end(const char *you, const char *claude)
{
    bsp_display_lock(-1);
    bool have_answer = claude && *claude;
    nav_chat_mid_end();
    if (s_turn == TURN_REPLYING && !have_answer && s_live_len == 0 && s_live) {
        // let go, then cancelled or too short: take the typing dots back out
        row_delete(s_live);
        s_live = NULL;
        s_live_dots = NULL;
        s_turn = TURN_LISTENING;
    }
    if (s_turn == TURN_LISTENING && !have_answer) {
        // too short or cancelled: take your bubble back out
        row_delete(s_you);
        s_you = NULL;
        s_you_dots = NULL;
        s_chat_count--;
        uint32_t n = lv_obj_get_child_count(s_chat_list);
        if (s_chat_count == 0) {
            lv_obj_clean(s_chat_list);
            s_last_msg_ms = 0;
            chat_hint();
        } else if (n && kind_of(lv_obj_get_child(s_chat_list, n - 1)) == KIND_TIME) {
            lv_obj_delete(lv_obj_get_child(s_chat_list, n - 1));   // a timestamp with nothing under it
        }
        regroup();
        s_turn = TURN_NONE;
        bsp_display_unlock();
        return;
    }
    if (s_turn == TURN_NONE) {
        if (!have_answer) {
            bsp_display_unlock();
            return;
        }
        make_room();
        maybe_timestamp();
        you_typing();
        s_chat_count++;
        s_turn = TURN_LISTENING;
    }
    if (s_turn == TURN_LISTENING) {
        you_set(you && *you ? you : "(not heard)");
        start_reply();
    }
    if (have_answer) chat_save(you && *you ? you : "(not heard)", claude);
    if (s_live_len == 0 && have_answer && !s_said_by_card) {
        // nothing was streamed (an older bridge): type the whole answer out briskly
        snprintf(s_live_text, sizeof(s_live_text), "%s", claude);
        s_live_len = strlen(s_live_text);
        s_live_rate = NAV_SPEAKER ? 4.2f : TYPE_CHARS_PER_TICK;
        s_live_carry = 0;
    }
    if (have_answer) notes_flush();
    s_turn = TURN_NONE;
    s_said_by_card = false;
    s_weather_ask = false;
    follow();
    bsp_display_unlock();
}

// A failed ask (10 Dec): the typing dots give way, in place, to a short
// grey line saying what went wrong and what to do; your bubble keeps your
// words, or goes if nothing was heard (never the blue dots left behind). Not
// saved in the history: it's about that moment only.
void nav_chat_fail(const char *you, const char *msg)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE && !s_you_dots) {   // nothing of this ask on screen
        bsp_display_unlock();
        return;
    }
    if (s_you && (s_turn != TURN_NONE || s_you_dots)) {   // only this ask's bubble
        if (you && *you) you_set(you);
        else if (s_you_dots) {
            row_delete(s_you);
            s_you = NULL;
            s_you_dots = NULL;
        }
    }
    if (s_turn == TURN_LISTENING || !s_live) start_reply();
    if (s_live_dots) { lv_obj_delete(s_live_dots); s_live_dots = NULL; }
    snprintf(s_live_text, sizeof(s_live_text), "%s", msg && *msg ? msg : "That didn't work. Try again.");
    s_live_len = s_live_shown = strlen(s_live_text);
    lv_obj_remove_flag(s_live, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_live, s_live_text);
    lv_obj_set_style_text_color(s_live, lv_color_hex(0x8E8E93), 0);
    ui_micro_text_tick(true);   // an error's words click too (18 Dec: the Mac error didn't)
    ui_micro_shake(lv_obj_get_parent(lv_obj_get_parent(s_live)), false);   // the row shakes: nope (17 Dec, #3; main buzzes)
    s_live = NULL;   // done: the next answer starts a new bubble
    s_turn = TURN_NONE;
    follow();
    bsp_display_unlock();
}

// The weather card instead of the reply bubble: the typing dots (or the start
// of the reply) make way for it; the spoken line still plays but isn't typed.
void nav_chat_weather(const char *json)
{
    bsp_display_lock(-1);
    if (s_turn == TURN_NONE) {   // not during an ask (the Mac's test route): a card on its own
        make_room();
        maybe_timestamp();
    }
    if (s_live) {
        row_delete(s_live);
        s_live = NULL;
        s_live_dots = NULL;
    }
    if (s_turn != TURN_NONE && !card_with_words(json)) s_said_by_card = true;   // the rest of this turn's words: spoken only
    lv_obj_t *row = chat_row(KIND_CARD);
    lv_obj_t *card = chat_card_create(row, json);
    if (!card) lv_obj_delete(row);
    else {
        if (!s_card_preview) {   // an answer's card: kept with the answer in the history
            free(s_card_json);
            s_card_json = strdup(json);
            s_card_json_first = s_live_call && s_turn == TURN_LISTENING;
        } else s_card_line[0] = 0;   // (nor its line)
        if (s_live_call) { s_talk_card = row; s_talk_place = place_is_json(json); }
        s_card_first = s_turn == TURN_LISTENING;
        if (s_turn == TURN_LISTENING) s_turn = TURN_REPLYING;
        s_last_msg_ms = esp_timer_get_time() / 1000;
        regroup();
        if (s_live_call) turn_newest();
        else follow();
        chat_touched();
    }
    bsp_display_unlock();
}
void nav_chat_card_now(const char *json)
{
    bsp_display_lock(-1);
    bool was = s_card_preview;
    s_card_preview = true;   // not kept with the next answer in the history
    nav_chat_weather(json);
    s_card_preview = was;
    bsp_display_unlock();
}

// Notes for this answer (from the Mac, before its last words): put under the
// answer when it ends. A note is a small grey line ("Saved to memory"); a list
// is a Puffs bubble that isn't spoken ("what do you remember about me").
static char *s_note_text, *s_note_list;
static bool s_note_call;
void nav_chat_call_over(const char *text)
{
    bsp_display_lock(-1);
    s_note_call = true;
    nav_chat_note(text, false);
    bsp_display_unlock();
}
void nav_chat_note(const char *text, bool list)
{
    if (!text || !*text) return;
    bsp_display_lock(-1);
    char **slot = list ? &s_note_list : &s_note_text;
    free(*slot);
    *slot = strdup(text);
    bsp_display_unlock();
}
static void notes_flush(void)   // display lock held
{
    if (s_note_list) {
        bubble(s_note_list, false);
        free(s_note_list);
        s_note_list = NULL;
    }
    if (s_note_text) {
        lv_obj_t *row = chat_row(s_note_call ? KIND_CALL : KIND_LINE);
        uint32_t c = 0xFFFFFF;   // every note line white on the gradient, as "Call ended"
        lv_obj_t *l = label(row, CHAT_FONT_TIME, c, s_note_text);
        ui_backdrop_text_shadow(l);   // text straight on the gradient (13 Dec)
        lv_obj_set_width(l, LV_PCT(100));
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        free(s_note_text);
        s_note_text = NULL;
        s_note_call = false;
        regroup();                     // its gap (it had none till now)
    }
}

// A call Puffs started by itself, the Mac off (21 Dec): one small grey line says what it can't do
static lv_obj_t *nav_chat_live_line_locked(const char *text);
void nav_chat_live_line(const char *text)
{
    if (!text || !*text) return;
    bsp_display_lock(-1);
    tw_puffs_shows("a note");
    nav_chat_live_line_locked(text);
    bsp_display_unlock();
}
static lv_obj_t *nav_chat_live_line_locked(const char *text)
{
    chat_restore_once();   // the history first (no warm since 27 Dec): its first read cleans the list, which would take this line
    lv_obj_t *row = chat_row(KIND_LINE);
    lv_obj_t *l = label(row, CHAT_FONT_TIME, 0xFFFFFF, text);   // white, as "Call ended"
    ui_backdrop_text_shadow(l);
    lv_obj_set_width(l, LV_PCT(100));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    regroup();
    follow();
    return row;
}

// Stop, an answer still to come: your words all show at once. No line says so (30 Dec: a "Sending..." after every talk)
void nav_chat_stopped(void)
{
    bsp_display_lock(-1);
    you_pace_flush();
    bsp_display_unlock();
}

static void live_tick(void)
{
    if (s_live && !s_live_len && esp_timer_get_time() / 1000 - s_reply_ms > REPLY_DOTS_MAX_MS) {   // dots, no words: over
        ESP_LOGW("nav", "typing dots with no words for %d s: taken out", REPLY_DOTS_MAX_MS / 1000);
        reply_dots_end();
        if (s_turn == TURN_REPLYING) s_turn = TURN_NONE;
    }
    if (!s_live || s_live_shown >= s_live_len) return;
    if (reply_held()) return;   // a weather ask: its card may come first (then these words never show)
    s_live_carry += s_live_rate;
    size_t step = (size_t)s_live_carry;
    if (step == 0) return;
    s_live_carry -= step;
    size_t to = s_live_shown + step;
    while (to < s_live_len && s_live_text[to] != ' ') to++;   // whole words only
    s_live_shown = to < s_live_len ? to : s_live_len;
    live_show();
    chat_touched();   // the idle clock starts once the answer has typed out
}

// ----------------------------------------------------- voice over the chat
//
// In Messages the purple arc shows while it listens, as on home (9 Dec).
static bool s_handsfree;
void nav_chat_handsfree(bool armed) { s_handsfree = armed; voicechat_handsfree(armed); }   // (Voice chat beta: its mic pulses)

static bool s_card_preview;   // a card shown from the Mac's test route: the chat doesn't listen
void nav_chat_card_preview(const char *json)
{
    s_card_preview = true;
    nav_chat_weather(json);
    nav_chat_show();
}

bool nav_chat_ready_for_voice(void)
{
    if (s_card_preview && s_v[SHEET_CHAT] < 0.01f) s_card_preview = false;
    return !s_card_preview && s_v[SHEET_CHAT] >= 0.99f && !s_panel && s_drag == DRAG_NONE && s_turn == TURN_NONE &&
           !(s_live && s_live_shown < s_live_len) && !gp_spring_running(&s_v[SHEET_CHAT]);
}

// A minute with no listening, no talking and no touch: the chat slides up and away,
// back to the pal, silently (11 Dec; it stayed open forever since 10 Dec)
#define CHAT_IDLE_MS 60000
static bool s_chat_timed_out;
bool nav_chat_take_swiped_away(void) { bool t = s_chat_swiped; s_chat_swiped = false; return t; }
bool nav_chat_take_timed_out(void) { bool t = s_chat_timed_out; s_chat_timed_out = false; return t; }
static bool chat_idle_tick(bool close)   // true: its minute is over (close: and it goes)
{
    if (s_v[SHEET_CHAT] < 1.0f || s_drag == DRAG_CHAT || gp_spring_running(&s_v[SHEET_CHAT])) {
        if (s_v[SHEET_CHAT] <= 0) chat_touched();   // the clock starts when it opens
        return false;
    }
    if (talk_busy() || live_busy() || s_turn != TURN_NONE || s_handsfree || (s_live && s_live_shown < s_live_len)) {
        chat_touched();   // listening, replying or typing out: the minute starts after
        return false;
    }
    if (esp_timer_get_time() / 1000 - s_chat_touch_at <= CHAT_IDLE_MS) return false;
    if (close) {
        ESP_LOGI("nav", "chat idle %d s: closing by itself", CHAT_IDLE_MS / 1000);
        s_chat_timed_out = true;   // closed by itself: no end chime (main)
        settle(SHEET_CHAT, false);
    }
    return true;
}

// --------------------------------------------------------------- settings

// Settings, layout A (9 Dec): one scrolling iOS-style grouped list. Home (21 Dec):
// the character card with the battery bar, then Display, AI,
// Sound & voice, Haptics | General (Wi-Fi, Mac, Battery; ABOUT: Version, Card).
static lv_obj_t *s_set_card, *s_set_ver, *s_set_rec, *s_set_boost, *s_set_find, *s_find_sub, *s_set_push;
// Settings > Voices: a "Voice" row that opens the list of the Mac's voices
#define VOICE_ROWS 6
static lv_obj_t *s_voice_val, *s_voice_row[VOICE_ROWS], *s_voice_sep[VOICE_ROWS], *s_voice_name[VOICE_ROWS],
                *s_voice_check[VOICE_ROWS], *s_set_wake,
                *s_voice_busy[VOICE_ROWS];   // per row: three bouncing dots (loading) and a green wave (talking)
static int s_voice_busy_kind[VOICE_ROWS];      // what each row shows now: 0 nothing, 1 dots, 2 wave

// Voices loading (owner-approved mockup, 10 Dec): grey dots bounce while the Mac
// makes the hello; a small green wave moves while it says it
static void bob_cb(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }
static void bar_cb(void *o, int32_t v) { lv_obj_set_height(o, v); }
// a list row's busy sign (Voice and Chime share it, 11 Dec): 1 dots, 2 green wave
static void row_busy_set(lv_obj_t *b, lv_obj_t *name, int *cur, int kind)
{
    if (*cur == kind) return;
    *cur = kind;
    for (uint32_t k = 0; k < lv_obj_get_child_count(b); k++) lv_anim_delete(lv_obj_get_child(b, k), NULL);
    lv_obj_clean(b);
    if (!kind) { lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(b, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(name);
    lv_obj_align_to(b, name, LV_ALIGN_OUT_RIGHT_MID, 12, 0);
    int n = kind == 1 ? 3 : 5;
    for (int k = 0; k < n; k++) {
        lv_obj_t *d = lv_obj_create(b);
        lv_obj_remove_style_all(d);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, d);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_playback_duration(&a, kind == 1 ? 300 : 220);
        if (kind == 1) {   // dots: 7 px, grey, bouncing one after another
            lv_obj_set_size(d, 7, 7);
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(0x8E8E93), 0);
            lv_obj_set_pos(d, k * 12, 10);
            lv_anim_set_exec_cb(&a, bob_cb);
            lv_anim_set_values(&a, 0, -7);
            lv_anim_set_duration(&a, 300);
            lv_anim_set_delay(&a, k * 150);
            lv_anim_set_repeat_delay(&a, 300);
        } else {           // wave: 5 green bars, 3 px wide, rising and falling out of step
            lv_obj_set_width(d, 3);
            lv_obj_set_height(d, 6);
            lv_obj_set_style_radius(d, 2, 0);
            lv_obj_set_style_bg_color(d, lv_color_hex(0x34C759), 0);
            lv_obj_set_align(d, LV_ALIGN_LEFT_MID);
            lv_obj_set_x(d, k * 6);
            lv_anim_set_exec_cb(&a, bar_cb);
            lv_anim_set_values(&a, 5, 10 + (k * 7) % 12);
            lv_anim_set_duration(&a, 220 + k * 37);
            lv_anim_set_delay(&a, k * 60);
        }
        lv_anim_start(&a);
    }
}
static lv_obj_t *s_set_wifiname, *s_set_macval;   // the Recording dot is gone (17 Dec: nothing listens on its own)
static int s_voice_shown = -2;   // which check is showing
static int s_voice_phase_shown = -1;   // dots, wave or failure line last drawn
#define SET_W     466   // edge to edge (9 Dec: clipping at the round edge is fine)
#define SET_ROW_H 54
#define SET_CARD_BG 0x1C1C1E
#define SET_GRAY  0x8E8E93




static void set_switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (sw && sw == s_set_rec) audio_set_ambient_saved(on);
#if CONFIG_PUFFS_LIVE_VOICE
    else if (sw && sw == s_set_find) sonos_find_set(on);
    else if (sw && sw == s_set_push) press_force_set(on);
#endif
    else if (sw == s_set_boost) { audio_set_boost(on); if (on) audio_chime(true); }
}


static void voice_busy_set(int i, int kind) { row_busy_set(s_voice_busy[i], s_voice_name[i], &s_voice_busy_kind[i], kind); }

static void set_if_changed(lv_obj_t *l, const char *text);
// Settings' once-a-second refresh rewrote every value label even when nothing changed, and each
// rewrite redrew it: a frame mid-scroll every second (17 Dec: janky). Only changes now.
static void set_fmt_if_changed(lv_obj_t *l, const char *fmt, ...)
{
    char t[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t, sizeof(t), fmt, ap);
    va_end(ap);
    set_if_changed(l, t);
}
// Voice's list: the Mac's voices, or OpenAI's when that's on. Each keeps its own pick
static lv_obj_t *s_ai_check[2], *s_ai_val, *s_voice_head, *s_voice_say;
static unsigned s_voice_rev;
// Settings > AI: the check on the side in use; the home row's value says which
static void ai_checks_show(void)
{
    for (int i = 0; i < 2; i++)
        if (s_ai_check[i] && lv_obj_has_flag(s_ai_check[i], LV_OBJ_FLAG_HIDDEN) == ((i == 1) == voices_gpt())) {
            if ((i == 1) == voices_gpt()) lv_obj_remove_flag(s_ai_check[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(s_ai_check[i], LV_OBJ_FLAG_HIDDEN);
        }
    if (s_ai_val) set_if_changed(s_ai_val, voices_gpt() ? "OpenAI" : "Anthropic");
}
#if CONFIG_PUFFS_LIVE_VOICE
static int vlist_count(void) { return voices_gpt() ? live_voice_count() : voices_count(); }
static int vlist_cur(void) { return voices_gpt() ? live_voice_get() : voices_shown_current(); }
static const char *vlist_name(int i) { return voices_gpt() ? live_voice_name(i) : voices_name(i); }
#else
static int vlist_count(void) { return voices_count(); }
static int vlist_cur(void) { return voices_shown_current(); }
static const char *vlist_name(int i) { return voices_name(i); }
#endif
static int vlist_pending(void) { return voices_gpt() ? voices_hello_pending() : voices_pending(); }
static int vlist_phase(void) { return voices_gpt() ? voices_hello_phase() : voices_phase(); }
static void voices_show(void)
{
    if (!s_set_scroll) return;   // Settings not built
    int n = vlist_count(), cur = vlist_cur();
    const char *failed = voices_failed();
    s_voice_rev = voices_gpt_rev();
    ai_checks_show();
    if (s_voice_say) set_if_changed(s_voice_say, *voices_gpt_say() ? voices_gpt_say() : "Runs all of Puffs: talking, mail, watches and what cameras saw.");
    if (s_voice_head) set_if_changed(s_voice_head, voices_gpt() ? "OPENAI VOICES" : "MAC VOICES");
    set_if_changed(s_voice_val, *failed ? failed
                                   : n == 0 ? (mac_online() ? "Loading" : !sync_connected() ? "No Wi-Fi yet" : "Mac offline")
                                   : cur >= 0 ? vlist_name(cur) : "");
    for (int i = 0; i < VOICE_ROWS && s_voice_row[0]; i++) {
        bool vis = i < n;   // on its own page now: every voice the Mac has
        if (lv_obj_has_flag(s_voice_row[i], LV_OBJ_FLAG_HIDDEN) == vis) {
            if (vis) { lv_obj_remove_flag(s_voice_row[i], LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(s_voice_sep[i], LV_OBJ_FLAG_HIDDEN); }
            else { lv_obj_add_flag(s_voice_row[i], LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s_voice_sep[i], LV_OBJ_FLAG_HIDDEN); }
        }
        if (i < n) set_if_changed(s_voice_name[i], vlist_name(i));
        bool chk = i == cur;
        if (lv_obj_has_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN) == chk) {
            if (chk) lv_obj_remove_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN);
        }
        voice_busy_set(i, i == vlist_pending() ? vlist_phase() : 0);
    }
    s_voice_shown = cur;
    s_voice_phase_shown = vlist_phase() * 16 + vlist_pending() + (*failed ? 8 : 0);
}

static const char *wake_word_name(void)
{
    int c = wake_choice();
    return c == 0 ? "Off" : c == 1 ? "Hey Muse" : "Hey Puff";
}
// Settings > Sound & voice > Chime: a list like Voice (11 Dec): tap the
// row to open it, tap a chime to hear its start sound and pick it (green check)
#define CHIME_ROWS 7
static const int s_chime_order[CHIME_ROWS] = { 4, 5, 0, 3, 1, 6, 2 };   // Marimba, Glass bell, Kalimba, Bubble, Bubble (louder), Breath, Beep
static lv_obj_t *s_set_chime, *s_chime_row[CHIME_ROWS], *s_chime_check[CHIME_ROWS], *s_chime_name[CHIME_ROWS],
                *s_chime_busy[CHIME_ROWS];
static int s_chime_busy_kind[CHIME_ROWS];
static int64_t s_chime_playing_until;   // the picked row shows the green wave while its chime plays
static int64_t s_chime_wait_from;       // tapped, not playing yet: only the dots (11 Dec)
static int s_chime_wait_row = -1;
static void chimes_show(void)
{
    set_if_changed(s_set_chime, audio_chime_name(audio_chime_style()));
    for (int i = 0; i < CHIME_ROWS && s_chime_row[0]; i++) {
        if (s_chime_order[i] == audio_chime_style()) lv_obj_remove_flag(s_chime_check[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_chime_check[i], LV_OBJ_FLAG_HIDDEN);
    }
}
static void chime_row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0) {
        s_chime_wait_from = esp_timer_get_time() / 1000;
        s_chime_wait_row = i;
        s_chime_playing_until = 0;
        // until it plays: the chat's three bouncing dots alone, no check yet. Drawn
        // and on the glass BEFORE the slow save (11 Dec: a gap between
        // the tap and the dots, while the flash write ran first)
        for (int k = 0; k < CHIME_ROWS; k++) {
            row_busy_set(s_chime_busy[k], s_chime_name[k], &s_chime_busy_kind[k], k == i ? 1 : 0);
            lv_obj_add_flag(s_chime_check[k], LV_OBJ_FLAG_HIDDEN);
        }
        set_if_changed(s_set_chime, audio_chime_name(s_chime_order[i]));
        lv_refr_now(NULL);
        audio_set_chime_style(s_chime_order[i]);   // saved; its sounds are made, then the start chime plays
        return;
    }
    chimes_show();
}

static void hlab_open_from_settings(void);
static void haptics_row_cb(lv_event_t *e) { (void)e; hlab_open_from_settings(); }   // Haptics left the drawer for Settings

static void wake_row_cb(lv_event_t *e)
{
    (void)e;
    int c = wake_choice();
    // Hey Puffs -> Hey Muse -> Off -> Hey Puffs (skipping Hey Puffs without its model)
    int next = c == 2 ? 1 : c == 1 ? 0 : (wake_puffs_available() ? 2 : 1);
    wake_set_choice(next);
    lv_label_set_text(s_set_wake, wake_word_name());
}

#if CONFIG_PUFFS_LIVE_VOICE
static void voice_side_cb(lv_event_t *e)
{
    bool gpt = (intptr_t)lv_event_get_user_data(e);
    if (gpt == voices_gpt()) return;
    voices_ask_gpt(gpt);   // at once, the Mac off too; it is told when it answers
    voices_show();
}
#endif
static void voice_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0) {   // the "Voice" row opens its own page, like Chime (19 Dec: no dropdown)
#if CONFIG_PUFFS_MILESTONE >= 5
        if (!voices_count() && sync_connected()) voices_refresh();
#endif
        m_show_voice();
    }
#if CONFIG_PUFFS_LIVE_VOICE
    else if (voices_gpt()) { live_voice_set(i); voices_gpt_hello(i); }   // used from the next call; it says hello
#endif
    else {
        voices_pick(i);   // the check moves now; it says "Hey, I'm ..." in that voice when the Mac has it
    }
    voices_show();
}

// ------------------------------------------------- Settings, Muse style (9 Dec)
// Plain black pages, no cards: a spaced monospace title, rows of a warm line
// icon, a label (and a grey subline), and a grey value, chevron or greyscale
// toggle on the right. Settings is a short list of sections; a row opens its
// page, and a swipe right goes back. Clipping at the round edge is fine.
#define M_PAD    20   // edge to edge: the round screen clips the top and bottom rows
#define M_ROW_H  72
#define M_ICON   0xE9B48C
#define M_LABEL  0xECECEC
#define M_SUB    0x8A8A8A
#define M_VALUE  0x9A9A9A
#define M_CHEV   0x6A6A6A
// Settings > Battery (17 Dec, from the mock-up)
static lv_obj_t *s_bat_root, *s_bat_pct, *s_bat_fill, *s_bat_state, *s_bat_mv, *s_bat_stop, *s_bat_usb, *s_bat_ma, *s_bat_temp;
#define BAT_BAR_W 230
static int s_mp_cur;
static lv_obj_t *s_mpage[MP_COUNT];
// iOS-style grouped lists (17 Dec, from the mock-up): rows go into the open
// group, a rounded card; m_page and m_title close it. Plain fills only (no shadow, opacity or
// corner clipping), so scrolling draws no more than the old flat rows.
#define M_CARD_W 426
#define M_TILE   36
#define M_TILE_ROUND 40   // the home rows: round, drawer style (21 Dec)
// Settings home's cards are narrower (owner photo, 21 Dec: the Display row's round icon was cut off by the
// glass's left edge): 13 px in on each side, every icon, chevron and the battery's "100%" clear the round edge
// wherever their row is wholly between the grab bar and the close strip (tests/host/test_settings_home_layout.py)
#define M_HOME_W 400
static lv_obj_t *s_m_grp;
static bool s_m_round;   // rows made now get the round tile
static int s_m_w = M_CARD_W;   // the width of cards and rows made now
// pages not shown wait here, outside the scroll (17 Dec speed pass): a scroll moves every child of
// the scrolling list each frame, hidden ones too, so all six pages (~490 objects) moved on every frame
static lv_obj_t *s_set_park;
static lv_obj_t *m_group(lv_obj_t *pg, const char *header)
{
    if (header) {
        lv_obj_t *h = label(pg, &inter_semibold_16, SET_GRAY, header);
        lv_obj_set_width(h, s_m_w - 32);
        lv_obj_set_style_margin_top(h, 6, 0);
        lv_obj_set_style_margin_bottom(h, 6, 0);
    }
    lv_obj_t *g = lv_obj_create(pg);
    lv_obj_remove_style_all(g);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(g, s_m_w, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(g, lv_color_hex(SET_CARD_BG), 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g, 24, 0);
    lv_obj_set_style_margin_bottom(g, 16, 0);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_COLUMN);
    s_m_grp = g;
    return g;
}
// the icon's coloured tile (iOS Settings colours), white glyph
static uint32_t m_tile_color(const char *sym)
{
    if (!strcmp(sym, LV_SYMBOL_WIFI)) return 0x0A84FF;
    if (!strcmp(sym, LV_SYMBOL_IMAGE)) return 0x5E5CE6;
    if (!strcmp(sym, LV_SYMBOL_VOLUME_MAX)) return 0xFF375F;
    if (!strcmp(sym, LV_SYMBOL_EYE_OPEN) || !strcmp(sym, LV_SYMBOL_PLUS)) return 0xFF9F0A;
    if (!strcmp(sym, LV_SYMBOL_AUDIO)) return 0xFF453A;
    if (!strcmp(sym, LV_SYMBOL_BELL)) return 0xFF9500;
    if (!strcmp(sym, LV_SYMBOL_LIST) || !strcmp(sym, LV_SYMBOL_BATTERY_FULL)) return 0x30D158;
    if (!strcmp(sym, LV_SYMBOL_CHARGE)) return 0xFF9F0A;
    if (!strcmp(sym, LV_SYMBOL_WARNING)) return 0xFF453A;   // the thermometer's place
    if (!strcmp(sym, LV_SYMBOL_SHUFFLE)) return 0xBF5AF2;   // AI
    if (!strcmp(sym, LV_SYMBOL_BARS)) return 0x40C8E0;      // Haptics: teal, as its old drawer icon
    return 0x636366;   // General, Mac, Card, Version
}

static lv_obj_t *m_page(void)
{
    lv_obj_t *pg = lv_obj_create(s_set_scroll);
    lv_obj_remove_style_all(pg);
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(pg, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(pg, 466, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(pg, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_m_grp = NULL;
    return pg;
}

static void m_back_cb(lv_event_t *e);
static void m_title(lv_obj_t *pg, const char *text, bool back)
{
    s_m_grp = NULL;
    lv_obj_t *h = lv_obj_create(pg);
    lv_obj_remove_style_all(h);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(h, 466, 64);
    lv_obj_set_style_margin_bottom(h, 14, 0);
    lv_obj_set_style_margin_top(h, 12, 0);   // clear of the status strip (17 Dec)
    ui_sheet_title(h);
    if (back) {   // back one level: chevron and title, one big target (ui_press, shared)
        ui_back_button(h, &inter_bold_28, 0xF2F2F2, text, m_back_cb, NULL, NULL);
        return;
    }
    lv_obj_t *t = label(h, &inter_bold_28, 0xF2F2F2, text);   // Inter, like everything else
    lv_obj_center(t);
}

static lv_obj_t *m_row(lv_obj_t *pg, const char *sym, const char *name, const char *sub)
{
    if (!s_m_grp) m_group(pg, NULL);   // a row outside a group opens one
    lv_obj_t *g = s_m_grp;
    bool first = lv_obj_get_child_count(g) == 0;
    lv_obj_t *r = lv_obj_create(g);
    lv_obj_remove_style_all(r);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(r, s_m_w, M_ROW_H);
    if (!first) {   // the hairline between rows
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(0x38383A), 0);
    }
    if (sym) {
        lv_obj_t *t = lv_obj_create(r);
        lv_obj_remove_style_all(t);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(t, s_m_round ? M_TILE_ROUND : M_TILE, s_m_round ? M_TILE_ROUND : M_TILE);
        lv_obj_set_style_radius(t, s_m_round ? LV_RADIUS_CIRCLE : 9, 0);
        lv_obj_set_style_bg_color(t, lv_color_hex(m_tile_color(sym)), 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_align(t, LV_ALIGN_LEFT_MID, M_PAD - 4, 0);
        lv_obj_t *ic = label(t, &lv_font_montserrat_20, 0xFFFFFD, sym);
        lv_obj_center(ic);
    }
    int x = M_PAD + (sym ? 46 : 0);
    lv_obj_t *l = label(r, &inter_regular_28, M_LABEL, name);   // Settings rows: Regular 28 (11 Dec)
    lv_obj_align(l, sub ? LV_ALIGN_TOP_LEFT : LV_ALIGN_LEFT_MID, x, sub ? 8 : 0);
    if (sub) {
        lv_obj_t *sl = label(r, &inter_semibold_16, M_SUB, sub);
        lv_obj_align(sl, LV_ALIGN_BOTTOM_LEFT, x, -7);
    }
    return r;
}

static lv_obj_t *m_value(lv_obj_t *r, const char *text, bool chevron)
{
    if (chevron) {
        lv_obj_t *c = label(r, &lv_font_montserrat_22, M_CHEV, LV_SYMBOL_RIGHT);
        lv_obj_align(c, LV_ALIGN_RIGHT_MID, -M_PAD, 0);
    }
    if (!text) return NULL;
    lv_obj_t *v = label(r, &inter_regular_28, M_VALUE, text);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, -M_PAD - (chevron ? 30 : 0), 0);
    return v;
}

static lv_obj_t *m_switch(lv_obj_t *r, bool on)
{
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 56, 32);
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -M_PAD, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x39393D), 0);   // iOS: grey track off, green on, white knob
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x39393D), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x34C759), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xFFFFFD), LV_PART_KNOB);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xFFFFFD), LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);   // 22 px knob in the 28 px track
    lv_obj_set_style_anim_duration(sw, 120, 0);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, set_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    ui_micro_squish_switch(sw);   // the squishy knob and a Click (person, 17 Dec, #5)
    return sw;
}

// a slider on its own line under its row, indented
static void m_slider(lv_obj_t *pg, pill_t *pl)
{
    lv_obj_t *r = lv_obj_create(s_m_grp ? s_m_grp : pg);   // in its row's card, under the row
    lv_obj_remove_style_all(r);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(r, M_CARD_W, 52);
    pill_build(r, pl);
    lv_obj_align(pl->track, LV_ALIGN_TOP_LEFT, M_PAD + 46, 4);
    lv_obj_set_style_bg_color(pl->track, lv_color_hex(0x3A3A3C), 0);   // iOS: dark track, white fill (blue in light)
    lv_obj_set_style_bg_color(pl->fill, lv_color_hex(0xFEFEFE), 0);
    lv_obj_set_ext_click_area(pl->track, 20);   // a finger 20 px off the bar still drives it (11 Dec)
}

static int64_t s_set_ticked;   // 0: a page was just built, its values at once
static void settings_tick(void);
static void (*const M_BUILD[MP_COUNT])(void);
static bool m_have(int page)   // a page is built the first time it shows, and goes with Settings; false: it was built now
{
    if (s_mpage[page]) return true;
    int64_t t0 = esp_timer_get_time();
    M_BUILD[page]();
    use_log("settings: page %d built in %d ms", page, (int)((esp_timer_get_time() - t0) / 1000));
    return false;
}
static void m_show(int page)
{
    const bool had = m_have(page);
    s_mp_cur = page;
    for (int k = 0; k < MP_COUNT; k++)
        if (s_mpage[k]) {
            if (k == page) {
                if (lv_obj_get_parent(s_mpage[k]) != s_set_scroll) lv_obj_set_parent(s_mpage[k], s_set_scroll);
                lv_obj_remove_flag(s_mpage[k], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(s_mpage[k], LV_OBJ_FLAG_HIDDEN);
                if (s_set_park && lv_obj_get_parent(s_mpage[k]) != s_set_park) lv_obj_set_parent(s_mpage[k], s_set_park);
            }
        }
    lv_obj_scroll_to_y(s_set_scroll, 0, LV_ANIM_OFF);
    if (!had && page != MP_HOME) { s_set_ticked = 0; settings_tick(); }   // never empty values first
}
static int s_bat_from = MP_HOME;   // Battery opens from General and from home's bar: back goes to that one
static void m_open_cb(lv_event_t *e)
{
    int page = (int)(intptr_t)lv_event_get_user_data(e);
    if (page == MP_BATT) s_bat_from = s_mp_cur;
    if (page < 0) { go(s_home, LV_SCR_LOAD_ANIM_NONE); m_show(MP_HOME); watch_open_list(); return; }
    m_show(page);
}
static void m_show_sound(void) { m_show(MP_SOUND); }
static void m_show_voice(void) { m_show(MP_VOICE); }
// Chime and Voice sit in Sound & voice; Battery goes back to whichever page opened it; the rest to home
static int m_parent(void)
{
    if (s_mp_cur == MP_CHIME || s_mp_cur == MP_VOICE) return MP_SOUND;
    if (s_mp_cur == MP_BATT) return s_bat_from;
    return MP_HOME;
}
static void m_back_cb(lv_event_t *e) { (void)e; m_show(m_parent()); }
// Swipe back follows the finger (17 Dec; ui_page_follow_back, shared): the page
// it goes back to is drawn underneath, in the park (shown for the drag, laid out like the list).
static bool m_can_back(void) { return s_mp_cur != MP_HOME; }
// hw_volume.c: the buttons are volume on the Voice page too, so you set loudness while a sample plays (21 Dec)
bool nav_voice_page_on_top(void)
{
    return s_settings && s_panel == s_settings && s_mp_cur == MP_VOICE && s_v[SHEET_CHAT] <= 0 && s_v[SHEET_TRAY] <= 0;
}
static lv_obj_t *m_under(void)
{
    m_have(m_parent());
    lv_obj_t *pg = s_mpage[m_parent()];
    lv_obj_remove_flag(s_set_park, LV_OBJ_FLAG_HIDDEN);
    if (lv_obj_get_parent(pg) != s_set_park) lv_obj_set_parent(pg, s_set_park);
    lv_obj_remove_flag(pg, LV_OBJ_FLAG_HIDDEN);
    return s_set_park;
}
static void m_back_done(void) { lv_obj_add_flag(s_set_park, LV_OBJ_FLAG_HIDDEN); m_show(m_parent()); }
static void m_back_cancel(void)
{
    lv_obj_add_flag(s_mpage[m_parent()], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_set_park, LV_OBJ_FLAG_HIDDEN);
}
static const ui_back_t s_m_back = { m_can_back, m_under, m_back_done, m_back_cancel };
static void m_gesture_cb(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) m_show(m_parent());   // back
}
static lv_obj_t *m_link(lv_obj_t *pg, const char *sym, const char *name, int page)
{
    lv_obj_t *r = m_row(pg, sym, name, NULL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, m_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)page);
    ui_press_click(r);   // Settings rows Click too (16 Dec); they're too wide for the touch-wide hook
    m_value(r, NULL, true);
    return r;
}

// Settings' character card (21 Dec): two tap zones in one card. Top: the pal's round picture
// (pal_row_bake), its name, "Change character" and a chevron; it opens the picker. Bottom: a battery bar that
// opens the Battery page. The bar shows what battery_page_show already has: no reads of its own.
#define PAL_CARD_TOP 100   // 84 px picture, 8 px above and below: the Display row rests above the close strip
#define PAL_CARD_BAT 52
#define BB_W         160   // the bar: clear of a charging bolt at 100% (on the 400 px card)
#define BB_H         14
#define BB_GREEN     0x30D158
#define BB_RED       0xFF453A
#define BB_RED_TEXT  0xFF6961
static lv_obj_t *s_bb_fill, *s_bb_val, *s_bb_bolt;
static int s_bb_pct = -2, s_bb_chg = -1;   // what the bar shows now
static void pal_card_cb(lv_event_t *e) { (void)e; tile_open(TILE_PALS); }
static void pal_card_build(lv_obj_t *pg)
{
    lv_obj_t *g = m_group(pg, NULL);
    lv_obj_set_style_radius(g, 34, 0);
    lv_obj_t *top = lv_obj_create(g);
    lv_obj_remove_style_all(top);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(top, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(top, s_m_w, PAL_CARD_TOP);
    lv_obj_add_event_cb(top, pal_card_cb, LV_EVENT_CLICKED, NULL);
    ui_press_click(top);
    const int pic_x = 14, pic_y = (PAL_CARD_TOP - PAL_ROW_PIC) / 2;
    s_pal_row_face = box(top, PAL_ROW_PIC, PAL_ROW_PIC, LV_RADIUS_CIRCLE, 0x3A3A3C);   // no picture: the initial
    lv_obj_set_pos(s_pal_row_face, pic_x, pic_y);
    s_pal_row_initial = label(s_pal_row_face, &inter_semibold_27, 0xF2F2F2, "");
    lv_obj_center(s_pal_row_initial);
    s_pal_row_img = lv_image_create(top);
    lv_obj_set_size(s_pal_row_img, PAL_ROW_PIC, PAL_ROW_PIC);
    lv_obj_set_pos(s_pal_row_img, pic_x, pic_y);
    lv_obj_remove_flag(s_pal_row_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_pal_row_img, LV_OBJ_FLAG_HIDDEN);
    const int tx = pic_x + PAL_ROW_PIC + 16;
    s_pal_row_name = label(top, &inter_semibold_27, M_LABEL, "");
    lv_obj_set_pos(s_pal_row_name, tx, pic_y + 8);
    lv_obj_t *sub = label(top, &inter_regular_22, M_SUB, "Change character");
    lv_obj_set_pos(sub, tx, pic_y + 48);
    lv_obj_t *ch = label(top, &lv_font_montserrat_22, M_CHEV, LV_SYMBOL_RIGHT);
    lv_obj_align(ch, LV_ALIGN_RIGHT_MID, -M_PAD - 4, 0);
    // the battery bar: "Battery", the bar, the percent
    lv_obj_t *bot = lv_obj_create(g);
    lv_obj_remove_style_all(bot);
    lv_obj_remove_flag(bot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(bot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_size(bot, s_m_w, PAL_CARD_BAT);
    lv_obj_set_style_border_side(bot, LV_BORDER_SIDE_TOP, 0);   // the hairline between the zones
    lv_obj_set_style_border_width(bot, 1, 0);
    lv_obj_set_style_border_color(bot, lv_color_hex(0x38383A), 0);
    lv_obj_add_event_cb(bot, m_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)MP_BATT);
    ui_press_click(bot);
    lv_obj_t *bl = label(bot, &inter_semibold_20, 0xC7C7CC, "Battery");
    lv_obj_align(bl, LV_ALIGN_LEFT_MID, M_PAD + 4, 0);
    lv_obj_t *track = box(bot, BB_W, BB_H, BB_H / 2, 0x3A3A3C);
    lv_obj_align(track, LV_ALIGN_LEFT_MID, 112, 0);
    s_bb_fill = box(track, 0, BB_H, BB_H / 2, BB_GREEN);
    lv_obj_align(s_bb_fill, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_add_flag(s_bb_fill, LV_OBJ_FLAG_HIDDEN);
    s_bb_val = label(bot, &inter_semibold_22, 0xFFFFFF, "--");
    lv_obj_align(s_bb_val, LV_ALIGN_RIGHT_MID, -M_PAD - 8, 0);
    s_bb_bolt = label(bot, &lv_font_montserrat_20, BB_GREEN, LV_SYMBOL_CHARGE);
    lv_obj_add_flag(s_bb_bolt, LV_OBJ_FLAG_HIDDEN);
    s_m_grp = NULL;   // the next rows start a card of their own
}
// Only a change of the percent or of charging touches the bar's objects (21 Dec)
static void bat_bar_draw(int pct, int chg);
static void bat_bar_show(const power_detail_t *d)
{
    if (!s_bb_val) return;
    const power_status_t *p = &d->st;
    int pct = d->fresh && p->battery && p->percent >= 0 ? (p->percent > 100 ? 100 : p->percent) : -1;
    int chg = pct >= 0 && p->charging;
    if (pct == s_bb_pct && chg == s_bb_chg) return;
    s_bb_pct = pct;
    s_bb_chg = chg;
    bat_bar_draw(pct, chg);
}
static void bat_bar_draw(int pct, int chg)
{
    if (pct < 0) {   // no battery or no reading yet
        lv_obj_add_flag(s_bb_fill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_bb_bolt, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_color(s_bb_val, lv_color_hex(0xFFFFFF), 0);
        set_if_changed(s_bb_val, "--");
        return;
    }
    bool low = ui_status_batt(pct, chg).low;   // the status strip's own rule and threshold
    int w = BB_W * pct / 100;
    lv_obj_set_width(s_bb_fill, w < BB_H && pct > 0 ? BB_H : w);   // a sliver stays round
    if (pct > 0) lv_obj_remove_flag(s_bb_fill, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(s_bb_fill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(s_bb_fill, lv_color_hex(low ? BB_RED : BB_GREEN), 0);
    lv_obj_set_style_text_color(s_bb_val, lv_color_hex(low ? BB_RED_TEXT : 0xFFFFFF), 0);
    set_fmt_if_changed(s_bb_val, "%d%%", pct);
    if (chg) {
        lv_obj_remove_flag(s_bb_bolt, LV_OBJ_FLAG_HIDDEN);
        lv_obj_update_layout(s_bb_val);
        lv_obj_align_to(s_bb_bolt, s_bb_val, LV_ALIGN_OUT_LEFT_MID, -6, 0);
    } else lv_obj_add_flag(s_bb_bolt, LV_OBJ_FLAG_HIDDEN);
}

// No Settings warm (27 Dec: only the last 1-2 apps kept; everything else loads on open). It drew the whole
// panel off screen 30 s after boot into a throwaway 212-424 KB PSRAM picture; now the first open draws it, logged as
// "open settings: ... cold". The pal's row picture, which the warm also baked if the pal wasn't up at boot, is baked
// once Settings has slid in (tile_open).

// No Messages warm either (27 Dec, same rule): it read the history from the SD card, made every row and drew the newest
// screenful off screen 35 s after boot (~0.7 s, "messages warm"). The first open does it now (chat_restore_once in
// apply_sheet; a message arriving first does it in make_room), logged as "open messages: ... cold".

static volatile int s_card_n = -1;   // the card's recordings for the Mac (nav_card_count_poll)

// The saved brightness, at boot (main.c sets the panel from nav_brightness before Settings is ever built)
static void bright_load(void)
{
    nvs_handle_t n;
    uint8_t v = 100;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "bright", &v); nvs_close(n); }
    s_bright_pill.pct = v < BRIGHT_MIN ? BRIGHT_MIN : v > 100 ? 100 : v;
}
// As the screen comes on, before its panel does: the level learned for this part of the day (bright_learn.h)
void nav_bright_wake(void)
{
    const int pct = bright_learn_wake(s_bright_pct);
    if (pct != s_bright_pct) bright_same(pct);
}
void nav_bright_rest(bool used) { bright_learn_rest(s_bright_pct, used); }
// Settings is built at its open with its first page, every other page as it first shows (~300 objects in all, 180 ms at once),
// and all of it goes once it has closed.
static void settings_up(void)   // every open: the top list; the pal's row picture once it has slid in (a no-op once baked)
{
    m_show(MP_HOME);
    lv_timer_set_repeat_count(lv_timer_create(pal_row_bake_cb, PAL_ROW_BAKE_MS, NULL), 1);
}
static void settings_build(lv_obj_t *panel)
{
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    s_set_scroll = lv_obj_create(panel);
    lv_obj_remove_style_all(s_set_scroll);
    lv_obj_set_size(s_set_scroll, 466, 466);   // to the bottom edge (17 Dec); the close strip sits over its bottom
    lv_obj_set_pos(s_set_scroll, 0, 0);
    lv_obj_set_flex_flow(s_set_scroll, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_set_scroll, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_set_scroll, UI_SHEET_TOP, 0);   // below the grab bar
    lv_obj_set_style_pad_bottom(s_set_scroll, 70, 0);
    lv_obj_add_flag(s_set_scroll, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC);
    ui_meas_scroll(s_set_scroll, "settings scroll");   // tear meter (27 Dec)
    ui_page_follow_back(s_set_scroll, &s_m_back);   // stretches with the finger, even a short page; swipe back follows it (ui_drag)
    lv_obj_remove_flag(s_set_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(s_set_scroll, LV_DIR_VER);
    ui_arcbar_attach(s_set_scroll);
    lv_obj_add_event_cb(s_set_scroll, set_scroll_cb, LV_EVENT_ALL, NULL);
    lv_obj_add_event_cb(s_set_scroll, m_gesture_cb, LV_EVENT_GESTURE, NULL);
    s_set_park = lv_obj_create(panel);   // hidden: the pages not shown
    lv_obj_remove_style_all(s_set_park);
    lv_obj_add_flag(s_set_park, LV_OBJ_FLAG_HIDDEN);
    // shown only under a swipe back, with the page it goes back to laid out as in the list
    lv_obj_set_size(s_set_park, 466, 466);
    lv_obj_set_flex_flow(s_set_park, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_set_park, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(s_set_park, UI_SHEET_TOP, 0);
    lv_obj_remove_flag(s_set_park, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_background(s_set_park);   // behind the list
    mem_mark("settings built");
    // no bar at the bottom: a pull down closes it
}
static void m_home(void)
{
    // SETTINGS (21 Dec): the character card, then Display, AI, Sound & voice, Haptics | General
    lv_obj_t *r, *pg = s_mpage[MP_HOME] = m_page();
    m_title(pg, "Settings", false);
    s_m_w = M_HOME_W;   // home's cards: in from the round edge
    pal_card_build(pg);
    pal_row_again();
    if (s_bb_pct >= -1) bat_bar_draw(s_bb_pct, s_bb_chg);   // the last reading, till the next
    s_m_round = true;   // the home rows' icons: round 40 px tiles, drawer style
    m_group(pg, NULL);
    m_link(pg, LV_SYMBOL_IMAGE, "Display", MP_LOOK);
    r = m_link(pg, LV_SYMBOL_SHUFFLE, "AI", MP_AI);   // above Sound & voice: the voices depend on it
    s_ai_val = m_value(r, voices_gpt() ? "OpenAI" : "Anthropic", false);
    lv_obj_align(s_ai_val, LV_ALIGN_RIGHT_MID, -M_PAD - 30, 0);   // left of the chevron
    m_link(pg, LV_SYMBOL_VOLUME_MAX, "Sound & voice", MP_SOUND);
    r = m_row(pg, LV_SYMBOL_BARS, "Haptics", NULL);   // its own app, opened from here
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, haptics_row_cb, LV_EVENT_CLICKED, NULL);
    ui_press_click(r);
    m_value(r, NULL, true);
    m_group(pg, NULL);
    m_link(pg, LV_SYMBOL_SETTINGS, "General", MP_GENERAL);
    s_m_round = false;
    s_m_w = M_CARD_W;
}
static void m_general(void)
{
    // GENERAL (was Connectivity and Device): Wi-Fi, Mac, Battery; ABOUT: Version, Card
    lv_obj_t *r, *pg = s_mpage[MP_GENERAL] = m_page();
    m_title(pg, "General", true);
    r = m_row(pg, LV_SYMBOL_WIFI, "Wi-Fi", NULL);
    s_set_wifiname = m_value(r, "", false);
    r = m_row(pg, LV_SYMBOL_DRIVE, "Mac", "Asks, drafts, sync");
    s_set_macval = m_value(r, "", false);
    r = m_link(pg, LV_SYMBOL_BATTERY_FULL, "Battery", MP_BATT);
    s_bat_root = m_value(r, "", false);
    lv_obj_align(s_bat_root, LV_ALIGN_RIGHT_MID, -M_PAD - 30, 0);   // left of the chevron
#ifdef CONFIG_PUFFS_ALWAYS_ON   // gone with always-on listening (17 Dec)
    m_group(pg, "RECORDING");
    r = m_row(pg, LV_SYMBOL_AUDIO, "Always on", "Record everything to the vault");
    s_set_rec = m_switch(r, CONFIG_PUFFS_MILESTONE >= 3 && audio_ambient_enabled());
#endif
    m_group(pg, "ABOUT");
    {
        char ver[24];
        snprintf(ver, sizeof(ver), "%.16s", esp_app_get_description()->version);
        s_set_ver = m_value(m_row(pg, LV_SYMBOL_FILE, "Version", NULL), ver, false);
    }
    s_set_card = m_value(m_row(pg, LV_SYMBOL_SD_CARD, "Card", NULL), "", false);
}
static void m_look(void)
{
    // DISPLAY (was Appearance): the same controls and NVS keys
    lv_obj_t *r, *pg = s_mpage[MP_LOOK] = m_page();
    m_title(pg, "Display", true);
    r = m_row(pg, LV_SYMBOL_IMAGE, "Brightness", NULL);
    {
        char bt[8];   // (its value read at boot: bright_load)
        snprintf(bt, sizeof(bt), "%d%%", s_bright_pill.pct);
        s_bright_val = m_value(r, bt, false);
        s_bright_pill.apply = bright_apply;
        m_slider(pg, &s_bright_pill);
    }
    m_group(pg, "HOME SCREEN");
    r = m_row(pg, LV_SYMBOL_IMAGE, "Push to switch", "Off: hold half a second");   // press_force.c
    s_set_push = m_switch(r, press_force_on());
    // (the Classic | UI v2 choice is gone: UI v2 always, 21 Dec)
}
static void m_ai(void)
{
    // AI: the one main switch, moved here from Voice (21 Dec). Puffs holds it (voices_ask_gpt)
    lv_obj_t *r, *pg = s_mpage[MP_AI] = m_page();
    m_title(pg, "AI", true);
    for (int i = 0; i < 2; i++) {
        r = m_row(pg, NULL, i ? "OpenAI" : "Mac + Anthropic", i ? "Live voice, like a phone call" : "Voices run on your Mac");
        lv_obj_align(lv_obj_get_child(r, 0), LV_ALIGN_TOP_LEFT, M_PAD + 46, 8);
        lv_obj_align(lv_obj_get_child(r, 1), LV_ALIGN_BOTTOM_LEFT, M_PAD + 46, -7);
        s_ai_check[i] = label(r, &lv_font_montserrat_22, 0x34C759, LV_SYMBOL_OK);   // the check on the left, as Voice's
        lv_obj_align(s_ai_check[i], LV_ALIGN_LEFT_MID, M_PAD + 6, 0);
#if CONFIG_PUFFS_LIVE_VOICE
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, voice_side_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        ui_press_click(r);
#endif
    }
    s_voice_say = label(pg, &inter_semibold_16, M_SUB, "");
    lv_obj_set_width(s_voice_say, M_CARD_W - 60);
    lv_obj_set_style_text_align(s_voice_say, LV_TEXT_ALIGN_CENTER, 0);
    ai_checks_show();
#if CONFIG_PUFFS_LIVE_VOICE
    m_group(pg, "SONOS");
    r = m_row(pg, LV_SYMBOL_AUDIO, "Find any music", sonos_find_line());   // on unless switched off
    s_set_find = m_switch(r, sonos_find_on());
    s_find_sub = lv_obj_get_child(r, 2);
#endif
}
static void m_sound(void)
{
    // SOUND & VOICE: Volume, Boost | Voice, Chime, Wake word
    lv_obj_t *r, *pg = s_mpage[MP_SOUND] = m_page();
    m_title(pg, "Sound & voice", true);
#if NAV_SPEAKER
    {
        lv_obj_t *vr = m_row(pg, LV_SYMBOL_VOLUME_MAX, "Volume", NULL);
        char vt[8];
        snprintf(vt, sizeof(vt), "%d%%", audio_volume());
        s_vol_val = m_value(vr, vt, false);
    }
    s_vol_pill.pct = audio_volume();
    s_vol_pill.apply = vol_apply;
    m_slider(pg, &s_vol_pill);
    // no read-aloud switch: answers are always spoken, and Silent is the one mute
    // (15 Dec: it was off, so no voice was heard while testing)
    r = m_row(pg, LV_SYMBOL_PLUS, "Boost", "Louder than max");
    s_set_boost = m_switch(r, audio_boost());
#endif
    m_group(pg, NULL);
    r = m_row(pg, LV_SYMBOL_AUDIO, "Voice", NULL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, voice_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    ui_press_click(r);
    s_voice_val = m_value(r, "", true);
    // no Replies-in-chat switch: replies always open in chat (19 Dec)
#if NAV_SPEAKER
    r = m_row(pg, LV_SYMBOL_BELL, "Chime", NULL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, m_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)MP_CHIME);   // its own page (11 Dec)
    ui_press_click(r);
    s_set_chime = m_value(r, audio_chime_name(audio_chime_style()), true);
#endif
#if CONFIG_PUFFS_WAKE_WORD
    // tap to step through Hey Puffs, Hey Muse and Off (Hey Puffs only once its model is on the card)
    r = m_row(pg, LV_SYMBOL_BELL, "Wake word", "Always, down to 10% battery");
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, wake_row_cb, LV_EVENT_CLICKED, NULL);
    ui_press_click(r);
    s_set_wake = m_value(r, wake_word_name(), true);
#endif
}
static void m_chime(void)
{
#if NAV_SPEAKER
    lv_obj_t *r;
    lv_obj_t *cp = s_mpage[MP_CHIME] = m_page();
    m_title(cp, "Chime", true);
    for (int i = 0; i < CHIME_ROWS; i++) {   // the same rows as the voices: name, green check on the left
        r = m_row(cp, NULL, audio_chime_name(s_chime_order[i]), NULL);
        s_chime_row[i] = r;
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, chime_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *nm = s_chime_name[i] = lv_obj_get_child(r, 0);
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, M_PAD + 46, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(M_VALUE), 0);
        s_chime_check[i] = label(r, &lv_font_montserrat_22, 0x34C759, LV_SYMBOL_OK);
        lv_obj_align(s_chime_check[i], LV_ALIGN_LEFT_MID, M_PAD + 6, 0);
        s_chime_busy[i] = lv_obj_create(r);   // the same busy sign as a voice row
        lv_obj_remove_style_all(s_chime_busy[i]);
        lv_obj_remove_flag(s_chime_busy[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_chime_busy[i], 40, 24);
        lv_obj_add_flag(s_chime_busy[i], LV_OBJ_FLAG_HIDDEN);
    }
    chimes_show();
#endif
}
static void m_voice(void)
{
    lv_obj_t *r;
    // (the list is fetched once Settings is open and Wi-Fi is up: at build time
    // the network isn't started yet, and asking then crashed at boot, 9 Dec)
    // Settings > Sound & voice > Voice: its own page, the same rows as Chime (19 Dec); only the
    // chosen AI's voices (the switch is on the AI page)
    lv_obj_t *vp = s_mpage[MP_VOICE] = m_page();
    m_title(vp, "Voice", true);
#if CONFIG_PUFFS_LIVE_VOICE
    lv_obj_t *vg = m_group(vp, "MAC VOICES");
    s_voice_head = lv_obj_get_child(vp, lv_obj_get_index(vg) - 1);
#endif
    for (int i = 0; i < VOICE_ROWS; i++) {
        r = m_row(vp, NULL, "", NULL);
        s_voice_sep[i] = r;   // (no separators in this style: the row stands in)
        s_voice_row[i] = r;
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, voice_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_voice_name[i] = lv_obj_get_child(r, 0);
        lv_obj_align(s_voice_name[i], LV_ALIGN_LEFT_MID, M_PAD + 46, 0);
        lv_obj_set_style_text_color(s_voice_name[i], lv_color_hex(M_VALUE), 0);
        // the check sits left, where the icons are: on the right it fell
        // outside the round screen on the lower rows (9 Dec)
        s_voice_check[i] = label(r, &lv_font_montserrat_22, 0x34C759, LV_SYMBOL_OK);
        lv_obj_align(s_voice_check[i], LV_ALIGN_LEFT_MID, M_PAD + 6, 0);
        s_voice_busy[i] = lv_obj_create(r);
        lv_obj_remove_style_all(s_voice_busy[i]);
        lv_obj_remove_flag(s_voice_busy[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_voice_busy[i], 40, 24);
        lv_obj_add_flag(s_voice_busy[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_voice_check[i], LV_OBJ_FLAG_HIDDEN);
    }
    voices_show();
}
static void m_batt(void)
{
    // BATTERY: the charge large, then the readings (the background task makes them, settings_tick shows them)
    lv_obj_t *pg = s_mpage[MP_BATT] = m_page();
    m_title(pg, "Battery", true);
    {
        lv_obj_t *g = m_group(pg, NULL);
        lv_obj_t *h = lv_obj_create(g);
        lv_obj_remove_style_all(h);
        lv_obj_remove_flag(h, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(h, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_set_size(h, M_CARD_W, 92);
        s_bat_pct = label(h, &montserrat_48_cut, 0xF2F2F2, "--");
        lv_obj_align(s_bat_pct, LV_ALIGN_LEFT_MID, M_PAD, 0);
        lv_obj_t *track = box(h, BAT_BAR_W, 16, 8, 0x3A3A3C);
        lv_obj_align(track, LV_ALIGN_TOP_RIGHT, -M_PAD, 24);
        s_bat_fill = box(track, 0, 16, 8, 0x30D158);
        lv_obj_align(s_bat_fill, LV_ALIGN_LEFT_MID, 0, 0);
        s_bat_state = label(h, &inter_semibold_16, 0x30D158, "");
        lv_obj_align(s_bat_state, LV_ALIGN_TOP_RIGHT, -M_PAD, 50);
        lv_obj_set_width(s_bat_state, BAT_BAR_W);
    }
    m_group(pg, "BATTERY");
    s_bat_mv = m_value(m_row(pg, LV_SYMBOL_BATTERY_FULL, "Voltage", NULL), "", false);
    s_bat_stop = m_value(m_row(pg, LV_SYMBOL_CHARGE, "Charging stops at", NULL), "", false);
    m_group(pg, "USB");
    s_bat_usb = m_value(m_row(pg, LV_SYMBOL_USB, "USB power", NULL), "", false);
    s_bat_ma = m_value(m_row(pg, LV_SYMBOL_CHARGE, "Charge current", "Limit we set, not measured"), "", false);
    m_group(pg, "TEMPERATURE");
    s_bat_temp = m_value(m_row(pg, LV_SYMBOL_WARNING, "Charger chip", "The battery has no thermometer"), "", false);
}
static void (*const M_BUILD[MP_COUNT])(void) = {
    [MP_HOME] = m_home, [MP_LOOK] = m_look, [MP_AI] = m_ai, [MP_SOUND] = m_sound, [MP_CHIME] = m_chime, [MP_VOICE] = m_voice,
    [MP_GENERAL] = m_general, [MP_BATT] = m_batt,
};
static void settings_freed(void)   // (what stays: the brightness, the battery bar's last numbers and the character's small picture)
{
    GONE(s_set_card); GONE(s_set_ver); GONE(s_set_rec); GONE(s_set_boost); GONE(s_set_find); GONE(s_find_sub); GONE(s_set_push);
    GONE(s_voice_val); GONE(s_voice_row); GONE(s_voice_sep); GONE(s_voice_name); GONE(s_voice_check); GONE(s_voice_busy);
    GONE(s_voice_busy_kind); GONE(s_voice_head); GONE(s_voice_say); GONE(s_set_wake); GONE(s_set_wifiname); GONE(s_set_macval);
    GONE(s_ai_check); GONE(s_ai_val); GONE(s_set_chime); GONE(s_chime_row); GONE(s_chime_check); GONE(s_chime_name);
    GONE(s_chime_busy); GONE(s_chime_busy_kind); GONE(s_chime_playing_until); GONE(s_chime_wait_from);
    GONE(s_bat_root); GONE(s_bat_pct); GONE(s_bat_fill); GONE(s_bat_state); GONE(s_bat_mv); GONE(s_bat_stop); GONE(s_bat_usb);
    GONE(s_bat_ma); GONE(s_bat_temp); GONE(s_mpage); GONE(s_m_grp); GONE(s_set_park); GONE(s_set_scroll); GONE(s_bb_fill);
    GONE(s_bb_val); GONE(s_bb_bolt); GONE(s_bright_val); GONE(s_vol_val); GONE(s_bright_pill.track); GONE(s_bright_pill.fill);
    GONE(s_vol_pill.track); GONE(s_vol_pill.fill); GONE(s_pal_row_img); GONE(s_pal_row_face); GONE(s_pal_row_initial);
    GONE(s_pal_row_name);
    s_chime_wait_row = -1;
    s_voice_shown = -2;
    s_voice_phase_shown = -1;
    s_mp_cur = MP_HOME;
}

static void battery_page_show(const power_detail_t *d)
{
    bat_bar_show(d);   // home's bar: from the same reading
    if (!d->fresh) return;
    const power_status_t *p = &d->st;
    bool known = p->battery && p->percent >= 0;
    if (known) set_fmt_if_changed(s_bat_root, "%d%%", p->percent);
    else set_if_changed(s_bat_root, p->battery ? "?" : "None");
    if (s_mp_cur != MP_BATT || !s_bat_pct) return;   // the page's own labels only while it shows
    if (known) set_fmt_if_changed(s_bat_pct, "%d%%", p->percent); else set_if_changed(s_bat_pct, "--");
    lv_obj_set_width(s_bat_fill, known ? BAT_BAR_W * p->percent / 100 : 0);
    static const char *phase[] = { "Charging \xE2\x80\xA2 trickle", "Charging \xE2\x80\xA2 starting", "Charging \xE2\x80\xA2 fast",
                                   "Charging \xE2\x80\xA2 topping off", "Full", "Not charging" };
    set_if_changed(s_bat_state, !p->usb ? "On battery" : d->phase >= 0 && d->phase <= 5 ? phase[d->phase] : "Plugged in");
    if (p->battery_mv > 0) set_fmt_if_changed(s_bat_mv, "%d.%02d V", p->battery_mv / 1000, p->battery_mv % 1000 / 10);
    else set_if_changed(s_bat_mv, "--");
    set_fmt_if_changed(s_bat_stop, "%d.%02d V", d->stop_mv / 1000, d->stop_mv % 1000 / 10);
    if (p->usb && p->usb_mv > 0) set_fmt_if_changed(s_bat_usb, "%d.%02d V", p->usb_mv / 1000, p->usb_mv % 1000 / 10);
    else set_if_changed(s_bat_usb, "Unplugged");
    set_fmt_if_changed(s_bat_ma, "%d mA", d->charge_ma);
    if (d->die_c10 != POWER_NO_TEMP) set_fmt_if_changed(s_bat_temp, "%d \xC2\xB0" "C", (d->die_c10 + (d->die_c10 >= 0 ? 5 : -5)) / 10);
    else set_if_changed(s_bat_temp, "--");
}

static void settings_tick(void)
{
    int64_t now = esp_timer_get_time() / 1000;
#if CONFIG_PUFFS_LIVE_VOICE
    if (s_find_sub) set_if_changed(s_find_sub, sonos_find_line());
#endif
#if NAV_SPEAKER
    if (s_chime_wait_from && (audio_chime_played_at() >= s_chime_wait_from || now - s_chime_wait_from > 10000)) {
        // it's playing (or can't, muted): the dots go and the check comes. No green
        // wave beside the name (11 Dec)
        bool played = audio_chime_played_at() >= s_chime_wait_from;
        int i = s_chime_wait_row;
        s_chime_wait_from = 0;
        s_chime_wait_row = -1;
        for (int k = 0; k < CHIME_ROWS && s_chime_row[0]; k++)
            row_busy_set(s_chime_busy[k], s_chime_name[k], &s_chime_busy_kind[k], 0);
        (void)played; (void)i;
        chimes_show();
    }
    if (s_chime_playing_until && now > s_chime_playing_until) {   // the chime has played: the wave goes
        s_chime_playing_until = 0;
        for (int k = 0; k < CHIME_ROWS && s_chime_row[0]; k++) row_busy_set(s_chime_busy[k], s_chime_name[k], &s_chime_busy_kind[k], 0);
    }
#endif
    if (s_set_scroll && (vlist_cur() != s_voice_shown || voices_gpt_rev() != s_voice_rev ||
        vlist_phase() * 16 + vlist_pending() + (*voices_failed() ? 8 : 0) != s_voice_phase_shown ||
        (s_voice_row[0] && vlist_count() &&
        lv_obj_has_flag(s_voice_row[0], LV_OBJ_FLAG_HIDDEN)))) voices_show();   // a pick or the list just landed
    if (now - s_set_ticked < 1000) return;   // once a second is plenty
    s_set_ticked = now;
    if (s_set_scroll) {
        static int64_t asked;
#if CONFIG_PUFFS_MILESTONE >= 5
        if (!voices_count() && sync_connected() && now - asked > 5000) { asked = now; voices_refresh(); }
#endif
        voices_show();
    }
    // the switches follow the real state (the power button can change recording)
    bool aon = CONFIG_PUFFS_MILESTONE >= 3 && audio_ambient_enabled();
    if (s_set_rec && lv_obj_has_state(s_set_rec, LV_STATE_CHECKED) != aon) {
        if (aon) lv_obj_add_state(s_set_rec, LV_STATE_CHECKED); else lv_obj_remove_state(s_set_rec, LV_STATE_CHECKED);
    }
    power_detail_watch();   // readings once a second while Settings is open, made off this task
    power_detail_t pd = power_detail();
    battery_page_show(&pd);
    // General: Wi-Fi's network name and the Mac (Device's status rows are gone, 21 Dec)
#if CONFIG_PUFFS_MILESTONE < 4
    const char *wifi = "Off", *mac = "Off";
#else
    const char *wifi = sync_connected() ? "Connected" : sync_enabled() ? "Connecting…" : "Off";
#if CONFIG_PUFFS_MILESTONE >= 5
    const char *mac = mac_online() ? "Online" : "Not found";
#else
    const char *mac = sync_connected() ? "When plugged in" : "Off";
#endif
#endif
    set_if_changed(s_set_macval, mac);
    {   // the network's name (the keychain knows it; nothing secret)
        wifi_ap_record_t ap;
        if (sync_connected() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) set_fmt_if_changed(s_set_wifiname, "%.20s", (char *)ap.ssid);
        else set_if_changed(s_set_wifiname, wifi);
    }
    // The card's recordings: counting them reads the card's folder and took up to half a second. Under the
    // display lock it stalled the Settings scroll and slide (17 Dec), and still froze Settings' first
    // frame for ~0.5 s (screen pass, 19 Dec: 507 and 569 ms). Now counted in main's loop, off the display
    // lock (nav_card_count_poll); this only shows the number.
    (void)now;
    int card_n = s_card_n;
    if (!storage_ready()) set_if_changed(s_set_card, "No card");
    else if (card_n > 0) set_fmt_if_changed(s_set_card, "%d recording%s for the Mac", card_n, card_n == 1 ? "" : "s");
    else if (card_n == 0) set_if_changed(s_set_card, "Ready");
}

// main's loop (no display lock): the card's recordings counted once at start, then every 30 s while
// Settings is up
// counted in a task of its own, never on the main loop (23 Dec: the main loop waited 20 s on the card
// here, behind a face read that wouldn't finish, and the freeze check restarted Puffs every 30 s)
static volatile bool s_card_counting;
static volatile int s_card_scan_ms = -1;
int nav_card_scan_ms(void) { return s_card_scan_ms; }
int nav_card_count(void) { return s_card_n; }
static void card_count_task(void *arg)
{
    int64_t t = esp_timer_get_time();
    s_card_n = storage_count_inbox();
    s_card_scan_ms = (int)((esp_timer_get_time() - t) / 1000);
    s_card_counting = false;
    vTaskDelete(NULL);
}
void nav_card_count_poll(int64_t now_ms)
{
    static int64_t at;
    if (!storage_ready()) { s_card_n = -1; return; }
    if (s_card_counting) return;
    if (s_card_n >= 0 && !(s_settings && s_panel == s_settings && now_ms - at > 30000)) return;
    at = now_ms;
    s_card_counting = true;
    if (xTaskCreate(card_count_task, "cardcount", 4096, NULL, 2, NULL) != pdPASS) s_card_counting = false;
}

// --------------------------------------------------------------- gestures

// Notetaker closes like an iPhone app: drag up from the bottom and the card
// follows the finger; past a third of the way it slides off, else snaps back.
static void notes_slide_back(void) { if (s_panel) panel_slide(s_panel, 0, false); }
static void notes_drag_cb(lv_event_t *e)
{
    static bool active;
    static ui_drag_t g;
    static int32_t x0;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        // Apps closes by pulling down from anywhere; other panels by swiping up from the bottom
        // (with the app grid scrolled down, the drag is the grid's own scroll)
        // (19 Dec: a scroll near the bottom closed Settings): only from the bottom edge band
        // every other app: a pull down anywhere (pull_down_tick); the bottom edge's swipe up is gone (20 Dec)
        // a pull that starts in the top strip (status pill, grabber: above the page) closes it wherever the page is
        // scrolled, as on iOS
        active = s_panel == s_apps && drag_pull_is_app(p.y, PD_TOP_BAND, s_apps_grid != NULL, s_apps_grid ? lv_obj_get_scroll_y(s_apps_grid) : 0);
        ui_drag_begin(&g, p.y);
        x0 = p.x;
        if (active && s_panel) gp_spring_stop(s_panel);   // the pal is uncovered only once it moves
        else active = false;
        break;
    case LV_EVENT_PRESSING:
        // the panel can close under a held finger (17 Dec crash: translate_y on NULL)
        if (active && !s_panel) active = false;
        if (active) {
            int32_t dy = ui_drag_move(&g, p.y);
            // a real drag (not a tap on a button down here): show the pal underneath
            if ((s_panel == s_apps ? dy : -dy) > 6) {
                if (s_pals && s_panel == s_pals) pal_live_stop();
                pal_uncover();
            }
            if (s_panel == s_apps) lv_obj_set_style_translate_y(s_panel, dy > 0 ? dy : 0, 0);
            else lv_obj_set_style_translate_y(s_panel, dy < 0 ? dy : 0, 0);
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        if (active && !s_panel) active = false;
        if (active) {
            // project the flick: a quick one closes even from a short drag
            int go_dir = ui_drag_release(&g, p.y, 466, 0);   // past half the screen, flick included
            s_release_v = ui_drag_velocity(&g);
            (void)x0;
            if (go_dir == 1) go(s_home, LV_SCR_LOAD_ANIM_NONE);
            else notes_slide_back();
        }
        active = false;
        break;
    default:
        break;
    }
}

// ---- Pull down closes every app (20 Dec).
// One place for every panel on home's screen (Settings and its pages,
// Haptics, Cameras, Guide, Pals, Notes): the drawer keeps its own (notes_drag_cb), Music has its own pull
// (music_pull_home), and the camera player over an app its own swipes. Read from the pointer each tick, so a list
// or a button under the finger needn't pass the drag on. A press that starts with no scrolled list under it and
// goes down (more down than sideways) takes the app: it follows the finger 1:1, leaves past half the screen or on
// a flick (ui_drag_past_half), else springs back. A list scrolled down scrolls; once at its top, a new pull closes.
//
// Messages is the one surface that isn't a panel (the chat sheet, s_v[SHEET_CHAT]), and its list is bottom-anchored:
// it opens on the newest message, so a pull down on the bubbles means "show me older ones" and the list is almost
// never at its top. Top edge only (owner's pick, 20 Dec, option a): a pull that starts in the top band
// (y < PD_CHAT_BAND: the pill and the faded strip above the first bubble) closes Messages; a pull on the bubbles
// always scrolls the history, even at the oldest message or in a short chat. The close is the
// chat's own spring (settle_v) and marks s_chat_swiped, so the ask is cancelled as the swipe up did (main.c).
// Easier (20 Dec: Messages was hard to drag down; the log showed runs of spring-backs, pulls
// that let go short of half): the band takes the pill and the title area, and Messages closes past a third (a flick
// projected past a third counts too). Messages only: every other app keeps past half.
// 31 Dec: bubbles pass under the lower part of that band, and a slow drag from y 81 to 104 on a card meant the list (pulls to close
// began at y 13 to 59). So from CHAT_PAD_TOP_MIN down, where bubbles are, it closes only with the list at its top.
#define PD_CHAT_BAND 110
// Every app: a pull that starts in the top strip, above any list (the status pill
// and the grabber, y < PD_TOP_BAND = where the drawer's page starts), closes it however far its list is scrolled.
// A pull that starts on the list scrolls it, and closes only if the list was at its top.
#define PD_CHAT_CLOSE_FRAC 3
static struct { int mode; lv_point_t p0; ui_drag_t g; lv_obj_t *panel, *scroller; bool top, chat; } s_pd;   // mode: 0 up, 1 deciding, 2 ours, -1 not ours
bool nav_pull_down_on(void) { return s_pd.mode == 2; }   // whichever takes the finger first keeps it (ui_pager.c)
static bool pd_chat_ok(void)
{
    return !s_panel && s_v[SHEET_CHAT] >= 0.999f && !gp_spring_running(&s_v[SHEET_CHAT]) && !gp_spring_running(&s_pop) &&
           s_drag != DRAG_CHAT && !cam_alert_showing() && !watch_active();
}
static bool pd_panel_ok(void)
{
    if (s_gallery && s_panel == s_gallery && gallery_menu_up()) return false;   // a swipe is a way back from the push's menu; the finger that pushed pulls nothing
    return s_panel && s_panel != s_apps && s_panel != s_music && !lv_obj_has_flag(s_panel, LV_OBJ_FLAG_HIDDEN) &&
           !gp_spring_running(s_panel) && !cam_alert_showing() && s_v[SHEET_TRAY] <= 0 && s_v[SHEET_CHAT] <= 0;
}
static void pd_find_scroller(lv_point_t p)   // the scrolling list under the finger; top false on a feel pad
{
    s_pd.scroller = NULL;
    s_pd.top = true;
    for (lv_obj_t *o = lv_indev_search_obj(s_pd.panel, &p); o && o != lv_obj_get_parent(s_pd.panel); o = lv_obj_get_parent(o)) {
        if (lv_obj_has_flag(o, UI_DRAG_OWN_VERTICAL)) { s_pd.top = false; return; }   // its own drags (the feel pad)
        if (s_pd.scroller) continue;
        if (!lv_obj_has_flag(o, LV_OBJ_FLAG_SCROLLABLE) || (lv_obj_get_scroll_top(o) <= 0 && lv_obj_get_scroll_bottom(o) <= 0)) continue;
        s_pd.scroller = o;   // where it's scrolled to is judged when the pull is decided (drag_pull_is_app)
    }
}
static void pd_release(void)
{
    lv_obj_t *p = s_pd.panel;
    float v = ui_drag_velocity(&s_pd.g);
    int32_t dy = s_pd.g.d > 0 ? s_pd.g.d : 0;
    if (s_pd.chat) {   // Messages: its own spring, the same rule
        bool gone = ui_drag_past_half((float)dy, v, 2.0f * 466 / PD_CHAT_CLOSE_FRAC);   // past a third (half of 2/3)
        use_log("messages pull: from y %d, %d px, %.2f px/ms: %s", (int)s_pd.p0.y, (int)dy, (double)v, gone ? "closed" : "sprang back");
        if (gone) { s_chat_swiped = true; ESP_LOGI("nav", "messages: pulled down: home"); }
        s_last_was_drag = true;
        settle_v(SHEET_CHAT, !gone, -v);
        return;
    }
    ui_meas_end("panel pull");
    if (!p || s_panel != p) return;
    if (ui_drag_past_half((float)dy, v, 466)) {
        ESP_LOGI("nav", "pulled down: home");
        s_release_v = v;
        go(s_home, LV_SCR_LOAD_ANIM_NONE);
    } else {
        notes_slide_back();
    }
}
static void pull_down_tick(lv_timer_t *t)
{
    (void)t;
    lv_indev_t *in = lv_indev_get_next(NULL);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in) return;
    bool pressed = lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
    if (!pressed) {
        if (s_pd.mode == 2) pd_release();
        s_pd.mode = 0;
        ui_touch_tick_idle(t);   // till the next press
        return;
    }
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (s_pd.mode == 0) {
        s_pd.chat = pd_chat_ok();
        if (!s_pd.chat && !pd_panel_ok()) { s_pd.mode = -1; return; }
        // a panel: only a press on it on the active screen, nothing on the top layer over it (1605a8e). Messages'
        // sheet is on s_home itself, checked by pd_chat_ok
        if (!s_pd.chat) {
            lv_obj_t *over = lv_indev_search_obj(lv_layer_top(), &p);
            if (lv_obj_get_screen(s_panel) != lv_screen_active() || (over && over != lv_layer_top())) { s_pd.mode = -1; return; }
        }
        s_pd.mode = 1;
        // where the finger landed, not where this tick first saw it: a quick pull from the very top is caught by the
        // top band, and every app measures it from the same place (20 Dec: Messages "inconsistent")
        if (!ui_fps_down_point(&s_pd.p0)) s_pd.p0 = p;
        s_pd.panel = s_pd.chat ? s_chat_sheet : s_panel;
        pd_find_scroller(s_pd.p0);
        if (s_pd.chat) {   // Messages: the top band only; the bubbles always scroll
            if (s_pd.p0.y >= PD_CHAT_BAND) { s_pd.mode = -1; return; }
            s_pd.scroller = s_chat_list;
            s_pd.top = true;
        }
        return;
    }
    if (s_pd.mode == 1) {
        int dx = p.x - s_pd.p0.x, dy = p.y - s_pd.p0.y;
        if (LV_ABS(dx) < 8 && LV_ABS(dy) < 8) return;   // still a tap (LVGL's own scroll starts at 10)
        // false on a feel pad; a list scrolled down keeps it unless it started in the top strip (drag_pull_is_app)
        bool top = s_pd.top && (!s_pd.scroller || drag_pull_is_app(s_pd.p0.y, s_pd.chat ? CHAT_PAD_TOP_MIN : PD_TOP_BAND, true,
                                                                       lv_obj_get_scroll_y(s_pd.scroller)));
        bool still = s_pd.chat ? pd_chat_ok() : s_panel == s_pd.panel && !gallery_menu_up();   // (a push opened its menu: this finger has done its work)
        if (dy <= 0 || dy <= LV_ABS(dx) || !top || !still || ui_pager_dragging()) { s_pd.mode = -1; return; }
        s_pd.mode = 2;
        ui_press_cancel();               // the row or button under the finger: no press, no click
        lv_indev_reset(in, NULL);        // no list scroll, no gesture under it
        lv_indev_wait_release(in);
        if (s_pd.scroller && lv_obj_get_scroll_y(s_pd.scroller) < 0) lv_obj_scroll_to_y(s_pd.scroller, 0, LV_ANIM_OFF);   // an elastic start: back
        ui_drag_begin(&s_pd.g, s_pd.p0.y);
        if (s_pd.chat) {
            chat_touched();
            sheet_meas_begin(SHEET_CHAT);   // "sheet messages ... close" lines, as before
            open_shot_take();
        } else {
            gp_spring_stop(s_pd.panel);
            app_leaving(s_pd.panel);
            pal_uncover();   // the face starts back before the picture is made, not after (31 Dec)
            panel_pic_begin(s_pd.panel);   // down with the finger as one picture
            ui_meas_begin("panel pull");
            ui_meas_tag(panel_name(s_pd.panel), "");
        }
    }
    // only a pull this tick took (mode 2). A press it turned down (-1) is left alone till it lifts: it used to fall
    // through here and move whatever s_pd last held, or NULL before the first pull since boot (20 Dec panics,
    // cause 28 at 0x30 in lv_obj_set_style_translate_y from here)
    if (s_pd.mode != 2) return;
    int32_t dy = ui_drag_move(&s_pd.g, p.y);
    if (s_pd.chat) {   // 1:1, the pal under it
        // something else took Messages mid-pull (an app opened over it, a tile's spring): leave it to that, never
        // drag it back. pd_release only runs for mode 2, so the let-go is left alone too
        if (s_panel || gp_spring_running(&s_v[SHEET_CHAT])) {
            use_log("messages pull: from y %d, %d px: taken over (%s)", (int)s_pd.p0.y, (int)dy, s_panel ? "an app" : "a spring");
            s_pd.mode = -1;
            return;
        }
        apply_sheet(SHEET_CHAT, 1.0f - (dy > 0 ? dy : 0) / SHEET_D);
        return;
    }
    if (!s_pd.panel || s_panel != s_pd.panel) { s_pd.mode = -1; return; }   // never a NULL or a panel that went
    if (dy > 6) pal_uncover();   // a real drag: the pal shows underneath
    lv_obj_set_style_translate_y(s_pd.panel, dy > 0 ? dy : 0, 0);
}


// 28 Dec: the drawer's old status row (s_sb: Wi-Fi, time, bolt, percent; ~5 objects from boot) is gone: it was hidden
// since 17 Dec (the status strip, ui_status, shows all of it on every screen) and never shown again
static void set_if_changed(lv_obj_t *l, const char *text)
{
    if (l && strcmp(lv_label_get_text(l), text) != 0) lv_label_set_text(l, text);   // (NULL: its page isn't built)
}

// --------------------------------------------------------------- public

// ---------------------------------------------------------------- Music
// A panel like Settings (music.c draws it). Its own finger code pages left and
// right; up and down come here: the drawer rises over Music and the chat comes
// down over it, following the finger like on home (11 Dec).
static void music_open_panel(void)   // display lock held
{
    if (!s_music) {
        s_music = new_screen();
        music_build(s_music);
    }
    if (s_music && s_panel == s_music) music_slide_end();   // asked for again on its way in: it shows as it is
    stop_settle(SHEET_CHAT);
    // from the chat's card: the chat makes way, still showing till Music has slid over it
    s_ms_chat = !s_panel && s_v[SHEET_CHAT] >= 0.999f;
    apply_sheet(SHEET_CHAT, 0);
    music_shown();
    go(s_music, LV_SCR_LOAD_ANIM_NONE);
}
void nav_open_music_locked(void) { music_open_panel(); }   // home's Sonos button (display lock held)
static void open_music_cb(void *u)
{
    (void)u;
    bsp_display_lock(-1);
    music_open_panel();
    bsp_display_unlock();
}
void nav_open_music(void) { nav_on_screen_task(open_music_cb, NULL); }
bool nav_music_open(void) { return s_music && s_panel == s_music; }
bool nav_music_on_top(void)   // hw_volume.c: Music is up with nothing over it, so the side buttons are its volume
{
    return s_music && s_panel == s_music && !lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN) && s_v[SHEET_CHAT] <= 0 &&
           s_v[SHEET_TRAY] <= 0;
}

// ---------------------------------------------------------------- Haptics lab (haptic_lab.c)
static void notes_drag_cb(lv_event_t *e);
// ---------------------------------------------------------------- Guide (a QR code for guide.html)
// 19 Dec: a QR code that opens guide.html. The code is made
// once on the Mac (tools/make_guide_qr.py -> guide_qr.c) and drawn 1:1 on a white card whose 14 px margin
// is the quiet zone: no QR maths on the keychain. Lean program (27 Dec): guide_qr.c keeps the 33 x 33
// modules as bits (165 bytes, not the 53 KB picture, which sat in PSRAM all the time); guide_qr_image()
// paints the same 231 x 231 L8 picture into PSRAM on the first open. No room: the address as text instead.
// The page is made on first open and kept. Black ink on white.
extern const char guide_qr_url[];
extern const int guide_qr_n, guide_qr_module;
extern const uint8_t guide_qr_bits[];
#define GUIDE_QR_PAD 14   // two modules of quiet zone
#define GUIDE_QR_CY  240
static lv_image_dsc_t s_guide_qr;
static const lv_image_dsc_t *guide_qr_image(void)
{
    if (s_guide_qr.data) return &s_guide_qr;
    const int n = guide_qr_n, m = guide_qr_module, side = n * m, rb = (n + 7) / 8;
    uint8_t *px = heap_caps_malloc((size_t)side * side, MALLOC_CAP_SPIRAM);
    if (!px) {
        use_log("guide: no room for the QR picture (%d KB; PSRAM largest %u KB), the address instead", side * side / 1024,
                (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
        return NULL;
    }
    for (int y = 0; y < n; y++) {
        uint8_t *row = px + (size_t)y * m * side;
        for (int x = 0; x < n; x++)   // dark modules black (0), light white (255)
            memset(row + x * m, (guide_qr_bits[y * rb + x / 8] & (0x80 >> (x % 8))) ? 0 : 255, m);
        for (int k = 1; k < m; k++) memcpy(row + (size_t)k * side, row, side);
    }
    s_guide_qr = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_L8, .w = side, .h = side, .stride = side },
        .data_size = (uint32_t)(side * side),
        .data = px,
    };
    return &s_guide_qr;
}
static void guide_freed(void)
{
    if (!s_guide_qr.data) return;
    lv_image_cache_drop(&s_guide_qr);
    heap_caps_free((void *)s_guide_qr.data);
    GONE(s_guide_qr);
}
static void guide_build(lv_obj_t *panel)
{
    lv_obj_t *t = label(panel, &inter_semibold_26, 0xFFFFFF, "Puffs guide");
    at(t, 233, 82);
    const lv_image_dsc_t *qr = guide_qr_image();
    if (!qr) {   // the fallback: the address, plainly
        lv_obj_t *u = label(panel, &inter_regular_22, 0xFFFFFF, guide_qr_url + strlen("https://"));
        lv_obj_set_width(u, 360);
        lv_label_set_long_mode(u, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(u, LV_TEXT_ALIGN_CENTER, 0);
        at(u, 233, GUIDE_QR_CY);
        return;
    }
    const int card = qr->header.w + 2 * GUIDE_QR_PAD;
    lv_obj_t *c = box(panel, card, card, 22, 0xFFFFFF);
    at(c, 233, GUIDE_QR_CY);
    lv_obj_t *q = lv_image_create(c);
    lv_image_set_src(q, qr);
    lv_obj_center(q);
    lv_obj_t *cap = label(panel, &inter_regular_22, 0xB4B4B9, "Scan to open the guide");
    at(cap, 233, GUIDE_QR_CY + card / 2 + 30);
}
// ---------------------------------------------------------------- Gallery (gallery.c)
static void gallery_up(void)   // every open (display lock held)
{
    camcards_release(true);   // Messages' kept drawings make room for the tiles
    gallery_shown();
}
// ---------------------------------------------------------------- Voice notes (vnotes_app.c)
static void notes_open_panel(void)   // display lock held
{
    if (s_notes && s_panel == s_notes) { vnapp_shown(); return; }   // already there: a recording's screen comes up
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_CHAT, 0);   // from Messages: it makes way, as for Music
    app_open(&s_notes);
}
void nav_notes_open(void) { notes_open_panel(); }
bool nav_notes_showing(void) { return s_notes && s_panel == s_notes && !lv_obj_has_flag(s_notes, LV_OBJ_FLAG_HIDDEN); }
void nav_notes_to_chat(void) { tile_open(TILE_CHAT); }
// a voice note asked for in Messages, back as a card there (display lock held). Not in the kept history: the app has it
void nav_chat_vnote(const char *id)
{
    make_room();
    maybe_timestamp();
    lv_obj_t *row = chat_row(KIND_CARD);
    lv_obj_set_x(vnapp_card(row, id, MEDIA_BUBBLE_W), CHAT_COL_X);
    s_last_msg_ms = esp_timer_get_time() / 1000;
    regroup();
    follow();
    chat_touched();
}
// ---------------------------------------------------------------- Cameras (cameras_app.c)
// Haptics opens from Settings and goes back to it (21 Dec; was the drawer's, 16 Dec):
// iOS-style, the app slides in from the right over Settings, which moves to -30 %, and back the other way,
// 250 ms ease-out. Only these two move, only while they do.
#define HLAB_SLIDE_MS 250
static void hlab_slide_exec(void *o, int32_t v)
{
    s_anim_steps++;
    lv_obj_set_style_translate_x(o, v, 0);
    if (s_settings) lv_obj_set_style_translate_x(s_settings, -140 + v * 140 / 466, 0);
}
static void hlab_slid(lv_anim_t *a)
{
    if (s_settings) lv_obj_set_style_translate_x(s_settings, 0, 0);
    lv_obj_set_style_translate_x(a->var, 0, 0);
    panel_opened(a);   // hides the panel slid over (s_prev_panel), the pal stays covered
}
static void hlab_slide(lv_obj_t *under, lv_obj_t *over, int32_t from, int32_t to)
{
    lv_obj_set_style_translate_y(under, 0, 0);
    lv_obj_remove_flag(under, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(over, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(under);
    lv_obj_move_foreground(s_hlab);   // Haptics on top, Settings under it
    sprites_hold(HOLD_PANEL, true);
    anim_clock_start();
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_hlab);
    lv_anim_set_exec_cb(&a, hlab_slide_exec);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, HLAB_SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, hlab_slid);
    lv_anim_start(&a);
    hlab_slide_exec(s_hlab, from);
    log_ram("panel opening");
}
static void hlab_open_from_settings(void)   // Settings > Haptics (display lock held)
{
    if (s_panel != s_settings) { app_open(&s_hlab); return; }   // not over Settings: up from the bottom, as any app
    app_make(&s_hlab);
    ui_sheet_grabber(s_hlab, UI_SHEET_GRAB_Y);   // a pull down still closes it home
    lv_obj_set_style_translate_y(s_hlab, 0, 0);
    pl_swap(&s_pl, s_hlab);   // Settings stays up under it till the slide ends (hlab_slid)
    hlab_slide(s_settings, s_hlab, 466, 0);
}
// the Haptics home's back chevron and swipe right: Settings comes back under it (display lock held: an LVGL event)
void nav_hlab_to_settings(void)
{
    if (!s_hlab || s_panel != s_hlab) return;
    app_make(&s_settings);
    pl_swap(&s_pl, s_settings);
    hlab_slide(s_settings, s_hlab, 0, 466);
}

// phase 0: the finger started up or down (dy's sign), 1: it moved, 2: let go (v px/ms, + = down).
// Called from music.c's timer, in the LVGL task.
static int s_music_sheet = -1;
// A pull down on Music closes it to home, as every app; it never opens Messages or Alerts (20 Dec).
// Music follows the finger down and leaves past half the screen or on a flick, else springs back.
#define MUSIC_PULL_HOME 2
static void music_pull_home(int phase, int dy, float v)
{
    if (!s_music || s_panel != s_music) { s_drag = DRAG_NONE; s_music_sheet = -1; return; }
    if (phase == 0) { gp_spring_stop(s_music); music_slide_end(); s_drag = DRAG_IGNORE; pal_uncover(); panel_pic_begin(s_music); }
    if (dy > 6) pal_uncover();   // a real drag: the pal shows underneath
    if (phase < 2) { lv_obj_set_style_translate_y(s_music, dy > 0 ? dy : 0, 0); return; }
    s_drag = DRAG_NONE;
    s_music_sheet = -1;
    if (ui_drag_past_half(dy > 0 ? dy : 0, v, 466)) {
        ESP_LOGI("nav", "music: pulled down: home");
        music_left_by_hand();
        s_release_v = v;
        panel_leave(466);
    } else {
        panel_slide(s_music, 0, false);
    }
}
void nav_music_sheet(int phase, int dy, float v)
{
    if (phase == 0 && dy > 0) s_music_sheet = MUSIC_PULL_HOME;
    if (s_music_sheet == MUSIC_PULL_HOME) { music_pull_home(phase, dy, v); return; }
    if (phase == 0) {
        s_music_sheet = SHEET_TRAY;   // up: the drawer, as from home
        music_slide_end();
        stop_settle(s_music_sheet);
        if (s_music_sheet == SHEET_CHAT) {
            scroll_open_mid();   // open at the newest, as from home
            lv_obj_move_foreground(s_chat_sheet);
            chat_touched();
        } else {
            lv_obj_move_foreground(s_apps);
        }
        s_drag = s_music_sheet == SHEET_CHAT ? DRAG_CHAT : DRAG_TRAY;   // no "half open" fix-up meanwhile
        s_base = 0;
    }
    if (s_music_sheet < 0) return;
    float raw = (s_music_sheet == SHEET_CHAT ? dy : -dy) / 466.0f;
    if (phase < 2) { apply_sheet(s_music_sheet, rubber(raw)); return; }
    float toward = s_music_sheet == SHEET_CHAT ? v : -v;
    bool open = ui_drag_settle_open(0, s_v[s_music_sheet] * SHEET_D, toward, SHEET_D);   // from Music it starts closed
    if (s_music_sheet == SHEET_CHAT && sheet_opens(dy, toward)) open = true;
    settle_v(s_music_sheet, open, toward);
    s_drag = DRAG_NONE;
    s_music_sheet = -1;
}

// once the chat or the drawer has fully come over Music, Music steps aside
static void music_panel_tick(void)
{
    // no status bar over Music: it covered the speaker pill on Now playing (17 Dec)
    ui_status_hold(UI_STATUS_HOLD_MUSIC, s_music && s_panel == s_music && !lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN));
    if (nav_music_sliding() && !gp_spring_running(s_music)) music_slide_end();   // whatever stopped it: never left as a picture
    if (s_pp_of && !gp_spring_running(s_pp_of) && s_pd.mode != 2 && s_drag == DRAG_NONE) panel_pic_end();   // (any app's)
    if (!s_music || lv_obj_has_flag(s_music, LV_OBJ_FLAG_HIDDEN) || s_drag != DRAG_NONE) return;
    if (s_panel == s_music && s_v[SHEET_CHAT] >= 0.999f && !gp_spring_running(&s_v[SHEET_CHAT])) {
        panel_close_now();               // the chat is on top now, as if opened from home
        apply_sheet(SHEET_CHAT, 1.0f);   // (keeps the pal covered under it)
    } else if (s_panel != s_music && !gp_spring_running(s_music) && !gp_spring_running(&s_v[SHEET_TRAY])) {
        panel_closed(&(lv_anim_t){ .var = s_music });   // the drawer took over (apps_became_panel)
    }
}

void nav_init(lv_obj_t *home)
{
    TaskHandle_t lv = xTaskGetHandle("lvgl");
    ESP_LOGI("nav", "lvgl task core: %d", lv ? (int)xTaskGetCoreID(lv) : -2);
    bsp_display_lock(-1);
    s_home = home;
    // a mem mark after each piece (28 Dec): the boot's battery.log itemizes what each one holds
    mem_mark("nav: before");
    build_apps();
    mem_mark("nav: drawer");
    lv_timer_set_repeat_count(lv_timer_create(pal_thumbs_boot, 20000, NULL), 1);   // every pal's small picture, once settled
    build_chat();
    mem_mark("nav: messages");
    voicechat_init();    // Voice chat (beta): reads the choice; builds nothing in Classic
    mem_mark("nav: voice chat");
    bright_load();   // Settings itself: at its first open (settings_build)
    lv_timer_set_repeat_count(lv_timer_create(chat_text_boot, CHAT_TEXT_MS, NULL), 1);   // Messages' newest words (text only)
    apply_sheet(SHEET_TRAY, 0);
    apply_sheet(SHEET_CHAT, 0);
    ui_touch_tick_create(pull_down_tick, NULL);   // a pull down closes every app (pull_down_tick); 10 ms while touched
    ui_fps_watch_real();   // the touch's own landing point for it (ui_fps_down_point)
    lv_obj_t *panels[] = { s_apps };   // the drawer's own drag; every other app is pull_down_tick's alone
    for (int i = 0; i < 1; i++) {
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(panels[i], notes_drag_cb, LV_EVENT_PRESS_LOST, NULL);
    }
    // home has no home bar: the gestures are implied (panels keep theirs)
    nvs_handle_t nh;
    if (nvs_open("puffs", NVS_READWRITE, &nh) == ESP_OK) {   // the old light mode's and Watch home's choices (gone 30 Dec): cleared once
        bool had = nvs_erase_key(nh, "light") == ESP_OK;
        had |= nvs_erase_key(nh, "home_layout") == ESP_OK;
        if (had) nvs_commit(nh);
        nvs_close(nh);
    }
    pal_row_bake();
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_home, drag_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_remove_flag(s_home, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(s_home, LV_OBJ_FLAG_CLICKABLE);
    // a flick coasts like iOS (0.998 per ms ~ 2% per 10 ms step; LVGL's default is 10%)
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) lv_indev_set_scroll_throw(in, 3);
    ui_micro_tap_everywhere();   // every tap that acts clicks (16 Dec)
    mem_mark("nav: sheets, gestures");
    bsp_display_unlock();
    ui_status_init();   // the status strip at 12 o'clock, on every screen (17 Dec)
    ui_status_silent(audio_incognito());
    ui_status_wifi(sync_connected());
}

// The chat's minute, for every other screen too (11 Dec): Settings and its
// pages, the drawer, Pals, Watching and Alerts slide away to the pal after a minute
// with no touch, silently. Never while listening, talking or a sound plays.
static int64_t s_screens_busy_at;
static bool screens_busy(void)
{
    if (talk_busy() || live_busy() || s_turn != TURN_NONE || s_handsfree || audio_note_active()) return true;
    int64_t now = esp_timer_get_time() / 1000;
    if (now - audio_chime_played_at() < 5000 || (s_chime_wait_from && now - s_chime_wait_from < 10000)) return true;
    for (int k = 0; k < VOICE_ROWS; k++) if (s_voice_busy_kind[k]) return true;   // a voice's hello loading or playing
    for (int k = 0; k < CHIME_ROWS; k++) if (s_chime_busy_kind[k]) return true;
    return false;
}
// what's open besides home and the chat (the chat keeps its own clock, chat_idle_tick)
// Music up as home (Sonos playing, mockup v5) is home: the idle return leaves it alone, unless it's
// on another page or the Speakers sheet: then it goes back to Now playing, never closing (11 Dec)
static bool music_up_home(void) { return s_music && s_panel == s_music && music_wants_home(); }
// Alerts isn't closed by the idle minute (20 Dec: it closed while being read): only by a gesture,
// a talk press, or the screen resting (main.c screen_doze). The Watching app still is.
static bool screens_open(void) { return (s_panel && !(music_up_home() && !music_off_now())) || s_v[SHEET_TRAY] > 0 || (watch_active() && !watch_alerts_open()); }
static bool screens_should_close(int64_t idle_ms, bool open, bool busy, bool dragging)
{
    return open && !busy && !dragging && idle_ms > CHAT_IDLE_MS;
}
static bool screens_idle_tick(bool close)
{
    int64_t now = esp_timer_get_time() / 1000;
    bool open = screens_open();
    if (!open || screens_busy()) s_screens_busy_at = now;   // the minute starts once it's open and quiet
    int64_t idle = LV_MIN((int64_t)lv_display_get_inactive_time(NULL), now - s_screens_busy_at);
    bool dragging = s_drag != DRAG_NONE || gp_spring_running(&s_v[SHEET_TRAY]);
    if (!screens_should_close(idle, open, false, dragging)) return false;
    if (!close) return true;
    ESP_LOGI("nav", "screen idle %d s: back to the pal", CHAT_IDLE_MS / 1000);
    s_screens_busy_at = now;
    if (watch_active() && !watch_alerts_open()) watch_idle_close("idle minute");   // Watching: swipes itself up
    if (music_up_home()) music_to_now();          // Sonos playing: Music stays, on Now playing
    else if (s_panel) go(s_home, LV_SCR_LOAD_ANIM_NONE);   // the app leaves upward, as a swipe would
    if (s_v[SHEET_TRAY] > 0) settle(SHEET_TRAY, false);
    return true;
}
static void idle_close(void *u)   // on the screen's task, and looked at again there: a finger or a press may have come first
{
    (void)u;
    bsp_display_lock(-1);
    chat_idle_tick(true);
    screens_idle_tick(true);
    bsp_display_unlock();
}

// The books' sweep, every tick: an app panel showing that the books don't allow (pl_may_show: not the open one, not the
// one under it while that one slides in, not one sliding away) is hidden as its close would. Nothing should get here;
// if something does, it's said in the use log, and it never stays (22 Dec, the stuck Cameras). The
// drawer is a sheet till it lands, so only once its sheet is shut and still.
static bool panel_moving(lv_obj_t *o)
{
    return o && (gp_spring_running(o) || (o == s_hlab || o == s_settings ? lv_anim_get(s_hlab, hlab_slide_exec) != NULL : false));
}
static bool panel_showing(lv_obj_t *o) { return o && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN); }
// An app that has closed gives back everything of its own, whichever way it closed: nothing here is told, it is seen. One a tick,
// once nothing has moved or been touched for APP_FREE_MS (never during a slide; opened again before that, it is simply still
// there). The next open builds it as the first did. What it leaves is a few bytes: a chosen page, a recording's file.
#define APP_FREE_MS 1000
static lv_obj_tree_walk_res_t spring_off(lv_obj_t *o, void *u) { (void)u; gp_spring_stop(o); return LV_OBJ_TREE_WALK_NEXT; }
static void app_free(const app_panel_t *a)
{
    lv_obj_t *o = *a->panel;
    int64_t t0 = esp_timer_get_time();
    size_t was = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (a->closed) a->closed();   // (covered by another app it was only hidden: its pictures first)
    lv_obj_tree_walk(o, spring_off, NULL);   // (LVGL takes its own animations along)
    lv_obj_delete(o);
    *a->panel = NULL;
    a->freed();
    if (s_pd.panel == o) { s_pd.panel = NULL; s_pd.scroller = NULL; }
    if (s_pm_obj == o) s_pm_obj = NULL;
    use_log("%s: closed, freed in %d ms: %d KB back, PSRAM free %u largest %u KB", a->name, (int)((esp_timer_get_time() - t0) / 1000),
            (int)((heap_caps_get_free_size(MALLOC_CAP_SPIRAM) - was) / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}
static void apps_free(void)
{
    static int64_t busy_at;
    const int64_t now = esp_timer_get_time();
    if (!nav_still() || s_drag != DRAG_NONE || s_pp_of) busy_at = now;   // (a press nobody took, a panel's picture still held: not still either)
    if (now - busy_at < APP_FREE_MS * 1000) return;
    for (size_t i = 0; i < APPS_N; i++) {
        lv_obj_t *o = *APPS[i].panel;
        if (!o || !APPS[i].freed || panel_showing(o) || panel_moving(o) || o == s_panel || o == s_prev_panel || (APPS[i].busy && APPS[i].busy())) continue;
        app_free(&APPS[i]);
        return;
    }
}
static void panels_tidy(void)
{
    if (s_pd.mode == 2 || s_music_sheet >= 0) return;   // a finger has the open one: its let-go decides
    bool open_moving = panel_moving(s_panel);
    for (size_t i = 0; i < APPS_N; i++) {
        lv_obj_t *o = *APPS[i].panel;
        if (APPS[i].sheet || !panel_showing(o) || pl_may_show(&s_pl, o, open_moving, panel_moving(o))) continue;
        if (o == s_prev_panel) pl_landed(&s_pl);   // (its slide is over: the books agree)
        panel_drop(o, "showing, owned by nothing");
    }
    if (panel_showing(s_apps) && s_panel != s_apps && s_v[SHEET_TRAY] <= 0 && !gp_spring_running(&s_v[SHEET_TRAY]) && !gp_spring_running(s_apps)) {
        use_log("panel: drawer hidden (showing, owned by nothing)");
        app_hidden(s_apps);
        lv_obj_add_flag(s_apps, LV_OBJ_FLAG_HIDDEN);
    }
    // the icons' pixels only while the drawer shows (every way it goes hidden, this one last)
    if (drawer_icons_held() && !panel_showing(s_apps)) drawer_icons_off();
    else if (drawer_icons_held() && s_panel == s_apps) drawer_icons_pump(1.0f);   // (the pal's frames, if they were waited for)
}
// Home's buttons (22 Dec): home is
// the active screen and settled: no app open, under one or still showing, no sheet open or moving, no player over it
bool nav_home_settled(void)
{
    bsp_display_lock(-1);
    bool any = panel_showing(s_apps);
    for (size_t i = 0; i < APPS_N; i++) any = any || (!APPS[i].sheet && panel_showing(*APPS[i].panel));   // (main.c asks watch_active too)
    bool sheet = s_v[SHEET_TRAY] > 0 || s_v[SHEET_CHAT] > 0;
    bool moving = gp_spring_running(&s_v[SHEET_TRAY]) || gp_spring_running(&s_v[SHEET_CHAT]) || s_pd.mode == 2;
    bool settled = pl_home_settled(&s_pl, any, sheet, moving, lv_screen_active() == lv_obj_get_screen(s_home), cam_alert_showing());
    bsp_display_unlock();
    return settled;
}

// ---- every sheet by one rule (sheet_rest.h)
static float tray_at(void) { return s_v[SHEET_TRAY]; }
static float chat_at(void) { return s_v[SHEET_CHAT]; }
static bool sheet_loose(int which) { return s_v[which] > 0 && s_v[which] < 1.0f && !gp_spring_running(&s_v[which]); }
static bool tray_loose(void) { return sheet_loose(SHEET_TRAY); }
static bool chat_loose(void) { return sheet_loose(SHEET_CHAT); }
static void tray_finish(bool open) { settle(SHEET_TRAY, open); }
static void chat_finish(bool open) { settle(SHEET_CHAT, open); }
static float app_at(void)   // once it is let go to shut there is no open one: then where it was last
{
    static float at;
    if (s_panel) at = 1.0f - LV_ABS(lv_obj_get_style_translate_y(s_panel, 0)) / 466.0f;
    return at;
}
static bool app_loose(void) { return panel_showing(s_panel) && lv_obj_get_style_translate_y(s_panel, 0) != 0 && !panel_moving(s_panel); }
static void app_finish(bool open) { if (open) panel_slide(s_panel, 0, false); else panel_leave(466); }
static const sheet_t SHEETS[] = {
    { "drawer", tray_at, tray_loose, tray_finish },
    { "messages", chat_at, chat_loose, chat_finish },
    { "now or alerts", watch_sheet_at, watch_sheet_loose, watch_sheet_finish },
    { "app", app_at, app_loose, app_finish },
};
static void sheets_tick(void)
{
    static int64_t since;
    const int64_t now = esp_timer_get_time() / 1000;
    const bool finger = ui_finger_down();
    const sheet_t *s = sheets_rest(SHEETS, sizeof(SHEETS) / sizeof(SHEETS[0]), finger, now, &since);
    if (!s) return;
    use_log("sheet: %s was left at %d%%, let go", s->name, (int)(s->at() * 100));
    s_drag = DRAG_NONE;   // the drag that had it never heard the lift
    s_music_sheet = -1;
}
bool nav_sheets_moving(void)
{
    if (s_drag == DRAG_TRAY || s_drag == DRAG_CHAT || s_drag == DRAG_NOW || s_pd.mode == 2 || s_music_sheet >= 0 || s_pushing) return true;
    if (gp_spring_running(&s_v[SHEET_TRAY]) || gp_spring_running(&s_v[SHEET_CHAT]) || gp_spring_running(&s_pop) || panel_moving(s_panel) || panel_moving(s_prev_panel)) return true;
    return watch_sheet_moving();
}
bool nav_still(void)
{
    bsp_display_lock(-1);
    const bool still = !ui_finger_down() && !nav_sheets_moving() && !gp_spring_any();
    bsp_display_unlock();
    return still;
}

void nav_tick(void)
{
    bsp_display_lock(-1);
    panels_tidy();
    apps_free();
#if CONFIG_PUFFS_VOICE_NOTES
    vnapp_tick();
#endif
    if (s_panel == s_apps || s_v[SHEET_TRAY] > 0) rec_tile_refresh();
    const app_panel_t *open = app_of(s_panel);   // (nothing open is no app: 28 Dec boot panic)
    if (open && open->tick) open->tick();
    live_tick();
    you_pace_step();   // your words from home, a group at a time (27 Dec)
    const bool chat_due = chat_idle_tick(false), screens_due = screens_idle_tick(false);
    home_picker_tick();
    music_panel_tick();
    sheets_tick();
    bsp_display_unlock();
    if (chat_due || screens_due) nav_on_screen_task(idle_close, NULL);   // it draws a picture: never on this stack
}

void nav_close_extras(void)
{
    bsp_display_lock(-1);
    panel_close_now();
    stop_settle(SHEET_TRAY);
    apply_sheet(SHEET_TRAY, 0);
    bsp_display_unlock();
}

void nav_close_sheets(void)
{
    bsp_display_lock(-1);
    stop_settle(SHEET_TRAY);
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_TRAY, 0);
    apply_sheet(SHEET_CHAT, 0);
    sprites_hold(HOLD_SHEET | HOLD_DRAG | HOLD_CHAT | SPRITES_HOLD_SHEET, false);
    bsp_display_unlock();
}

void nav_home(void)
{
    bsp_display_lock(-1);
    panel_close_now();
    stop_settle(SHEET_TRAY);
    stop_settle(SHEET_CHAT);
    apply_sheet(SHEET_TRAY, 0);
    apply_sheet(SHEET_CHAT, 0);
    sprites_hold(HOLD_SHEET | HOLD_PANEL | HOLD_DRAG | HOLD_COVER | HOLD_CHAT | SPRITES_HOLD_SHEET, false);
    lv_obj_invalidate(lv_screen_active());   // redraw everything: no half-drawn tray left behind
    bsp_display_unlock();
}

bool nav_on_home(void)
{
    bsp_display_lock(-1);
    bool home = !s_panel && s_v[SHEET_TRAY] <= 0 && s_v[SHEET_CHAT] <= 0;
    bsp_display_unlock();
    return home;
}
bool nav_over_drawing(void)
{
    bsp_display_lock(-1);
    bool on = drawing_open() && tw_home_now() && !cam_alert_showing();
    bsp_display_unlock();
    return on;
}
bool nav_talk_base(void) { return nav_on_home() || nav_over_drawing(); }

// ------------------------------------------------------------------ toast

static lv_obj_t *s_toast, *s_toast_label;

static void toast_fade(void *obj, int32_t v) { lv_obj_set_style_opa(obj, (lv_opa_t)v, 0); }

// A short glass pill inside the circle (27 Dec: a failed call's line on home was a full-width grey strip cut off at
// both sides): wrapped at TOAST_TEXT_W, two lines at most (22 px if 26 needs more, then dots). toast_logic.h
void nav_toast(const char *text)
{
    bsp_display_lock(-1);
    if (!s_toast) {
        s_toast = box(lv_layer_top(), LV_SIZE_CONTENT, LV_SIZE_CONTENT, LV_RADIUS_CIRCLE, 0x2C2C2E);
        lv_obj_set_style_bg_opa(s_toast, LV_OPA_90, 0);
        lv_obj_set_style_border_width(s_toast, 1, 0);
        lv_obj_set_style_border_color(s_toast, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_border_opa(s_toast, LV_OPA_20, 0);
        lv_obj_set_style_pad_hor(s_toast, TOAST_PAD_H, 0);
        lv_obj_set_style_pad_ver(s_toast, TOAST_PAD_V, 0);
        s_toast_label = label(s_toast, &inter_regular_26, 0xFFFFFF, "");
        lv_obj_set_style_text_align(s_toast_label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_max_width(s_toast_label, TOAST_TEXT_W, 0);
        lv_label_set_long_mode(s_toast_label, LV_LABEL_LONG_WRAP);
    }
    lv_label_set_long_mode(s_toast_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(s_toast_label, LV_SIZE_CONTENT);
    lv_obj_set_width(s_toast_label, LV_SIZE_CONTENT);
    const lv_font_t *fonts[2] = { &inter_regular_26, &inter_regular_22 };
    for (int i = 0; i < 2; i++) {   // the bigger font if two lines hold it
        lv_obj_set_style_text_font(s_toast_label, fonts[i], 0);
        lv_label_set_text(s_toast_label, text);
        lv_obj_update_layout(s_toast);
        int two = TOAST_LINES * lv_font_get_line_height(fonts[i]);
        if (lv_obj_get_height(s_toast_label) <= two) break;
        if (i == 1) {               // longer still: two lines and dots
            lv_obj_set_width(s_toast_label, TOAST_TEXT_W);
            lv_obj_set_height(s_toast_label, two);
            lv_label_set_long_mode(s_toast_label, LV_LABEL_LONG_DOT);
        }
    }
    lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -TOAST_BOTTOM);
    lv_obj_move_foreground(s_toast);
    lv_anim_delete(s_toast, toast_fade);
    lv_obj_set_style_opa(s_toast, LV_OPA_COVER, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_toast);
    lv_anim_set_exec_cb(&a, toast_fade);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_delay(&a, 2200);           // stays up ~2.2 s, then fades for 0.4 s
    lv_anim_set_duration(&a, 400);
    lv_anim_start(&a);
    bsp_display_unlock();
}

bool nav_tray_open(void) { return s_v[SHEET_TRAY] > 0; }
bool nav_panel_open(void) { return s_panel != NULL || s_v[SHEET_TRAY] > 0 || s_v[SHEET_CHAT] > 0; }
const char *nav_app_name(void) { lv_obj_t *p = s_panel; return p ? panel_name(p) : NULL; }   // ota.c: what a rest close shuts
bool nav_chat_on_top(void) { return s_v[SHEET_CHAT] > 0 && !s_panel && s_v[SHEET_TRAY] <= 0; }   // hw_volume.c: the buttons are volume
