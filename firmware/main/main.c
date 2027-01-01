// main.c: boot, the event loop, and the moods and conversations that tie the modules together.
#include "mem_note.h"
#include "cJSON.h"
#include <ctype.h>
#include <stdlib.h>
// Puffs: a privacy-first keychain recorder with a round screen.
// Board: Waveshare ESP32-S3-Touch-AMOLED-1.75 (-B). See docs/MILESTONES.md.
#include <stdio.h>
#include "esp_heap_caps.h"
#include "perf.h"
#include "esp_system.h"
#include "display/lv_display_private.h"   // FPS label position
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_app_desc.h"
#include "nvs_flash.h"
#include "nvs.h"   // nvs_get_stats
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include <string.h>
#include "esp_attr.h"
#include "app.h"
#include "audio.h"
#include "avatar.h"
#include "sprites.h"
#include "voicechat_logic.h"   // vc_boot_face_mode
#include "freeze_snap.h"
#include "mem_rescue.h"
#include "batlog_tail.h"
#include "board.h"
#include "buttons.h"
#include "hw_volume.h"
#include "power.h"
#include "remind.h"
#include "power_why_logic.h"
#include "wallclock.h"
#include "rest_logic.h"
#include "rest_level.h"
#include "first_room.h"
#include "live_allow.h"
#include "cam_own.h"
#include "voicechat_face.h"   // home's clock at rest
#include "selftest.h"
#include "storage.h"
#include "sync.h"
#include "ota.h"
#include "ota_guard_logic.h"
#include "take_queue.h"
#include "talk.h"
#include "live.h"
#include "owner_guard.h"
#include "ui_fps.h"
#include "live_chat.h"
#include "live_kit.h"
#include "sonos_find.h"
#include "house_notes.h"
#include "home_drawing.h"
#include "gallery.h"
#include "mailcal.h"
#include "mapbox.h"
#include "mycal.h"
#include "month_count.h"
#include "ready_place.h"
#include "mynotes.h"
#include "nest.h"
#include "test.h"
#include "voices.h"
#include "voice_clip.h"
#include "watch.h"
#include "use_log.h"
#include "call_mem.h"
#include "live_rtc.h"
#include "sonos_test.h"
#include "touch_note.h"
#include "touch_sig.h"
#include "iram_trip.h"
#include "plug_logic.h"
#include "dot_nap_logic.h"
#include "batlog_push_logic.h"
#include "screen_pass.h"
#include "haptic_lab.h"
#include "esp_system.h"
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
#include "esp_core_dump.h"
#endif
#include "cam_alert_logic.h"   // CAM_ALERT_MS (a camera wake rests again after it)
#include "cam_alert.h"
#include "bigbuf.h"
#include "draw.h"
#include "camplay.h"
#include "music.h"
#include "mac_status.h"
#include "nav.h"
#include "ui_meas.h"
#include "vnotes.h"
#include "vnotes_app.h"
#include "voicechat.h"
#include "home_mic.h"
#include "ui_status.h"
#include "ui_micro.h"
#include "haptic_lab_logic.h"
#include "motion.h"
#include "haptic.h"
#include "wake.h"
#include "pwrsleep.h"
#include "ble.h"
#include "ble_logic.h"
#include "esp_private/esp_clk.h"
#include <time.h>
#include "fbtrace.h"
#include "lockwatch.h"
#include "flushwatch.h"
#include "esp_debug_helpers.h"
#include "esp_core_dump.h"
#include "ui_card.h"   // perf_gap_bucket
#include "wifi_weak_logic.h"

static const char *TAG = "puffs";
static volatile bool s_speaking_now;   // the pal is answering out loud (for the swipe up)
static bool speaking_now(void) { return s_speaking_now; }
static QueueHandle_t s_events;

void app_post(app_event_type_t type, int arg)
{
    app_event_t ev = { .type = type, .arg = arg };
    if (s_events) xQueueSend(s_events, &ev, 0);
    pwrsleep_light_poke();
}

bool app_get_event(app_event_t *ev, TickType_t wait)
{
    return xQueueReceive(s_events, ev, wait) == pdTRUE;
}

#define REST_SLEEP_PCT 10  // on battery, resting at or below this deep-sleeps (19 Dec: 10 %, was 5)
#define WAKE_LOW_PCT 10   // at or below: no wake word on battery, deep sleep as before
static bool wake_on_battery(int pct) { return MILESTONE >= 5 && wake_enabled() && !(pct >= 0 && pct <= WAKE_LOW_PCT); }
#if CONFIG_PUFFS_WAKE_WORD
#define WAKE_PLUGGED_ONLY  CONFIG_PUFFS_WAKE_PLUGGED_IN_ONLY
#define WAKE_END_SILENCE   CONFIG_PUFFS_WAKE_END_SILENCE_MS
#define WAKE_NO_SPEECH     CONFIG_PUFFS_WAKE_NO_SPEECH_MS
#else
#define WAKE_PLUGGED_ONLY  1
#define WAKE_END_SILENCE   900
#define WAKE_NO_SPEECH     5000
#endif
#define WAKE_MAX_MS        (1000 * 58)   // long dictation (11 Dec: an email cut off at 15 s); the question buffer holds 60 s
// how long a follow-up turn waits for you to start talking (was 2.5 s: every
// window on 9 Dec closed with no voice in it, people start later than that)
// Live conversation (16 Dec, from Meta's gadget SDK's live calls): after each answer the mic
// stays open this long for your next turn, so it carries on like a call until you go quiet (4.5 s before).
// A BOOT press while it listens hangs up.
#define FOLLOWUP_MS        (CONFIG_PUFFS_CONVERSATION_SEC * 1000)
#define DRAFT_FOLLOWUP_MS  30000   // an email draft in Messages: time to read it and say changes (11 Dec)
static bool s_draft_turn;   // the last reply showed an email draft
// A BOOT press that ends listening ends the conversation: no follow-up listening
// (Messages or home) until the next press or wake word (11 Dec: a press to
// stop sent the silence, the empty turn came back, and the chat chimed and listened again)
static bool s_boot_ended;
static int64_t s_draft_until;   // ...and its 30 s to answer holds even if listening restarts (11 Dec)

#if CONFIG_PUFFS_BATTERY_DEEP_SLEEP
#define DEEP_SLEEP_AFTER_DOZE_MS  (CONFIG_PUFFS_DEEP_SLEEP_AFTER_DOZE_SEC * 1000)
#define MOTION_WAKE_GRACE_MS      (CONFIG_PUFFS_MOTION_WAKE_GRACE_SEC * 1000)
#else
#define DEEP_SLEEP_AFTER_DOZE_MS  0
#define MOTION_WAKE_GRACE_MS      0
#endif

#ifdef CONFIG_PUFFS_SYNC_ONLY_WHEN_CHARGING
static const bool WIFI_ONLY_WHEN_CHARGING = true;
#else
static const bool WIFI_ONLY_WHEN_CHARGING = false;
#endif

// the LVGL task's least free stack so far, in bytes (0 before the task exists)
static unsigned lvgl_stack_left(void)
{
    TaskHandle_t h = xTaskGetHandle("lvgl");
    return h ? (unsigned)uxTaskGetStackHighWaterMark(h) : 0;
}
// LVGL's draw thread (LV_OS_FREERTOS): the drawing itself runs on its stack
static unsigned swdraw_stack_left(void)
{
    static TaskHandle_t h;
    if (!h) h = xTaskGetHandle("swdraw");
    return h ? (unsigned)uxTaskGetStackHighWaterMark(h) : 0;
}
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
// The falling two notes ("beep boop"): the conversation is over. Once per
// ending, however many paths notice it (audio_chime is silent in Incognito).
// Only after listening actually started (wake word, side button or a
// follow-up): opening the chat and swiping it away, or swiping up on home with
// nothing going on, closes silently (10 Dec).
static int64_t s_end_chime_at;
static bool s_listened;
static void listening_began(void) { s_listened = true; }
static void end_chime(void)
{
    if (!s_listened) { ESP_LOGI("puffs", "end chime skipped: nothing was listened to"); return; }
    s_listened = false;
    if (now_ms() - s_end_chime_at < 800) return;
    s_end_chime_at = now_ms();
    audio_chime(false);
}

// ----------------------------------------------------------------- screen

// awake -> (idle CONFIG_PUFFS_SCREEN_TIMEOUT_SEC) -> dozing: home's clock alone, dim -> on battery (REST_CLOCK_SEC, less
// at night) -> off (rest_logic.h). A tap, a button, raising it or shaking it wakes it up.
static enum { SCREEN_AWAKE, SCREEN_DOZING, SCREEN_OFF } s_screen = SCREEN_AWAKE;
static int64_t s_last_activity;
// how long since someone pressed, tapped, raised or talked (mac_status polls slower when idle)
int64_t app_idle_ms(void) { return esp_timer_get_time() / 1000 - s_last_activity; }

#define WAKE_ANIM_MS 2600   // one pass of the sprite sheet's "wake" row
static bool s_first_wake = true;
static bool s_just_woke = true;   // show the status line once after waking (and at boot)

// Main-loop stall finder: the loop runs every ~100 ms; if it hasn't come
// round in 2 s, say which step it's in (once per stall).
static volatile const char *s_stage = "start";
static volatile int64_t s_loop_at;
// ... and which step used the most of this task's stack so far, told as it falls (29 Dec: 1,032 bytes left, and the tick couldn't say
// by whom). The loop is slow: a look a step costs nothing seen
static void stack_low(const char *was)
{
    static unsigned told = 2100;
    const unsigned left = uxTaskGetStackHighWaterMark(NULL);
    if (left + 64 > told) return;
    told = left;
    use_log("main stack: %u bytes left at the least, in %s%s", left, was, left < 600 ? ": TOO LITTLE" : "");
}
#define STAGE(n) (stack_low((const char *)s_stage), s_stage = (n))
// A real freeze (20 s with the loop stuck, 9 Dec: it froze in the Pals list on
// battery and only a replug brought it back) restarts it, and the next boot
// writes where it was stuck into events.log.
#define FREEZE_RESTART_US 20000000
static RTC_NOINIT_ATTR char s_froze_in[24];
static RTC_NOINIT_ATTR uint32_t s_froze_magic, s_froze_ms;
static RTC_NOINIT_ATTR char s_froze_holder[16];         // the display lock's holder then ("" none of ours)
static RTC_NOINIT_ATTR uint32_t s_froze_held_ms, s_froze_pc;
// Freeze restarts in a row (23 Dec: a card that stopped answering mid-face froze the loop every 30 s, before
// Wi-Fi, and Puffs never came back): after one, the face goes back to the built-in set; after two, no face from the
// card at all (the drawn critter), so Wi-Fi, the Mac and updates come up and the loop is broken
static RTC_NOINIT_ATTR uint32_t s_froze_streak;
static volatile uint32_t s_frames_total;   // every render that drew something, never reset
static void freeze_event(const char *line) { storage_event("%s", line); }
static void stall_check(void *arg)
{
    static int64_t reported;
    static uint32_t frames_at;   // frames drawn when the loop last came round
    static int64_t frames_for;
    int64_t at = s_loop_at, now = esp_timer_get_time();
    if (frames_for != at) { frames_for = at; frames_at = s_frames_total; }
    if (at && now - at > 2000000 && reported != at) {
        reported = at;
        ESP_EARLY_LOGW(TAG, "main loop stalled %d ms in '%s'", (int)((now - at) / 1000), (const char *)s_stage);
    }
    if (at && now - at > FREEZE_RESTART_US) {
        strlcpy(s_froze_in, (const char *)s_stage, sizeof(s_froze_in));
        s_froze_ms = (uint32_t)((now - at) / 1000);
        {   // who had the display lock (the main loop waits on it: lockwatch.h)
            uint32_t ms = 0;
            uintptr_t pc = 0;
            lockwatch_get(s_froze_holder, sizeof(s_froze_holder), &ms, &pc);
            s_froze_held_ms = ms;
            s_froze_pc = (uint32_t)pc;
        }
        s_froze_magic = 0xF20CE;
        ESP_EARLY_LOGE(TAG, "frozen %d s in '%s': restarting; display lock: '%s' for %u ms from 0x%08x",
                       (int)((now - at) / 1000000), s_froze_in, s_froze_holder, (unsigned)s_froze_held_ms, (unsigned)s_froze_pc);
        // many frames = the screen was alive and the loop was kept from the lock; 0 = LVGL itself stuck
        ESP_EARLY_LOGE(TAG, "LVGL drew %u frames while the loop was stuck", (unsigned)(s_frames_total - frames_at));
        freeze_snap_take(s_frames_total - frames_at);   // each task's state and where it was, for events.log next boot
        esp_backtrace_print_all_tasks(16);   // every task's stack on serial (decode with addr2line)
        esp_restart();
    }
}

// deep sleep after a long rest on battery: PUFFS_BATTERY_DEEP_SLEEP, off since 9 Dec, and off for
// the battery test too (17 Dec)
#define REST_DEEP_SLEEP (DEEP_SLEEP_AFTER_DOZE_MS > 0)
static bool s_dot_light;   // the dot by day: Wi-Fi on lightly (dot_nap_logic.h)
#define CAM_CHECK_MS (5 * 60 * 1000)   // resting with Wi-Fi off: how often it asks for camera alerts
#define NIGHT_CHECK_MS (60 * 60 * 1000)   // ...in quiet hours: once an hour, battery.log and a waiting build only
#define CAM_WINDOW_MS 20000            // ...and the most Wi-Fi stays up for it; it goes off as soon as
                                       // the check is over (19 Dec: option 2, was 25 s every time)
#ifdef CONFIG_PUFFS_REST_WIFI_OFF
#define REST_WIFI_OFF 1
#else
#define REST_WIFI_OFF 0
#endif
static int s_panel = -1;   // the panel's level last set, 0..255 (-1: not known)
static const char *screen_stage(void);
static void batlog(const char *what);
static int64_t s_rest_req;   // a PWR press asked for rest (0 = no); it comes once nothing is busy
static bool s_on_battery, s_power_known;
static int64_t s_time_at;   // when the time came on (rest_off_due)
static int64_t s_woke_at;   // when the screen last came on (rest_ours)
#define REST_BOOT 0x2E57B007
static RTC_NOINIT_ATTR uint32_t s_rest_boot;   // REST_BOOT: an install restarted it while it rested
bool app_screen_dark(void) { return s_screen == SCREEN_OFF; }
bool app_screen_awake(void) { return s_screen == SCREEN_AWAKE; }
bool app_on_battery(void) { return s_on_battery; }
// A camera alert woke it from fully off: once it rests again untouched, straight back to off, not the time (18 Dec: back to whichever it was in)
#define NO_CAM INT64_MIN   // (just after a start the times go below 0: 30 Dec, an alert 16 s after one)
static int64_t s_cam_off_activity = NO_CAM;
// ...and from the time back to the time, its wait carried on (30 Dec). Until someone touches it only the alert is there: nothing
// is opened or made behind it (Music as home, Now's pictures, the pal's hello)
static int s_cam_from;            // SCREEN_OFF or SCREEN_DOZING, while s_cam_off_activity says so
static int64_t s_cam_time_at;     // when that time had come on
static bool s_cam_hello;          // what a wake opens, owed until someone's there
bool app_alert_only(void) { return s_screen == SCREEN_AWAKE && s_cam_off_activity == s_last_activity; }

// The screen code waits for the display lock. A freeze on battery (11 Dec,
// 20 s stuck in 'screen'; and 9 Dec) left no clue which side held it. Wait the
// same way, but after 2 s write down that the lock was busy and whether LVGL was
// still drawing (busy = contention; not drawing = the LVGL side stuck), so the
// card's events.log says over Wi-Fi what the USB log would have.
// It gives up after 2 s and the step is tried again on the next pass, so the loop
// (buttons, Wi-Fi, the mic) keeps going; only if the lock stays busy 20 s in a row
// does it restart, as the freeze guard would, saying why.
static int s_lock_misses;
static bool screen_lock(const char *where)
{
    STAGE("screen:lock");
    uint32_t drawn0 = s_frames_total;
    bool ok = bsp_display_lock(2000) == ESP_OK;
    STAGE("screen");
    if (ok) { s_lock_misses = 0; return true; }
    char who[64];
    lockwatch_describe(who, sizeof(who));
    storage_event("screen: display lock busy 2 s at %s; LVGL drew %u frames meanwhile; held by %s",
                  where, (unsigned)(s_frames_total - drawn0), who);
    if (++s_lock_misses >= 10) {
        storage_event("screen: display lock busy 20 s: restarting");
        esp_restart();
    }
    s_loop_at = esp_timer_get_time();   // waiting on purpose, not frozen
    return false;
}

// Off: the picture goes black, and a second later, with that black in its memory, the panel powers down.
#define REST_BLACK_MS 1000   // the black frame is on the panel by then
static bool s_panel_off;
static int64_t s_black_at;
#define DARK_FROM_MIN (22 * 60 + 30)
#define DARK_TO_MIN   (7 * 60)
static bool rest_dark_at(bool on_battery, bool clock_ok, int hour, int min)
{
    int m = hour * 60 + min;
    return on_battery && clock_ok && (m >= DARK_FROM_MIN || m < DARK_TO_MIN);
}
static bool rest_dark(void)   // 10:30 PM to 7 AM on battery: the time stays 3 minutes, not 10
{
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    return rest_dark_at(s_on_battery, t > 1700000000, lt.tm_hour, lt.tm_min);
}
static void panel_power_on(void)   // display lock held, before anything is shown
{
    if (!s_panel_off) return;
    board_display_unsleep();
    s_panel_off = false;
    char l[48];
    snprintf(l, sizeof(l), "panel on, %d mV", power_read().battery_mv);
    batlog(l);
}
// The panel's way up as it wakes (rest_logic.h): from off the time is drawn first, dim; then the cover goes and the panel
// brightens to the slider while the face comes in. On LVGL's own task, a step a turn
static lv_timer_t *s_ramp;
static int64_t s_ramp_at;
static int s_ramp_from = -1;      // back from a fade that was stopped: the level it had got to (-1: from the time's own)
static rest_fade_t s_ramp_fade;   // ... and home's picture
static bool s_ramp_time;   // still waiting for the time's own picture
static void ramp_stop(void) { if (s_ramp) { lv_timer_delete(s_ramp); s_ramp = NULL; } }
#define PANEL_OF(pct) ((pct) * 255 / 100)   // (as the BSP turns the slider's percents)
static void panel_level(int level) { if (level != s_panel) { s_panel = level; board_display_level(level); } }
static void panel_pct(int pct) { panel_level(PANEL_OF(pct)); }
static int rest_pct(void)   // the time's own level (rest_level.h): day or night, worked out once a minute (rest_logic.h)
{
    static bool light;
    static int day = -1;
    static int64_t minute = -1;
    const int64_t now = time(NULL);
    if (now / 60 == minute) return rest_level_pct(light);
    minute = now / 60;
    static wx_place_t at;
    const bool placed = live_kit_place(&at);
    light = rest_by_day(placed, at.lat, at.lon, now);
    const int pct = rest_level_pct(light);
    struct tm tm;
    const time_t n = (time_t)now;
    localtime_r(&n, &tm);
    if (placed && now > 1700000000 && day != tm.tm_yday) {   // once a day in the log: the two times
        day = tm.tm_yday;
        int64_t up, down;
        if (rest_sun_times(at.lat, at.lon, now, &up, &down)) {
            char l[64], a[12], b[12];
            time_t u = (time_t)up, d = (time_t)down;
            localtime_r(&u, &tm); strftime(a, sizeof(a), "%H:%M", &tm);
            localtime_r(&d, &tm); strftime(b, sizeof(b), "%H:%M", &tm);
            snprintf(l, sizeof(l), "rest: sun up %s, down %s, panel %d%%", a, b, pct);
            batlog(l);
        }
    }
    return pct;
}
static int s_glide_from, s_glide_to;
static void glide_cb(lv_timer_t *t)
{
    (void)t;
    const int64_t ms = now_ms() - s_ramp_at;
    panel_level((int)(rest_fade_even(s_glide_from, s_glide_to, (float)ms / REST_GLIDE_MS) + .5f));
    if (ms >= REST_GLIDE_MS) ramp_stop();
}
static void rest_level_tick(void)   // sunrise, sunset or a new level while the time shows: over to it. No wake, no touch
{
    if (s_screen != SCREEN_DOZING || s_ramp || PANEL_OF(rest_pct()) == s_panel) return;
    pwrsleep_light(false);   // no panel command from a sleeping chip
    if (!screen_lock("level")) return;
    s_glide_from = s_panel;
    s_glide_to = PANEL_OF(rest_pct());
    s_ramp_at = now_ms();
    s_ramp = lv_timer_create(glide_cb, REST_FADE_TICK_MS, NULL);   // (whatever comes next stops it: ramp_stop)
    bsp_display_unlock();
}
static void rest_level_keep(void)   // a new level (or first room, first_room.h), written once nothing moves (a flash write holds up drawing); in any stage
{
    if ((!rest_level_saving() && !first_room_due()) || s_ramp || app_screen_fading() || (s_screen == SCREEN_AWAKE && !nav_still())) return;
    pwrsleep_light(false);          // LVGL's task stands still in it; it stays out of it till that's done
    if (!screen_lock("level kept")) return;
    rest_level_save();
    first_room_save();
    bsp_display_unlock();
}
static void ramp_cb(lv_timer_t *t)
{
    (void)t;
    int64_t ms = now_ms() - s_ramp_at;
    if (s_ramp_time) {
        if (!vcface_rest_drawn() && ms < 150) return;
        s_ramp_time = false;
        panel_pct(rest_pct());
        avatar_rest(0);
        s_ramp_at = now_ms();
        return;
    }
    panel_level(rest_ramp_pct(s_ramp_from >= 0 ? s_ramp_from : PANEL_OF(rest_pct()), PANEL_OF(nav_brightness()), ms));
    if (s_ramp_from >= 0) avatar_rest_fade(rest_fade_back(s_ramp_fade, (float)ms / WAKE_RAMP_MS));
    if (ms >= WAKE_RAMP_MS) ramp_stop();
}
static void ramp_start(bool from_off)   // display lock held
{
    ramp_stop();
    s_ramp_from = -1;
    s_ramp_time = from_off && vcface_clock_ready();
    if (s_ramp_time) avatar_rest(1);
    else avatar_rest(0);
    s_ramp_at = now_ms();
    s_ramp = lv_timer_create(ramp_cb, 10, NULL);
}

// The way to the time (rest_fade.h). The screen counts as awake till it's over, so a touch does what it always does, and the
// chip's light sleep, Wi-Fi's slower ways and the held face all wait for the end. A step is one panel command on LVGL's task.
// What the rest changes under the dark (home put back, its clock alone) is the main loop's, and the fade stands still for it.
static struct {
    lv_timer_t *t;
    int64_t at, last;
    int ms, from, steps, longest;
    bool home;                 // home darkens round its clock; else the app goes dark first, by the panel alone
    bool put_home;             // an idle rest leaves the app, the button's doesn't
    volatile bool dark, over, touched;   // for the main loop
    int64_t clock_at;          // an app's: home's clock was put there (0: not yet), the panel still at 0
    int64_t time_at;           // the time counts on from here (an alert came over it), 0: from now
    rest_fade_t now;
} s_fade;
bool app_screen_fading(void) { return s_fade.t; }
static void fade_drop(void) { if (s_fade.t) { lv_timer_delete(s_fade.t); s_fade.t = NULL; } }
static void fade_back(void)   // display lock held: up again from where it is
{
    ui_meas_took_t none;
    ui_meas_take("sleep fade", &none);
    fade_drop();
    ramp_stop();
    avatar_rest(0);   // (an app's, past the dark: from the clock alone, as from the time)
    s_ramp_time = false;
    s_ramp_from = s_panel;
    s_ramp_fade = s_fade.now;
    s_ramp_at = now_ms();
    s_ramp = lv_timer_create(ramp_cb, 10, NULL);
}
static void fade_note(void)
{
    ui_meas_took_t m;
    if (!ui_meas_take("sleep fade", &m)) m = (ui_meas_took_t){ 0 };
    use_log("sleep fade: %d brightness steps, longest %d ms; %d pictures, draw %d ms each", s_fade.steps, s_fade.longest,
            m.frames, m.frames ? m.draw_ms / m.frames : 0);
}
static float fade_step(int64_t now)   // the panel's next level; how far it is, 0..1
{
    const int step = (int)(now - s_fade.last), half = (int)(REST_FADE_DARK * REST_FADE_MS), was = s_fade.ms;
    s_fade.last = now;
    s_fade.ms += step;
    if (!s_fade.home && was < half && s_fade.ms >= half) { s_fade.ms = half; s_fade.dark = true; }
    s_fade.steps++;
    if (step > s_fade.longest) s_fade.longest = step;
    const float x = (float)s_fade.ms / REST_FADE_MS;
    panel_level(rest_fade_level(s_fade.home, s_fade.from, PANEL_OF(rest_pct()), x));
    return x;
}
// While a picture of home's is drawn the timer can't run (some 10 ms, and up to 17 more held for the panel's scan): a step that
// is due goes out between two strips. The strip's own window commands wait there for the one before it as well: nothing waits more
static void fade_strip_cb(lv_event_t *e)
{
    (void)e;
    if (!s_fade.t || !s_fade.home || s_fade.over) return;
    const int64_t now = now_ms();
    if (now - s_fade.last >= REST_FADE_TICK_MS) fade_step(now);
}
static void fade_cb(lv_timer_t *t)
{
    (void)t;
    const int64_t now = now_ms();
    if ((int64_t)lv_display_get_inactive_time(NULL) + 20 < now - s_fade.at) { s_fade.touched = true; fade_back(); return; }
    if (s_fade.over || s_fade.dark || (s_fade.clock_at && !vcface_rest_drawn() && now - s_fade.clock_at < 150)) {
        s_fade.last = now;   // it stands still: the panel comes up on home's clock, not on what was there
        return;
    }
    const float x = fade_step(now);
    if (s_fade.home) avatar_rest_fade(s_fade.now = rest_fade_at(x));
    if (x >= 1) { s_fade.over = true; fade_note(); }
}
static bool fade_start(bool put_home, int64_t time_at)   // false: no time to show, or the lock was busy
{
    const bool home = nav_home_settled() && !watch_active();
    if (!screen_lock("fade")) return false;
    const bool clock = vcface_clock_ready();
    if (clock) {
        ramp_stop();
        fade_drop();
        avatar_rest_fade((rest_fade_t){ 0 });   // (a way back that wasn't over)
        s_panel = PANEL_OF(nav_brightness());   // (the slider sets the panel itself)
        const int64_t now = now_ms();
        s_fade = (typeof(s_fade)){ .at = now, .last = now, .from = s_panel, .home = home, .put_home = put_home, .time_at = time_at };
        s_fade.t = lv_timer_create(fade_cb, REST_FADE_TICK_MS, NULL);
        static bool strips;
        if (!strips) { lv_display_add_event_cb(lv_display_get_default(), fade_strip_cb, LV_EVENT_FLUSH_START, NULL); strips = true; }
        ui_meas_begin("sleep fade");
    }
    bsp_display_unlock();
    return clock;
}

static void screen_off(const char *why)   // black now; rest_tick powers the panel down
{
    if (!screen_lock("off")) return;   // next pass tries again
    ramp_stop();
    fade_drop();
    avatar_rest(3);
    s_panel = -1;   // (the slider sets the panel itself)
    panel_pct(0);
    s_black_at = now_ms();
    bsp_display_unlock();
    s_screen = SCREEN_OFF;
    batlog(why);
}
static void screen_doze(void);
static void rest_plugged(void)   // off on the charger (plugged in, an update's restart at night): the time, once there is one
{
    if (!screen_lock("plugged")) return;
    bool clock = vcface_clock_ready();
    bsp_display_unlock();
    if (clock) screen_doze();
}
static void rest_tick(void)   // each pass while off
{
    rest_level_tick();
    rest_level_keep();
    if (s_screen != SCREEN_OFF) return;
    if (!avatar_rest_stage() && !s_ramp) {   // started dark: nothing plays unseen, and the panel powers down as from the time
        if (!screen_lock("dark start")) return;
        avatar_rest(3);
        s_black_at = now_ms();
        bsp_display_unlock();
    }
    if (rest_time_back(s_power_known, s_on_battery, true)) { rest_plugged(); if (s_screen != SCREEN_OFF) return; }   // on the charger the time stays
    if (avatar_rest_stage() == 3 && !s_panel_off && now_ms() - s_black_at > REST_BLACK_MS) {
        char l[48];
        snprintf(l, sizeof(l), "panel off, %d mV", power_read().battery_mv);
        if (!screen_lock("panel off")) return;
        board_display_sleep();
        s_panel_off = true;
        bsp_display_unlock();
        batlog(l);
    }
}

static void screen_wake(void)
{
    s_last_activity = now_ms();
    if (s_screen != SCREEN_AWAKE) {
        s_just_woke = true;
        s_woke_at = now_ms();
        ESP_LOGI(TAG, "screen: awake");
    }
    // Panel commands share the QSPI bus with frame transfers: send them under
    // the display lock, or a command lands mid-frame and leaves a torn band.
    if (s_screen != SCREEN_AWAKE && !screen_lock("wake")) return;   // next pass tries again
    if (s_screen != SCREEN_AWAKE) panel_power_on();
    if (s_screen != SCREEN_AWAKE) {
        board_display_idle(false);   // back to full color
        avatar_set_low_color(false);
        nav_bright_wake();
        ramp_start(s_screen == SCREEN_OFF);   // the cover comes off and the panel comes up
        lv_obj_invalidate(lv_screen_active());
        bsp_display_unlock();
        batlog("wake");
        touch_note_woke();
    }
    if (s_fade.t && screen_lock("fade back")) {   // on its way there: back up
        if (s_fade.t) fade_back();
        bsp_display_unlock();
    }
    s_screen = SCREEN_AWAKE;
}


// After you let go of BOOT the pal works on its laptop with "One sec" for at
// least this long, even if the answer is quicker, so the steps read clearly
// (9 Dec): talking to the pal, it thinking, then Messages.
#define TALK_MIN_THINK_MS 1800

// The touch line brought the chip up while the screen rested: that wakes it, whether or not the finger is still there to be read.
// Each one in the log with where it came from, and whether a finger was read after it (several without: the line pulses by itself)
static int64_t s_line_at;
static const char *s_line_from;
static void line_woke(void)
{
    if (s_screen == SCREEN_AWAKE) return;
    s_line_from = screen_stage();
    s_line_at = now_ms();
    owner_mark("touch line");
    ui_fps_eat();
    screen_wake();
}
static void line_note(void)
{
    static int64_t none[3];
    static int n;
    if (!s_line_at || now_ms() - s_line_at < 600) return;
    char l[96];
    const int64_t read = ui_fps_real_press_at() / 1000 - s_line_at;
    if (read >= 0) snprintf(l, sizeof(l), "touch line: woke from %s, a finger read after %d ms", s_line_from, (int)read);
    else {
        const bool often = none[n % 3] && s_line_at - none[n % 3] < 300000;   // the third before this one
        none[n++ % 3] = s_line_at;
        snprintf(l, sizeof(l), "touch line: woke from %s, already lifted%s", s_line_from, often ? ", 4 or more in 5 min" : "");
    }
    batlog(l);
    s_line_at = 0;
}

static void screen_doze(void)   // home's clock alone (rest_logic.h)
{
    watch_rest_close();   // an open Alerts closes as the screen rests
    if (!screen_lock("doze")) return;
    if (!vcface_clock_ready()) {   // no time to show: straight to off
        bsp_display_unlock();
        if (s_screen != SCREEN_OFF) screen_off("rest: off, no clock");
        return;
    }
    // the brightness someone used is learned, and written once nothing moves any more: the fade is over (a flash write holds
    // up drawing). The tap that woke it came just before
    if (s_screen == SCREEN_AWAKE) nav_bright_rest(owner_last_ms(NULL) >= s_woke_at - 2000);
    panel_power_on();
    ramp_stop();
    fade_drop();
    avatar_rest(1);
    s_panel = -1;   // (the slider sets the panel itself)
    panel_pct(rest_pct());
#if CONFIG_PUFFS_DOZE_8_COLOR
    if (board_display_idle(true) == ESP_OK) avatar_set_low_color(true);   // 8 colors, lower power
#endif
    lv_obj_invalidate(lv_screen_active());   // repaint every pixel: nothing old stays behind
    bsp_display_unlock();
    s_screen = SCREEN_DOZING;
    s_time_at = now_ms();
    batlog("rest: time");
}
static void screen_rest_now(void)   // PWR: the time, and off after its wait
{
    if (!fade_start(false, 0)) screen_doze();
    s_rest_req = 0;
}

// What a rest leaves behind the dark: home, or with Sonos playing Music's Now playing; an open chat stays
static void rest_put(bool home)
{
    watch_rest_close();
    if (home && !music_doze() && !nav_chat_open()) nav_home();
}
static void fade_pass(void)   // the main loop's part of it
{
    s_rest_req = 0;   // (asked again while it goes: it's on its way)
    if (s_fade.dark) {   // an app's, the panel at 0: home put back, and its clock alone, before the panel comes up again
        rest_put(s_fade.put_home);
        if (!screen_lock("fade dark")) return;   // next pass tries again
        if (s_fade.t) { avatar_rest(1); s_fade.clock_at = now_ms(); s_fade.dark = false; }   // (not if a touch stopped it meanwhile)
        bsp_display_unlock();
    }
    if (!s_fade.over) return;
    if (s_fade.home) rest_put(s_fade.put_home);
    screen_doze();
    if (s_fade.time_at && s_screen == SCREEN_DOZING) s_time_at = s_fade.time_at;
}

static void screen_maybe_sleep(bool busy)
{
    if (s_fade.touched) { s_fade.touched = false; screen_wake(); }
    if (s_rest_req && now_ms() - s_rest_req > 30000) s_rest_req = 0;   // a turn that never went quiet: forget it
    if (s_rest_req && !busy && !s_fade.t && s_screen == SCREEN_AWAKE) { screen_rest_now(); return; }
    if (CONFIG_PUFFS_SCREEN_TIMEOUT_SEC == 0 || busy) {
        if (busy) screen_wake();
        return;
    }
    if (live_busy()) { screen_wake(); return; }   // a live call: its screen stays on till it ends
    if (draw_busy()) { screen_wake(); return; }   // a drawing on its way: the screen (and so Wi-Fi) stays up till it lands
    if (s_fade.t) { fade_pass(); return; }
    if (s_screen == SCREEN_AWAKE && camplay_holds_awake()) {   // a camera clip playing keeps the screen on, to 3 s after
        // it ends (18 Dec)
        int64_t hold = now_ms() - (int64_t)CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000 + 3000;
        if (s_last_activity < hold) {
            if (s_cam_off_activity == s_last_activity) s_cam_off_activity = hold;   // still back to off after
            s_last_activity = hold;
        }
    }
    int64_t idle = now_ms() - s_last_activity, step = use_log_test_ms();
    bool ours = s_screen == SCREEN_AWAKE && rest_ours(s_on_battery, s_woke_at, owner_last_ms(NULL), step);
    if (s_screen == SCREEN_AWAKE && (idle > CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000 || (ours && idle > REST_OURS_SEC * 1000 && now_ms() - step > REST_OURS_SEC * 1000))) {
        // doze on the home screen; an open chat stays (10 Dec); with Sonos playing, home is
        // Music's Now playing, so everything goes back there and it dozes on it (11 Dec)
        bool cam = app_alert_only(), cam_off = cam && s_cam_from == SCREEN_OFF;   // woke for a camera, untouched: as it was
        s_cam_off_activity = NO_CAM;
        s_cam_hello = false;
        // (under a camera's alert it is as the last rest left it)
        if ((cam_off || ours) && s_on_battery) {
            rest_put(!cam);
            screen_off(ours ? "rest: off, only a remote step" : "rest: off, as before the camera");
            return;
        }
        const int64_t since = cam && s_cam_from == SCREEN_DOZING ? s_cam_time_at : 0;
        if (fade_start(!cam, since)) return;
        rest_put(!cam);   // no time to show yet: as it is
        screen_doze();
        if (since && s_screen == SCREEN_DOZING) s_time_at = since;
    } else if (s_screen == SCREEN_DOZING && rest_off_due(s_on_battery, true, rest_dark(), now_ms() - s_time_at)) {
        screen_off("rest: off");
    }
}

// ------------------------------------------------------------- battery.log
// Battery test (17 Dec): a line a minute from the 2 s power read, and every
// wake and rest as it happens, kept in memory and written to the card every 5 minutes (and
// before deep sleep or power off). tools/battery_report.py turns it into % per hour per stage.

static const char *screen_stage(void)
{
    return s_screen == SCREEN_AWAKE ? "awake" : s_screen == SCREEN_DOZING ? "time" : "off";
}

#define BATLOG_CAP 6144
// the last lines over a freeze restart, in RTC memory (batlog_tail.h): no card writes for it
static RTC_NOINIT_ATTR char s_tail[BATLOG_TAIL_CAP];
static RTC_NOINIT_ATTR uint32_t s_tail_at, s_tail_magic;
#define TAIL_MAGIC 0x7A11F00Du
static char *s_batlog;     // PSRAM
static int s_batlog_n;
static int64_t s_batlog_flushed;

// ...and to the Mac at the keychain's own check-ins (batlog_push_logic.h): what goes to the card waits in
// s_push until the bridge has it; one small post at a time on its own PSRAM-stack task, never the loop's.
// One task for good, woken for each post: a new one every 2 minutes was never given back (vTaskDelete on a WithCaps task
// leaks it), 4 KB of PSRAM and ~400 bytes of internal RAM each: 13 KB of internal an hour on the dock (19-20 Dec)
static char *s_push;              // PSRAM, BATLOG_PUSH_CAP
static int s_push_n;
static volatile int s_push_sent;  // bytes the bridge took (the task sets it, the loop drops them)
static volatile bool s_push_busy;
static int s_push_skipped;      // lines not pushed (a post was out and they didn't fit): said once in again
static volatile bool s_push_ok;   // the last post was taken (a bridge that's away is asked every 2 minutes only)
static volatile int s_push_oks;   // posts the bridge took, since boot (the night's check ends on one)
static char *volatile s_push_body;   // the post to send, set before the wake
static TaskHandle_t s_push_task;
static void push_task(void *arg)
{
    for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    char *body = s_push_body;
    if (!body) continue;
    s_push_body = NULL;
    char out[32];
    int n = (int)strlen(body);
    s_push_ok = watch_post("/batlog", body, out, sizeof(out), 4000) >= 0 && !strncmp(out, "ok", 2);
    if (s_push_ok) {
        s_push_sent = n;
        s_push_oks++;
        if (!strncmp(out, "ok selftest ", 12)) screen_pass_set_rounds(atoi(out + 12));   // a soak: N rounds
        if (!strncmp(out, "ok selftest", 11)) screen_pass_arm();   // the Mac asked for a screen pass (screen_pass.c)
        if (!strncmp(out, "ok force ", 9)) tsig_rule_take(out + 9);   // Force's rule, fitted on the Mac to the presses it was told
        if (!strncmp(out, "ok bench", 8)) music_bench_arm();   // the bench build's Music swipe bench (music.c)
    }
    heap_caps_free(body);
    s_push_busy = false;
    }
}
static void batlog_push(void)   // main loop, Wi-Fi up
{
    if (s_push_sent) { s_push_n = batlog_push_drop(s_push, s_push_n, s_push_sent); s_push_sent = 0; }
    if (s_push_busy || !s_push || !s_push_n) return;
    if (!s_push_task && xTaskCreatePinnedToCoreWithCaps(push_task, "batlog_push", 4096, NULL, 2, &s_push_task, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_push_task = NULL;   // again at the next push
        return;
    }
    char *body = heap_caps_malloc(s_push_n + 1, MALLOC_CAP_SPIRAM);
    if (!body) return;
    memcpy(body, s_push, s_push_n + 1);
    s_push_busy = true;
    s_push_body = body;
    xTaskNotifyGive(s_push_task);
}

static void batlog_flush(void)
{
    s_batlog_flushed = now_ms();
    if (!s_batlog || !s_batlog_n) return;
    storage_append("battery.log", s_batlog);
    if (!s_push) s_push = heap_caps_malloc(BATLOG_PUSH_CAP, MALLOC_CAP_SPIRAM);
    // (while a post is out only if nothing old has to go: the bridge's count is from the front)
    if (s_push) {
        bool busy = s_push_busy;   // read before the sent count: the task sets that count, then clears busy
        int sent = s_push_sent;
        s_push_sent = 0;
        int skipped0 = s_push_skipped;
        s_push_n = batlog_push_flush(s_push, s_push_n, BATLOG_PUSH_CAP, s_batlog, sent, busy, &s_push_skipped);
        if (s_push_skipped == skipped0 && s_push_skipped) {   // in again: say how many the Mac's copy is missing
            char b[96];
            snprintf(b, sizeof(b), "batlog push: %d lines left out here, no room (the card has them)\n", s_push_skipped);
            s_push_n = batlog_push_add(s_push, s_push_n, BATLOG_PUSH_CAP, b);
            s_push_skipped = 0;
        }
    }
    s_batlog_n = 0;
    s_batlog[0] = 0;
}

// one line: when, uptime, then the what ("tick ..." a minute, "wake", "rest: time", ...)
static void batlog(const char *what)
{
    if (!s_batlog) {
        s_batlog = heap_caps_malloc(BATLOG_CAP, MALLOC_CAP_SPIRAM);
        if (!s_batlog) return;
        s_batlog[0] = 0;
    }
    if (s_batlog_n > BATLOG_CAP - 200) batlog_flush();
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char when[24] = "-";
    if (tm.tm_year > 120) strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tm);
    int n = snprintf(s_batlog + s_batlog_n, BATLOG_CAP - s_batlog_n, "%s +%llds %s\n",
                     when, (long long)(esp_timer_get_time() / 1000000), what);
    if (n > 0 && s_batlog_n + n < BATLOG_CAP) {
        if (s_tail_magic == TAIL_MAGIC) batlog_tail_add(s_tail, sizeof(s_tail), &s_tail_at, s_batlog + s_batlog_n, (size_t)n);
        s_batlog_n += n;
    } else s_batlog[s_batlog_n] = 0;
}

// One line at boot: the chip's own reset reason, by name, and the last crash's summary when the
// core dump partition holds one (the 19 Dec night's boots said only "wake reason 0"). No serial.
static const char *reset_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "poweron";
    case ESP_RST_EXT:       return "ext";
    case ESP_RST_SW:        return "sw";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "int_wdt";
    case ESP_RST_TASK_WDT:  return "task_wdt";
    case ESP_RST_WDT:       return "wdt";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    case ESP_RST_USB:       return "usb";
    case ESP_RST_JTAG:      return "jtag";
    default:                return "unknown";
    }
}
// a reset a crash makes: the stored core dump is from this boot's cause
static bool crash_reset(esp_reset_reason_t r)
{
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
}
static void batlog_reset_cause(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    char b[160];
    int n = snprintf(b, sizeof(b), "reset reason %s (%d)", reset_name(r), (int)r);
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    esp_core_dump_summary_t *sum = heap_caps_malloc(sizeof(*sum), MALLOC_CAP_SPIRAM);
    if (sum && esp_core_dump_image_check() == ESP_OK && esp_core_dump_get_summary(sum) == ESP_OK) {
        n += snprintf(b + n, sizeof(b) - n, "; last crash in task %.16s at 0x%08lx", sum->exc_task, (unsigned long)sum->exc_pc);
        for (int i = 0; i < 4 && i < (int)sum->exc_bt_info.depth && n < (int)sizeof(b) - 12; i++)
            n += snprintf(b + n, sizeof(b) - n, " %08lx", (unsigned long)sum->exc_bt_info.bt[i]);
        // the rest of the stored crash on its own line: what faulted, where, and the deeper frames (20 Dec:
        // four frames stopped inside LVGL, short of the Puffs caller)
        char d[200];
        int m = snprintf(d, sizeof(d), "crash detail: cause %lu vaddr 0x%08lx%s bt", (unsigned long)sum->ex_info.exc_cause,
                         (unsigned long)sum->ex_info.exc_vaddr, sum->exc_bt_info.corrupted ? " (bt corrupted)" : "");
        for (int i = 4; i < (int)sum->exc_bt_info.depth && i < 16 && m < (int)sizeof(d) - 10; i++)
            m += snprintf(d + m, sizeof(d) - m, " %08lx", (unsigned long)sum->exc_bt_info.bt[i]);
        batlog(b);
        n = 0;
        batlog(d);
        // A crash is told at the boot it caused. On any other boot the stored one is old news, told already (23 Dec:
        // the 22 Dec screen_pass stack overflow, fixed in 613a60b, repeated at every boot for a day): told once
        // more as cleared, then erased, so a line here always means a new crash
        if (!crash_reset(r)) {
            batlog(esp_core_dump_image_erase() == ESP_OK ? "crash above: an old one, told before; cleared" : "crash above: an old one; couldn't clear it");
        }
    }
    if (n) batlog(b);
    heap_caps_free(sum);
#else
    batlog(b);
#endif
}


// ------------------------------------------------------------------ status

static void show_status_line(void)
{
    // The home screen stays clean: battery and files to sync are in Settings.
#if !CONFIG_PUFFS_HOME_STATUS_LINE
    return;
#endif
    // One small line: battery, Wi-Fi (when connected), files waiting to sync.
    power_status_t p = power_read();
    char batt[24], line[96];
    int files = storage_count_inbox();
    if (p.battery) snprintf(batt, sizeof(batt), LV_SYMBOL_BATTERY_3 " %d%%%s", p.percent, p.charging ? " " LV_SYMBOL_CHARGE : "");
    else snprintf(batt, sizeof(batt), LV_SYMBOL_USB " USB");
    snprintf(line, sizeof(line), "%s%s    " LV_SYMBOL_UPLOAD " %d to sync", batt,
             sync_connected() ? "    " LV_SYMBOL_WIFI : "", files);
    avatar_set_status(line);
}

// ------------------------------------------------------------------- main


#define SWDRAW_PRIO 6   // = ESP_LV_ADAPTER_DEFAULT_TASK_PRIORITY
#define LVGL_STACK (12 * 1024)
static volatile int s_frames_drawn;   // renders that drew something (perf log)
// frame-to-frame gaps while something moves (perf log): how many frames came within 20, 33
// and 50 ms of the one before, and how many later; gaps over 250 ms are a pause, not a frame
static int s_gap[4];
static int64_t s_gap_last;
static void frame_drawn_cb(lv_event_t *e)
{
    (void)e;
    s_frames_drawn++;
    s_frames_total++;
    int64_t now = esp_timer_get_time();
    int ms = s_gap_last ? (int)((now - s_gap_last) / 1000) : 1000;
    s_gap_last = now;
    if (ms <= 250) s_gap[perf_gap_bucket(ms)]++;
}
// which areas get redrawn (perf log): the 4 most frequent rectangles per 10 s
#define INV_SLOTS 12
static struct { int16_t x1, y1, x2, y2; int n; } s_inv[INV_SLOTS];
static void invalidate_cb(lv_event_t *e)
{
    const lv_area_t *a = lv_event_get_param(e);
    if (!a) return;
    int free_i = -1;
    for (int i = 0; i < INV_SLOTS; i++) {
        if (s_inv[i].n && s_inv[i].x1 == a->x1 && s_inv[i].y1 == a->y1 && s_inv[i].x2 == a->x2 && s_inv[i].y2 == a->y2) { s_inv[i].n++; return; }
        if (!s_inv[i].n && free_i < 0) free_i = i;
    }
    if (free_i >= 0) s_inv[free_i] = (typeof(s_inv[0])){ a->x1, a->y1, a->x2, a->y2, 1 };
}
static void invalidate_report(int span_ms)
{
    char line[200];
    int len = 0;
    for (int k = 0; k < 4; k++) {
        int best = -1;
        for (int i = 0; i < INV_SLOTS; i++) if (s_inv[i].n && (best < 0 || s_inv[i].n > s_inv[best].n)) best = i;
        if (best < 0) break;
        len += snprintf(line + len, sizeof(line) - len, " %d,%d-%d,%d x%.1f/s", s_inv[best].x1, s_inv[best].y1, s_inv[best].x2,
                        s_inv[best].y2, span_ms ? s_inv[best].n * 1000.0f / span_ms : 0);
        s_inv[best].n = -s_inv[best].n;   // reported
        if (len >= (int)sizeof(line)) break;
    }
    memset(s_inv, 0, sizeof(s_inv));
    if (len) ESP_LOGI(TAG, "perf: redrawn areas%s", line);
}

// PSRAM audit (11 Dec): free PSRAM at each start-up step, so the big owners show
// in the log by difference. mem_mark("x") logs what x took since the last mark.
// The start-up marks go to battery.log too (use_log; 27 Dec memory audit: boot blocks of 50, 32, 41, 152 and 184 KB
// had no owner in the log): "mem mark: <step> PSRAM -K KB largest L KB int I KB", K what the step took. Start-up
// only (s_mark_boot, off after the last one): panel opens and closes stay serial-only.
static size_t s_mark_free;
static bool s_mark_boot = true;
void mem_mark(const char *what)
{
    size_t f = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    int took = s_mark_free ? (int)(((long)s_mark_free - (long)f) / 1024) : 0;
    unsigned largest = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024);
    ESP_LOGI("mem", "%s: PSRAM free %u KB (largest %u KB), %+d KB since last mark", what, (unsigned)(f / 1024),
             largest, -took);
    if (s_mark_boot)
        use_log("mem mark: %.40s PSRAM %+d KB largest %u KB int %u KB", what, -took, largest,
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    s_mark_free = f;
}

// Every JSON tree in slow memory, its small parts too (31 Dec). malloc() keeps small blocks in internal RAM, and a part is 40 B:
// a talk without the Mac holds its request, ~270 of them and their words (~18 KB), till it ends; internal RAM went to 7 KB (30 Dec)
static void *json_malloc(size_t n) { return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }

void app_main(void)
{
    cJSON_InitHooks(&(cJSON_Hooks){ .malloc_fn = json_malloc, .free_fn = heap_caps_free });   // before any task that reads JSON
    ESP_LOGI(TAG, "Puffs firmware %s, milestone %d", PUFFS_FW_VERSION, MILESTONE);
    ESP_LOGI(TAG, "iram: stacks main %u B, swdraw %u B (haptic 10 KB, ota_write 6 KB unchanged); drawer edit state in %s",
             (unsigned)CONFIG_ESP_MAIN_TASK_STACK_SIZE, (unsigned)CONFIG_LV_DRAW_THREAD_STACK_SIZE, nav_de_in_psram() ? "PSRAM" : "internal RAM");
    // 21 Dec crash (93f4b0b): leaving the light dot, IDF's sleep code logged, newlib made the stdout lock
    // right then, internal RAM was out and it aborted. Make the lock now, while there's room, and keep the sleep
    // code's "Incorrect wakeup source" line (printed on every dot exit, harmless) off the main task's stack.
    fflush(stdout);
    printf("\n");
    esp_log_level_set("sleep", ESP_LOG_NONE);
    s_froze_streak = s_froze_magic == 0xF20CE ? (s_froze_streak < 100 ? s_froze_streak + 1 : 100) : 0;
    sprites_safe_mode(vc_boot_face_mode((int)s_froze_streak));
    s_events = xQueueCreate(16, sizeof(app_event_t));

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    rest_level_load();
    first_room_load();
    live_allow_load();
    voices_gpt_load();

    // Board basics. Failures are logged; the self-test shows them on screen.
    board_init();
    power_init();
    wake_reason_t woke = pwrsleep_boot();   // may go straight back to sleep
    {
        char b[96];
        // the build too, so real-use fps can be told apart per build after a USB flash (tools/fps_report.py)
        snprintf(b, sizeof(b), "boot (wake reason %d) build %.32s", (int)woke, esp_app_get_description()->version);
        batlog(b);   // in memory until the card is up: written with the first flush
        {
            int on, off;
            char w[300];
            power_why(&on, &off);
            power_why_words(w, sizeof(w), on, off, power_batt_mv());
            batlog(w);
        }
        batlog_reset_cause();   // why the chip restarted: panic, watchdog, brownout... (7 unexplained boots, 19 Dec night)
        snprintf(b, sizeof(b), "settings rest %s deepsleep %d wifioff %d ble %d",
                 "time", REST_DEEP_SLEEP, REST_WIFI_OFF, PUFFS_BLE_ON);
        batlog(b);
        nvs_stats_t st = { 0 };   // room for the mail kit and the like (29 Dec); numbers only
        nvs_get_stats(NULL, &st);
        snprintf(b, sizeof(b), "settings memory: %u of %u entries free", (unsigned)st.free_entries, (unsigned)st.total_entries);
        batlog(b);
    }
    wallclock_init();
    mem_mark("start");
    call_mem_boot(true);   // who takes the 152 KB standing since boot in every map (31 Dec)

    // Same as bsp_display_start(), with the touch turned to match the screen
    // (board.c turns the panel). The touch reads 180 degrees from the panel,
    // hence the BSP's mirror x + y; esp_lcd_touch mirrors first, then swaps.
    //   90:  logical (x, y) = (466 - raw y, raw x): mirror y, swap
    //   270: logical (x, y) = (raw y, 466 - raw x): mirror x, swap
    bsp_display_cfg_t disp_cfg = {
        .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
        // LVGL on core 0, where the display bus interrupt was installed: a
        // frame queued from core 1 raced that interrupt on core 0 and crashed
        // in spi_bus_lock (resume_dev_in_isr with no device, 8 Dec)
        .lv_adapter_cfg.task_core_id = 0,
        // 12 KB, not the adapter's 8: an alert opening into chat left the LVGL task 252 bytes
        // (13 Dec). Internal RAM, not PSRAM: nav.c writes NVS from it, and a flash write from a
        // task whose stack is in PSRAM asserts (spi_flash cache_utils). Costs 4 KB of internal RAM.
        .lv_adapter_cfg.task_stack_size = LVGL_STACK,
        .rotation = ESP_LV_ADAPTER_ROTATE_0,   // the adapter doesn't rotate QSPI panels
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
        // upright (16 Dec, the bottom-band fix): the BSP's own touch flags; LVGL's display rotation
        // turns the touch with the picture. Until 16 Dec the upright build used plain
        // bsp_display_start(), which left LVGL unpinned with 8 KB of stack (860 B left)
        .touch_flags = {
            .swap_xy = CONFIG_PUFFS_ROTATION != 0,
            .mirror_x = CONFIG_PUFFS_ROTATION == 270 || CONFIG_PUFFS_ROTATION == 0,
            .mirror_y = CONFIG_PUFFS_ROTATION == 90 || CONFIG_PUFFS_ROTATION == 0,
        },
    };
    bsp_display_start_with_config(&disp_cfg);
    // No touches until everything they can reach is made (28 Dec: a swipe down as Puffs started opened Alerts
    // before watch_init had made its lock, and it crashed). On again before the main loop.
    bsp_display_lock(-1);
    lv_indev_enable(NULL, false);
    bsp_display_unlock();
    mem_mark("screen and draw buffers");
    bsp_display_lock(-1);
    fbtrace_probe_start();   // the bottom rows as LVGL sends them (bottom line hunt, 13 Dec)
    bsp_display_unlock();
    {   // LVGL's software draw thread runs at FreeRTOS priority 3 (its Kconfig stops at 4) while the
        // LVGL task, at 6, waits on it every frame; sprites, workers and Wi-Fi then preempt the
        // drawing (perf review, 13 Dec). Same priority as the LVGL task; capture (10) stays above.
        // (Back with LV_OS_FREERTOS after the freeze restarts on LV_OS_NONE, 13 Dec.)
        TaskHandle_t sw = xTaskGetHandle("swdraw");
        if (sw) vTaskPrioritySet(sw, SWDRAW_PRIO);
        ESP_LOGI(TAG, "swdraw priority %s", sw ? "6" : "unchanged: no task");
    }
    // The panel's memory holds noise (often white) until LVGL's first draw:
    // keep it dark until the first frame is on the glass (end of startup).
    bsp_display_lock(-1);   // LVGL may be flushing; the SPI bus is shared
    bsp_display_brightness_set(0);
    bsp_display_unlock();

    bool use_audio = (MILESTONE == 0 || MILESTONE >= 2);
    if (use_audio) {
        storage_init();
        vnotes_start();   // before anything can record
        if (audio_init() == ESP_OK) audio_start();
        mem_mark("card and audio");
    } else {
        storage_init();   // milestone 1: only for the hi-fi sprites on the card
    }
    buttons_start();
    storage_events_tail(20);   // how the last run ended, on serial too (no Wi-Fi needed)
    storage_events_grep("restarted after", 40);   // every freeze restart on record (13 Dec)
    if (board_draw_in_psram()) storage_event("display: draw buffers in PSRAM (no internal RAM for them at start)");
    {
        power_status_t bp = power_read();
        static const char *why[] = {"unknown", "power on", "external pin", "software", "panic", "interrupt watchdog",
                                    "task watchdog", "other watchdog", "deep sleep", "brownout", "SDIO", "USB",
                                    "JTAG", "eFuse", "power glitch", "CPU lockup"};
        int r = (int)esp_reset_reason();
        storage_event("boot: reset reason %d (%s), battery %s %d mV, usb %d", r, r < 16 ? why[r] : "?",
                      bp.battery ? "in" : "not seen", bp.battery_mv, bp.usb);
        if (s_froze_magic == 0xF20CE) {
            s_froze_in[sizeof(s_froze_in) - 1] = 0;
            storage_event("boot: restarted after a freeze, %lu ms stuck in '%s' (%lu in a row: face %s)", (unsigned long)s_froze_ms,
                          s_froze_in, (unsigned long)s_froze_streak,
                          vc_boot_face_mode((int)s_froze_streak) == 2 ? "off" : vc_boot_face_mode((int)s_froze_streak) ? "built-in" : "as saved");
            {   // the battery log too, so the Mac sees it (its bridge warns: 23 Dec the loop went unseen for 50 minutes)
                char fl[96];
                snprintf(fl, sizeof(fl), "boot: restarted after a freeze, %lu ms in '%s' (%lu in a row)", (unsigned long)s_froze_ms,
                         s_froze_in, (unsigned long)s_froze_streak);
                batlog(fl);
            }
            s_froze_holder[sizeof(s_froze_holder) - 1] = 0;
            storage_event("boot: the display lock was held by %s%s%s for %lu ms, taken at 0x%08lx", s_froze_holder[0] ? "'" : "",
                          s_froze_holder[0] ? s_froze_holder : "no app task (LVGL's own task)", s_froze_holder[0] ? "'" : "",
                          (unsigned long)s_froze_held_ms, (unsigned long)s_froze_pc);
            freeze_snap_report(freeze_event);
            if (s_tail_magic == TAIL_MAGIC) {   // the lines before it, which the restart took from the PSRAM buffer
                EXT_RAM_BSS_ATTR static char tail[BATLOG_TAIL_CAP + 1];
                size_t tn = batlog_tail_read(s_tail, sizeof(s_tail), s_tail_at, tail, sizeof(tail));
                batlog("freeze: the log's last lines before it, from RTC memory:");
                for (char *l = tail, *e; tn && l && *l; l = e ? e + 1 : NULL) {
                    e = strchr(l, '\n');
                    if (e) *e = 0;
                    if (*l) { char one[200]; snprintf(one, sizeof(one), "  was: %.190s", l); batlog(one); }
                }
            }
        }
        s_froze_magic = 0;
        memset(s_tail, 0, sizeof(s_tail));   // a fresh tail for this run (after a freeze it was read just above)
        s_tail_at = 0;
        s_tail_magic = TAIL_MAGIC;
        // The last panic's summary from the coredump partition, on the serial log at every boot
        // (17 Dec: reading the partition from the Mac needs a reset into the bootloader). The
        // PCs resolve against the ELF of the build that crashed.
        esp_core_dump_summary_t *cd = heap_caps_calloc(1, sizeof(*cd), MALLOC_CAP_SPIRAM);
        if (cd && esp_core_dump_image_check() == ESP_OK && esp_core_dump_get_summary(cd) == ESP_OK) {
            char bt[16 * 11 + 1] = "";
            int nb = cd->exc_bt_info.depth < 16 ? (int)cd->exc_bt_info.depth : 16;
            for (int i = 0; i < nb; i++) snprintf(bt + strlen(bt), sizeof(bt) - strlen(bt), " %08lx", (unsigned long)cd->exc_bt_info.bt[i]);
            ESP_LOGW(TAG, "coredump: task '%s' pc %08lx cause %lu vaddr %08lx%s; bt%s", cd->exc_task,
                     (unsigned long)cd->exc_pc, (unsigned long)cd->ex_info.exc_cause, (unsigned long)cd->ex_info.exc_vaddr,
                     cd->exc_bt_info.corrupted ? " (bt corrupted)" : "", bt);
            storage_event("coredump: task '%s' pc %08lx cause %lu vaddr %08lx; bt%s", cd->exc_task, (unsigned long)cd->exc_pc,
                          (unsigned long)cd->ex_info.exc_cause, (unsigned long)cd->ex_info.exc_vaddr, bt);
        }
        heap_caps_free(cd);
    }
    ESP_LOGI(TAG, "reset reason %d; internal RAM free %u KB (largest block %u KB), PSRAM free %u KB",
             (int)esp_reset_reason(),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    if (MILESTONE == 0) {
        bsp_display_backlight_on();
        bsp_display_brightness_set(nav_brightness());
        selftest_run();   // never returns
    }

    bigbuf_fixed_init();
    // the two frame blocks, the face's and the player's, taken while PSRAM is one piece (26 Dec). (The clip JPEG buffer
    // is no longer kept from boot: taken from PSRAM's top at a clip's first frame, freed after the idle minute: 27 Dec)
    // PSRAM's last resort, a 64 KB block given up on any failed allocation and to a call for its length (27 Dec
    // freezes): taken before the face comes back (27 Dec: after a freeze restart the first call started with PSRAM
    // at 82 KB, largest 78, the face reloading meanwhile), from PSRAM's top while it is one piece
    mem_rescue_init();
    avatar_init();
    mem_mark("pal (avatar)");
#if LV_USE_PERF_MONITOR
    // LVGL puts the FPS counter against the screen's edge; on a round screen
    // that's partly outside the glass. Pull it inside the circle.
    bsp_display_lock(-1);
    lv_display_t *disp = lv_display_get_default();
    // The numbers go to the log every 10 s instead of on the glass.
    if (disp && disp->perf_label) lv_obj_add_flag(disp->perf_label, LV_OBJ_FLAG_HIDDEN);
    if (disp) lv_display_add_event_cb(disp, frame_drawn_cb, LV_EVENT_RENDER_START, NULL);
    if (disp) lv_display_add_event_cb(disp, invalidate_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    bsp_display_unlock();
#endif
    nav_talking_hook = speaking_now;
    nav_init(lv_screen_active());   // swipe up: tray, swipe down: chat
    mem_mark("nav: status strip");   // (nav_init marks each of its pieces before this)
    watch_init();   // the "waiting on you" queue from the Mac
    remind_init();
    mem_mark("alerts");
    music_init();   // Sonos, through the Mac (the Music app)
    mem_mark("music");
    bsp_display_lock(-1);
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);   // black (or the first fox frame) is now in the panel
    // an update's restart at night stays dark (26 Dec: updates go on overnight on the charger as soon as
    // they're ready): the backlight comes on at the first touch or raise (screen_wake), never by itself
    bool rested = s_rest_boot == REST_BOOT;   // it rested as the update came: so it does after it (on the charger the time comes back)
    s_rest_boot = 0;
    bool dark_boot = esp_reset_reason() == ESP_RST_SW && (rested || (time(NULL) > 1700000000 && cam_quiet_now()));
    if (dark_boot) s_screen = SCREEN_OFF;
    else {
        bsp_display_backlight_on();
        bsp_display_brightness_set(nav_brightness());
    }
    bsp_display_unlock();
    if (dark_boot) batlog(rested ? "screen: an update's restart, left dark: it was resting" : "screen: an update's restart, left dark: quiet hours");
    call_mem_boot(false);
    mem_note("after boot"); mem_map("after boot");   // the baseline the pool and Gallery are measured against (26 Dec)
    ESP_LOGI(TAG, "screen up: internal RAM free %u KB (largest block %u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
#if CONFIG_PUFFS_RAISE_TO_WAKE
    if (MILESTONE >= 2) tsig_tidy();   // (it waits 30 s by itself)
    if (motion_start() != ESP_OK) ESP_LOGW(TAG, "motion sensor not found: no raise to wake");
#endif
    esp_err_t hap_err = haptic_start();   // the DA7280 on the header, if fitted (docs/HAPTIC.md); quiet without it
    // said with the boot marks (28 Dec): the haptic task's 10 KB stack is in the "sync and Mac status" int only when it started
    use_log("haptic at boot: %s (err %d), int %u KB", haptic_present() ? "on" : "off", (int)hap_err, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    if (MILESTONE >= 2 && !storage_ready()) {
        avatar_set_mood(MOOD_ERROR);
        avatar_set_status("No microSD card.\nInsert a FAT32 card and restart.");
    }
    if (MILESTONE >= 3) audio_set_ambient(audio_ambient_saved());   // off until you turn it on
    if (MILESTONE >= 4) sync_init();
    ota_boot_check();   // a build that came over Wi-Fi is marked good once it stays up (ota.c)
#if CONFIG_PUFFS_LIVE_VOICE
    if (MILESTONE >= 5) mynotes_init();   // the notes' copy on the card; the check-ins tell it about the Mac's (29 Dec)
#endif
    if (MILESTONE >= 5) mac_status_start();
    if (MILESTONE >= 5) sonos_find_init();   // any music by name (off until switched on)
#if CONFIG_PUFFS_LIVE_VOICE
    if (MILESTONE >= 5) month_init();         // before the task that keeps it (31 Dec)
#endif
    if (MILESTONE >= 5) { live_kit_init(); live_kit_start(); }   // GPT calls with the Mac off (21 Dec)
#if CONFIG_PUFFS_LIVE_VOICE
    if (MILESTONE >= 5) mycal_init();         // long events for Now and the calendar card, read without the Mac (30 Dec)
    if (MILESTONE >= 5) ready_init();         // a place ready before anyone asks, the Mac off (31 Dec)
    if (MILESTONE >= 5) mapbox_init();        // the calendar card\'s map and drive time, from Mapbox (30 Dec)
    if (MILESTONE >= 5) mailcal_init();       // Fastmail with the Mac off (29 Dec)
    if (MILESTONE >= 5) house_notes_init();   // the camera notes (22 Dec)
    if (MILESTONE >= 5) { nest_init(); nest_start(); }   // camera alerts with the Mac off (22 Dec)
#endif
    mem_mark("sync and Mac status");
    int wk_low0 = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024;
    size_t wk_free0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (MILESTONE >= 5 && CONFIG_PUFFS_WAKE_WORD_OR_0 && wake_start() != ESP_OK) {
        ESP_LOGW(TAG, "wake word unavailable; hold BOOT to ask");
    }
    mem_mark("wake word");
    s_mark_boot = false;   // the last start-up mark (mem_mark: battery.log)
    if (CONFIG_PUFFS_WAKE_WORD_OR_0)
        ESP_LOGI(TAG, "wake word setup used %d KB of internal RAM; lowest before %d KB, after %d KB",
                 (int)((int)wk_free0 - (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) / 1024, wk_low0,
                 (int)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));

    mood_t overlay = MOOD_IDLE;      // short-lived moods (saved, error)
    int64_t overlay_until = 0;
    int64_t status_until = 0;
    int64_t last_power = 0;
    bool syncing = false;
    enum { TALK_IDLE, TALK_ASKING, TALK_WAITING, TALK_SPEAKING } talk = TALK_IDLE;
    bool home_listening = false;   // home follow-up window, mics open
    bool listen_ui_home = false, listen_ui_chat = false;   // a follow-up's bars and arc: from its chime (the mic counts from +500 ms)
    bool chat_listening_now = false;   // Messages' mic is open for your turn (the arc shows, 9 Dec)
    bool ambient_before_talk = false;
    bool plugged = true;             // on USB power (shelf mode); assume so until read
    int batt_pct = -1;               // battery percent, -1 unknown
    bool on_battery = false;         // battery and no USB: deep sleep when idle
    bool used_since_boot = false;    // someone pressed, tapped, raised or talked
    const int64_t booted_at = now_ms();
    bool ask_handsfree = false;      // this ask started by itself in Messages (no BOOT)
    bool ask_by_voice = false;       // this ask began with the wake word, so silence ends it
    bool ask_tap_started = false;    // this ask began with a press (kept after ask_tap is cleared)
    bool ask_chat_was_open = false;  // Messages was already open when this ask began
    bool ask_tap = false;            // this ask began with a BOOT press: a pause (or a second press) ends it
    bool barge = false;              // BOOT pressed mid-answer: listen again as soon as it's closed
    bool barge_ask = false;          // this ask is that interruption: no chime, the answer stays on screen
    bool barge_voice = false;        // ... started by talking over it (echo canceller): hands-free, with what you said
    bool tap_end = false;            // the second press came
    static take_queue_t takes;       // recordings waiting their turn
    static char take_about[24];      // the alert the next one is about (Tell Puffs)
    bool take_want = false, take_on = false, take_press = false, take_heard = false, take_chat = false;
    int64_t take_t0 = 0;
    bool ask_dismissed = false;      // Messages was swiped away during this answer
    bool ask_swiped = false;         // Messages was swiped away while this ask listened: cancel it
    bool ask_home = false;           // a hands-free follow-up on home (replies not in chat)
    int64_t home_conv_until = 0;     // home listens for a follow-up until then (Settings > Voices)
    int64_t reply_until = 0;         // the answer stays on home until then
    bool ask_heard_voice = false;
    int64_t ask_started = 0;
    int demo_mood = 0;               // milestone 1: BOOT cycles moods
    mood_t shown = (mood_t)-1;
    s_last_activity = now_ms();

    const esp_timer_create_args_t wd = { .callback = stall_check, .name = "stall", .skip_unhandled_events = true };
    esp_timer_handle_t wdh;
    if (esp_timer_create(&wd, &wdh) == ESP_OK) esp_timer_start_periodic(wdh, 1000000);
    perf_serial_start();   // measurement builds only (config/perf-serial.cfg)
    bsp_display_lock(-1);
    lv_indev_enable(NULL, true);   // off since the screen started (above): a finger already down counts from here
    bsp_display_unlock();
    for (;;) {
        s_loop_at = esp_timer_get_time();
#if LV_USE_PERF_MONITOR
        static int64_t perf_next;
        if (now_ms() > perf_next) {
            perf_next = now_ms() + 10000;
            bsp_display_lock(-1);
            lv_display_t *d = lv_display_get_default();
            if (d && d->perf_label) {
                char t[96];
                snprintf(t, sizeof(t), "%s", lv_label_get_text(d->perf_label));
                for (char *c = t; *c; c++) if (*c == '\n') *c = ' ';
                // what the efficiency work is measured by (10 Dec): frames actually
                // drawn (LVGL's FPS counts refreshes, drawn or not), each core's
                // idle time, and PSRAM
                static uint32_t idle_prev[2];
                static int64_t idle_at;
                int64_t now_us = esp_timer_get_time();
                int idle_pct[2] = { -1, -1 };
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
                for (int core = 0; core < 2; core++) {
                    uint32_t v = (uint32_t)ulTaskGetIdleRunTimeCounterForCore(core);
                    if (idle_at) idle_pct[core] = (int)((uint64_t)(v - idle_prev[core]) * 100 / (uint64_t)(now_us - idle_at));
                    idle_prev[core] = v;
                }
#endif
                int drawn = s_frames_drawn;
                s_frames_drawn = 0;
                int span_ms = idle_at ? (int)((now_us - idle_at) / 1000) : 0;
                idle_at = now_us;
                ESP_LOGI(TAG, "perf: %s; drawn %.1f/s; idle core0 %d%% core1 %d%%; internal RAM free %u KB (lowest %u KB); "
                         "PSRAM free %u KB; main stack left %u B; LVGL stack left %u B of %u; swdraw stack left %u B of %u; panel fails %u, late %u, layer fails %u", t, span_ms ? drawn * 1000.0f / span_ms : 0.0f,
                         idle_pct[0], idle_pct[1],
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                         (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                         (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                         (unsigned)uxTaskGetStackHighWaterMark(NULL), lvgl_stack_left(), (unsigned)LVGL_STACK,
                         swdraw_stack_left(), (unsigned)CONFIG_LV_DRAW_THREAD_STACK_SIZE,
                         (unsigned)flushwatch_counts().write_fail, (unsigned)flushwatch_counts().sent_late,
                         (unsigned)flushwatch_counts().layer_fail);
                invalidate_report(span_ms);
                fbtrace_probe_log();
                if (s_gap[0] + s_gap[1] + s_gap[2] + s_gap[3])
                    ESP_LOGI(TAG, "perf: frame gaps <=20 ms %d, <=33 %d, <=50 %d, over 50 %d", s_gap[0], s_gap[1], s_gap[2], s_gap[3]);
                memset(s_gap, 0, sizeof(s_gap));
            }
            bsp_display_unlock();
        }
#endif
        live_chat_tick();
        live_kit_tick();
        sonos_find_tick();
        music_later_tick();
#if CONFIG_PUFFS_LIVE_VOICE
        live_rtc_ready_tick();
        live_door_tick();
        house_notes_tick();
        home_drawing_tick();   // moving drawings, made ready for the switcher and home
        mailcal_tick();
        mycal_tick();
        ready_tick();
        mapbox_tick();
        mynotes_tick();
        nest_tick();
#endif
        voices_gpt_tick();
        if (live_allow_saving() && !live_busy() && !talk_busy() && !s_ramp && !app_screen_fading() && (s_screen != SCREEN_AWAKE || nav_still())) live_allow_save();
        if (cam_own_saving() && !live_busy() && !talk_busy() && !s_ramp && !app_screen_fading() && (s_screen != SCREEN_AWAKE || nav_still())) cam_own_save();
        voice_clip_tick();
        STAGE("events");
        static app_event_t deferred[4];
        static int n_deferred;
        static int64_t think_until;   // the laptop pose holds until then
        static int64_t wait_since;    // when the laptop pose began (0 = not waiting)
        // swiped the chat away by hand: closed for good. Checked before anything
        // below can bring it back (10 Dec: while it waited, each swipe
        // came straight back down, "reply wait ... Messages in", 4 times)
        if (nav_chat_take_swiped_away() && (talk == TALK_WAITING || talk == TALK_SPEAKING) && !ask_dismissed) {
            talk_hush();
            ask_dismissed = true;
            ESP_LOGI(TAG, "Messages swiped away while %s: this ask stays closed (a late answer is only saved)",
                     talk == TALK_WAITING ? "waiting" : "talking");
        }
        if (talk_take_quieted()) {   // a video opened over the answer: no follow-up mic under it either
            s_boot_ended = true;
            home_conv_until = 0;
        }
        if (talk == TALK_WAITING) {
            if (!wait_since) wait_since = now_ms();
            // the laptop plays ~1.5 loops (2.6 s clip), then Messages comes in and
            // the answer types out there when it lands (9 Dec: 3-4 loops was too long)
            if (now_ms() - wait_since > 3900 && !nav_chat_open() && !ask_handsfree && !ask_dismissed && !n_deferred &&
                voices_chat_replies()) {
                ESP_LOGI(TAG, "reply wait: still waiting after 3.9 s, Messages in");
                nav_chat_show();
            }
        } else wait_since = 0;
        if (n_deferred && now_ms() >= think_until) {   // the answer, now the pal has thought
            for (int i = 0; i < n_deferred; i++) app_post(deferred[i].type, deferred[i].arg);
            n_deferred = 0;
        }
        app_event_t ev;
        while (app_get_event(&ev, 0)) {
            if ((ev.type == EV_TALK_SPEAKING || (ev.type == EV_TALK_DONE && ev.arg == 1)) &&
                (now_ms() < think_until || n_deferred) && n_deferred < 4) {
                deferred[n_deferred++] = ev;   // too soon: shown after the minimum
                continue;
            }
            bool woke_screen = false;
            // things you do wake the screen; background events (always-on
            // recordings, sync, Mac polling) don't
            switch (ev.type) {
            case EV_REC_STARTED: case EV_REC_SAVED:
                if (ev.arg == REC_AMBIENT) break;
                screen_wake();
                break;
            case EV_SYNC_ACTIVE: case EV_SYNC_IDLE: case EV_MAC_WORKING: case EV_TALK_CAPTION:
            case EV_CAMERA_WAKE:   // (its own case wakes it: woken here, it never knew the screen had been off, 18-30 Dec)
                break;
            default:
                woke_screen = s_screen != SCREEN_AWAKE;
                screen_wake();
                used_since_boot = true;
            }
            switch (ev.type) {
            case EV_BTN_NOTE:
                owner_mark("button");
                s_rest_req = 0;   // BOOT after PWR: you want it awake
                if (nav_drawer_edit_button()) break;   // the drawer wiggling: the button is Done (22 Dec)
                // A BOOT press starts listening; it ends when you pause, or at a
                // second press (9 Dec). Holding BOOT still works as before.
                // A press while a note records stops the note.
                if (MILESTONE >= 5 && watch_wants_boot() && talk == TALK_IDLE) {
                    watch_boot();   // a voice yes/no on the card, or a change to the draft
                } else if (MILESTONE >= 5 && talk == TALK_SPEAKING && !barge) {
                    // interrupting: the voice stops, the whole answer shows, and the
                    // mic opens for you as soon as this answer's line is closed (9 Dec)
                    barge = true;
                    talk_interrupt();
                    avatar_reply_flush();
                    nav_chat_flush();
                    ESP_LOGI(TAG, "BOOT press mid-answer: interrupting");
                } else if (MILESTONE >= 5 && talk == TALK_IDLE && !audio_note_active() && avatar_reply_busy()) {
                    // the voice is done but the words are still typing: all of them, then listen
                    avatar_reply_flush();
                    nav_chat_flush();
                    barge_ask = true;
                    app_post(EV_PTT_START, 3);
                } else if (MILESTONE >= 5 && talk == TALK_ASKING && (ask_tap || ask_by_voice)) {
                    tap_end = true;   // any listening (press, wake word, follow-up, hands-free): send now, or cancel if nothing was said
                } else if (MILESTONE >= 5 && talk == TALK_IDLE && !audio_note_active()) {
                    app_post(EV_PTT_START, 3);   // 3 = a press, not a hold
                } else if (MILESTONE == 1) {
                    demo_mood = (demo_mood + 1) % MOOD_COUNT;
                    overlay = (mood_t)demo_mood;
                    overlay_until = now_ms() + 600000;
                } else if (audio_note_active()) {
                    vnotes_app_button();
                } else {
                    show_status_line();
                    status_until = now_ms() + 4000;
                }
                break;
            case EV_HW_VOL:   // a button in Messages: a volume step, or the press over (hw_volume.h)
                hw_volume_event(ev.arg, woke_screen);
                break;
            case EV_TOUCH:
                s_rest_req = 0;
                // a tap on the pal bounces it (9 Dec; no hearts since 10 Dec)
                if (!woke_screen && !watch_active() && !watch_just_closed()) avatar_tap((ev.arg >> 1) & 1023, (ev.arg >> 11) & 1023, ev.arg & 1);
                break;
            case EV_BTN_PWR:
                owner_mark("button");
                // One PWR press puts it to rest at once: the time alone, plugged in or not
                // (17 Dec). A press that woke it only wakes it; the press that turned it
                // on isn't one. A conversation ends first, as a swipe-away does: Messages goes, and the
                // dot comes once the turn is quiet. (It toggled always-on before; nothing listens on its own now.)
                if (vnotes_app_dim()) {
                    // a voice note records on, in the dark
                } else if (!woke_screen && gallery_back()) {
                    // a push's menu was up in the Gallery: that alone goes
                } else if (!woke_screen && now_ms() > 6000) {
                    home_conv_until = 0;
                    if (nav_chat_open() || nav_panel_open()) nav_home();
                    s_rest_req = now_ms();
                    ESP_LOGI(TAG, "PWR press: resting");
                }
                break;
            case EV_REC_STARTED:
            case EV_REC_SAVED:   // a note's own screen says so (vnotes_app.c); no beep: the note would have it
                break;
            case EV_REC_FAILED:
                if (ev.arg == REC_NOTE) break;   // the notes screen says so
                overlay = MOOD_ERROR;
                overlay_until = now_ms() + 4000;
                // "full" only when it is; otherwise the recording just didn't save (events.log says why)
                avatar_set_status(!storage_ready() ? "No microSD card"
                                  : storage_free_bytes() < 600ull * 1024 * 1024 ? "microSD card is full"
                                  : "Couldn't save\nthe recording");
                status_until = overlay_until;
                break;
            case EV_VOICE_BARGE:   // you talked over the answer: as a BOOT press, and your words are the question
                if (MILESTONE >= 5 && talk == TALK_SPEAKING && !barge) {
                    barge = true;
                    barge_voice = true;
                    talk_interrupt();
                    avatar_reply_flush();
                    nav_chat_flush();
                    ESP_LOGI(TAG, "talked over mid-answer: interrupting");
                }
                break;
            case EV_WAKE_WORD:
            case EV_PTT_START:
                if (live_busy()) {   // a live call has the mics and the speaker: BOOT interrupts or hangs up, nothing else starts
                    if (ev.type == EV_PTT_START && ev.arg == 3) live_chat_again();
                    break;
                }
                if (ev.type == EV_PTT_START && ev.arg == 3 && take_on) { take_press = true; break; }   // again: send it
                // a press while an earlier question is still being worked on: record another (20 Dec).
                // While it speaks with nothing waiting, the press cuts in as before (below)
                if (MILESTONE >= 5 && ev.type == EV_PTT_START && ev.arg == 3 && !barge && !barge_ask &&
                    !audio_note_active() && (talk == TALK_WAITING || (talk == TALK_SPEAKING && takes.n))) {
                    take_want = true;
                    take_about[0] = 0;
                    break;
                }
                // a BOOT press (buttons.c posts EV_PTT_START 3 the moment it goes down)
                // over the camera player: Messages at that alert, listening there (Tell Puffs), never the video just
                // collapsing (20 Dec). The listening starts from watch_tick once Messages is in.
                if (MILESTONE >= 5 && ev.type == EV_PTT_START && ev.arg == 3 && talk == TALK_IDLE && !barge_ask &&
                    !audio_note_active() && cam_alert_tell()) break;
                // the talk button with a Gallery drawing full screen: it stays there under the bar till your first words
                bool over = ev.type == EV_PTT_START && ev.arg == 3 && !talk_about_alert() && !watch_active() && nav_over_drawing();
                bool woke = ev.type == EV_WAKE_WORD && ev.arg == 0;   // "Hey Puff" (2 and 4 are Claude's own follow-ups)
                if (MILESTONE >= 5 && ((ev.type == EV_PTT_START && ev.arg == 3) || woke) && talk == TALK_IDLE && !barge_ask &&
                    !audio_note_active() && !takes.n && voices_gpt()) {   // Settings > Voice > GPT: a live call, in Messages
                    if (avatar_reply_busy()) { avatar_reply_flush(); nav_chat_flush(); }
                    if (!over) nav_close_extras();
                    if (watch_active()) watch_idle_close("live call");
                    if (live_chat_press(woke ? "wake" : "talk")) {
                        home_conv_until = 0;
                        s_boot_ended = true;    // no follow-up mic of its own after the call
                        break;
                    }
                }
                if (ev.type == EV_PTT_START && ev.arg == 3) home_mic_talk_pressed();   // the music icon goes at once
                if (ev.type == EV_PTT_START) watch_warm_free();   // an ask: the Alerts picture made ahead gives its PSRAM back first
                if (ev.type == EV_PTT_START && ev.arg == 3 && !barge_ask)
                    ESP_LOGI(TAG, "BOOT press (talk %d, words still typing %d)", (int)talk, (int)avatar_reply_busy());
                if (MILESTONE >= 5 && ev.type == EV_PTT_START && ev.arg == 3 && !barge_ask && talk == TALK_SPEAKING) {
                    // cutting in: the voice stops, the whole answer shows, and the mic
                    // opens for you as soon as this answer's line is closed (9 Dec)
                    if (!barge) {
                        barge = true;
                        talk_interrupt();
                        avatar_reply_flush();
                        nav_chat_flush();
                        ESP_LOGI(TAG, "BOOT press mid-answer: interrupting");
                    }
                } else if (MILESTONE >= 5 && ev.type == EV_PTT_START && ev.arg == 3 && !barge_ask &&
                           talk == TALK_ASKING && (ask_tap || ask_by_voice)) {
                    tap_end = true;   // a second press while it listens: send now, or cancel if nothing was said
                } else if (ev.type == EV_PTT_START && ev.arg == 3 && audio_note_active()) {
                    vnotes_app_button();   // a press while a note records: its screen comes back, or there, the note stops
                } else if (MILESTONE >= 5 && ev.type == EV_PTT_START && ev.arg == 3 && !barge_ask && talk == TALK_IDLE &&
                           (chat_listening_now || (home_listening && now_ms() < home_conv_until))) {
                    // the follow-up mic is open, waiting for you: the press ends the conversation
                    // (11 Dec), it doesn't start a new one
                    s_boot_ended = true;
                    home_conv_until = 0;
                    end_chime();
                    ESP_LOGI(TAG, "BOOT press while the follow-up listened: conversation ended");
                } else if (MILESTONE >= 5 && talk == TALK_IDLE) {
                    if (ev.type == EV_PTT_START && ev.arg == 3 && avatar_reply_busy()) {
                        avatar_reply_flush();   // the voice is done but the words still type: all of them, then listen
                        nav_chat_flush();
                        barge_ask = true;
                    }
                    ask_tap = ev.type == EV_PTT_START && ev.arg == 3;
                    ask_tap_started = ask_tap;
                    ask_chat_was_open = nav_chat_open();
                    ask_dismissed = false;
                    tap_end = false;
                    ask_by_voice = (ev.type == EV_WAKE_WORD) || ask_tap;
                    // hands-free in Messages (arg 2): you're already talking, silence ends it
                    bool handsfree = ev.type == EV_WAKE_WORD && (ev.arg == 2 || ev.arg == 4);
                    if (!handsfree) s_boot_ended = false;   // a press or the wake word starts a new conversation
                    ask_heard_voice = handsfree;
                    ask_handsfree = handsfree;
                    ask_home = ev.type == EV_WAKE_WORD && ev.arg == 4;
                    home_conv_until = 0;   // re-armed after this answer
                    reply_until = 0;
                    ask_started = now_ms();
                    ask_swiped = false;
                    // the chime first, before anything that touches the card or the screen (10 Dec)
                    if (!handsfree && !barge_ask) audio_chime(true);   // "I'm listening": rising notes (not when you cut in)
                    if (audio_note_active()) audio_note_stop(VN_END_STOP);   // a hold ends any note
                    // don't record our own question/answer as ambient audio
                    ambient_before_talk = audio_ambient_enabled();
                    audio_set_ambient(false);
                    int64_t t_ui = now_ms();
                    if (!over) nav_close_extras();   // the answer plays out at home, or in the chat if it's open
                    // the alert stack slides away too: it sat over the listening arc, which stays hidden
                    // while it's up, so a press there listened with nothing on screen (18 Dec)
                    if (watch_active()) watch_idle_close("talk press");
                    if (!barge_ask) {     // cutting in: the answer you stopped stays up while you talk
                        avatar_talk_clear();
                        avatar_reply_reset();
                    }
                    barge_ask = false;
                    barge = false;
                    barge_voice = false;
                    // Wi-Fi carries the question from here on: the pal stops
                    // reading the card (listening/thinking come from stills)
                    sprites_hold(SPRITES_HOLD_TALK, true);
                    // the words that set it off are kept; a press keeps the ~1.5 s before it too,
                    // so you can start talking as you press
                    listening_began();
                    if (handsfree || ask_tap) audio_ptt_begin_preroll();
                    else audio_ptt_begin();
                    if (talk_start()) {
                        if (now_ms() - t_ui > 150) ESP_LOGW(TAG, "ask: screen work took %lld ms before listening", now_ms() - t_ui);
#if CONFIG_PUFFS_TEST_HOOKS
                        g_test_main.asks++;
#endif
                        ESP_LOGI(TAG, "ask: listening (%s)", ask_home ? "home follow-up" : handsfree ? "hands-free" : ask_tap ? "BOOT press" : "wake word");
                        s_draft_until = 0;   // you answered: the draft's window is used
                        talk = TALK_ASKING;
                        // a press on home (27 Dec): home and the glass bar until your first words are
                        // recognized, then Messages with them (nav.c, talk_home_logic.h). Wake words, follow-ups as ever
                        if (ask_tap && !nav_chat_open() && nav_talk_base() && !watch_active()) nav_talk_home_begin();
                        else nav_talk_home_cancel();
                        nav_chat_listen();   // your bubble, filled in as you talk
                    } else {
                        size_t n;
                        audio_ptt_end(&n);
                    if (!talk_busy()) audio_ptt_release();   // nothing left to send it
                        audio_set_ambient(ambient_before_talk);
                        sprites_hold(SPRITES_HOLD_TALK, false);
                    }
                }
                break;
            case EV_PTT_END:
                if (talk == TALK_ASKING && !ask_by_voice) {
                    size_t n;
                    audio_ptt_end(&n);
                    if (!talk_busy()) audio_ptt_release();   // nothing left to send it
                    storage_event("ask ended (BOOT let go): %u samples", (unsigned)n);
                    if (shown == MOOD_ASKING) {
                        ESP_LOGI(TAG, "mic badge and bars hidden (BOOT let go)");
                        avatar_set_mood(MOOD_WORKING);
                        shown = MOOD_WORKING;
                    }
                    end_chime();   // "stopped listening"
                    talk_finish(n);
                    talk = TALK_WAITING;
                    // thinking pose, "One sec..." and what you said so far, on the pal;
                    // Messages pops in only when the answer arrives (9 Dec)
                    nav_chat_released();
                    if (!nav_chat_open() && voices_chat_replies() && !ask_handsfree && !ask_dismissed) {
                        // one chat (10 Dec): it comes down as you let go, your words
                        // already in it and the typing dots under them, over the blurred pal
                        ESP_LOGI(TAG, "ask: let go, Messages in");
                        nav_chat_show();
                    }
                }
                break;
            case EV_MAC_WORKING:
                break;   // the Mac works in the background: nothing on home
            case EV_RAISE:
                break;   // screen_wake() above did the work
            case EV_TAP:   // double-tap the case: another way to wake it
                break;
            case EV_MAC_DONE:
                // something the Mac did finished: in the background, no sound and no
                // screen change (10 Dec: notifications arrive silently)
                ESP_LOGI(TAG, "the Mac finished something (silent)");
                break;
            case EV_TALK_CAPTION:
                // the Mac's transcript: the words at the bottom (home), your bubble (chat)
                // (also while waiting: the Mac's final words replace the live guess,
                // so home shows exactly what Messages will, 9 Dec)
                ESP_LOGI(TAG, "transcript from the Mac: %d chars (live guess was %d)%s", (int)strlen(talk_heard()),
                         (int)strlen(talk_partial()), (talk == TALK_ASKING || talk == TALK_WAITING) ? "" : ", too late for home");
                // (never on home: 19 Dec)
                break;
            case EV_TALK_SPEAKING:
                // the answer has started: the chat springs down and it types out there
                if (wait_since) ESP_LOGI(TAG, "reply wait: first words %lld ms after you stopped talking", now_ms() - wait_since);
                talk = TALK_SPEAKING;
                avatar_talk_clear();
                // Silent: no voice says the answer is here, so a soft da-dum does (the person, 16 Dec)
                if (audio_incognito()) haptic_play(HAPTIC_ANSWER);
                // hands-free: Messages was swiped away meanwhile? it stays closed (the answer still goes in it)
                if (!voices_chat_replies() && !nav_chat_open()) {
                    // Settings > Voices, "Show replies in chat" off: the pal answers out loud on home
                    if (*talk_result_show()) avatar_talk_reply(talk_result_show());
                } else if (!ask_dismissed && !(ask_handsfree && !nav_chat_open())) nav_chat_show();
                sprites_hold(SPRITES_HOLD_TALK, false);   // the chat holds the pal from here
                break;
            case EV_TALK_DONE:
                talk = TALK_IDLE;
                nav_talk_home_log();   // (a turn from home: its timings; it stops waiting either way)
                audio_set_ambient(ambient_before_talk);
                avatar_set_status(NULL);
                avatar_talk_clear();
                sprites_hold(SPRITES_HOLD_TALK, false);
                if (ev.arg == 2 && ask_handsfree) {
                    // a hands-free turn that caught no words ends the conversation: it used
                    // to chime and listen again, send silence, and loop (11 Dec)
                    ESP_LOGI(TAG, "hands-free: nothing said, conversation ended");
                    nav_chat_end(talk_heard(), NULL);
                    ask_handsfree = false;
                    s_boot_ended = true;
                    home_conv_until = 0;
                    end_chime();
                    break;
                }
                if (ev.arg == 1 && ask_handsfree) {
                    // hands-free heard only noise (no real words): no bubbles, no answer, no log
                    int letters = 0;
                    for (const char *c = talk_heard(); *c; c++) if (isalnum((unsigned char)*c) || (*c & 0x80)) letters++;
                    if (letters < 2) {
                        ESP_LOGI(TAG, "hands-free: only noise, dropped; conversation ended");
                        nav_chat_end(talk_heard(), NULL);
                        ask_handsfree = false;
                        s_boot_ended = true;   // no new turn by itself (11 Dec)
                        home_conv_until = 0;
                        end_chime();
                        break;
                    }
                }
                // the Mac unreachable (asleep or offline) is never a false wake's quiet end: say so (11 Dec:
                // the bridge was down and "Hey Puff" just seemed not to work)
                if (ev.arg == 0 && !ask_tap_started && !*talk_heard() && !strstr(talk_last_error(), "asleep or offline")) {
                    // woken by the word, but nothing the Mac heard: most likely a false
                    // wake (10 Dec: a call from another room gave
                    // "(not heard)" and "Upload failed"). Not an error: end it quietly.
                    ESP_LOGI(TAG, "wake word ask failed with nothing heard (%s): dropped quietly", talk_last_error());
                    nav_chat_end(NULL, NULL);
                    if (!ask_chat_was_open && nav_chat_open()) nav_home();   // it opened for this: back to the pal
                    ask_handsfree = false;
                    break;
                }
                if (ev.arg == 1) talk_log_exchange(talk_heard(), *talk_answer() ? talk_answer() : talk_result_show());
                if (ev.arg == 0) {
                    // a failed ask: the dots become a grey line with what went wrong, and
                    // the two soft falling notes (none in Incognito, none once swiped away)
                    nav_chat_fail(talk_heard(), talk_last_error());
                    if (!ask_dismissed) audio_error_cue();
                    // Error's two long buzzes on every failed ask or alert answer (Skip, Accept, Done...),
                    // sound on or off (17 Dec: Skip off Wi-Fi only showed the line); once, never over a buzz
                    if (!ask_dismissed && !haptic_busy()) ui_micro_buzz("Error", false);
                } else if (ev.arg != 1) nav_chat_end(talk_heard(), NULL);
                if (ev.arg == 0) {
                    overlay = MOOD_ERROR;
                    overlay_until = now_ms() + 4000;
                    avatar_set_status(talk_last_error());
                    avatar_shake_status();   // the line on home shakes too (17 Dec, #3)
                    status_until = overlay_until;
                } else if (ev.arg == 1) {
                    // the answer goes in Messages (opened if it isn't), never on home;
                    // a hands-free answer after you swiped Messages away doesn't reopen it
                    bool home_reply = !voices_chat_replies() && !nav_chat_open();
                    if (!home_reply && !ask_dismissed && !(ask_handsfree && !nav_chat_open())) nav_chat_show();
                    nav_chat_end(talk_heard(), *talk_answer() ? talk_answer() : talk_result_show());   // history either way
                    // the Mac did it (a list item, a draft, a note): the green tick pops over the
                    // screen, the reply's line stays below it (person, 17 Dec, #2)
                    if (talk_result_added() && !ask_dismissed) ui_micro_added(233, 196);
                    if (home_reply && !ask_dismissed) {
                        avatar_talk_reply(*talk_result_show() ? talk_result_show() : talk_answer());
                        reply_until = now_ms() + 5000;
                        // then listen for a follow-up on home: 1.2 s for the reply to settle, the
                        // chime, then 2.5 s to start talking (9 Dec: 15 s was too long)
                        home_conv_until = now_ms() + 1200 + 450 + FOLLOWUP_MS;
                        ESP_LOGI(TAG, "home conversation: listening for a follow-up");
                    }
                    // (no "saved" beep any more: sounds only start and end a conversation, 10 Dec)
                }
                if (barge) {   // you pressed BOOT mid-answer: your turn now, no chime
                    barge = false;
                    home_conv_until = 0;
                    reply_until = 0;
                    if (!ask_dismissed) {
                        barge_ask = true;
                        if (barge_voice) app_post(EV_WAKE_WORD, nav_chat_open() ? 2 : 4);   // already talking: pre-roll, silence ends it
                        else app_post(EV_PTT_START, 3);
                        ESP_LOGI(TAG, "interrupted: listening for you%s", barge_voice ? " (you're already talking)" : "");
                        barge_voice = false;
                    }
                }
                break;
            case EV_SYNC_ACTIVE: syncing = true; break;
            case EV_SYNC_IDLE: syncing = false; break;
            case EV_CAMERA_WAKE:   // a camera alert wakes the screen (18 Dec; on battery too)
                {
                    used_since_boot = true;
                    const int from = app_alert_only() ? s_cam_from : s_screen;   // (a second alert over the first)
                    if (s_screen == SCREEN_DOZING) s_cam_time_at = s_time_at;
                    if (s_screen != SCREEN_AWAKE) batlog("wake: camera");   // the battery test tells these apart
                    screen_wake();   // plugged in or on battery
                    // ...and rests again soon after the 30 s full screen, unless you touch it
                    if (CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000 > CAM_ALERT_MS + 3000)
                        s_last_activity = now_ms() - CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000 + CAM_ALERT_MS + 3000;
                    s_cam_off_activity = from != SCREEN_AWAKE ? s_last_activity : NO_CAM;   // back to off, or the time, after
                    s_cam_from = from;
                }
                break;
            case EV_REMIND:        // (woken above) ...and it rests again as after a camera alert
                if (!woke_screen) break;
                batlog("wake: reminder");
                if (CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000 > CAM_ALERT_MS + 3000)
                    s_last_activity = now_ms() - CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000 + CAM_ALERT_MS + 3000;
                break;
            case EV_CHAT_TAP: {   // No / Yes under an alert in Messages: the word is your turn (11 Dec)
                char tid[24], word[24];
                if (!nav_chat_take_tap(tid, sizeof(tid), word, sizeof(word))) break;
                if (remind_tap(tid, word)) break;      // Puffs' own reminder
                if (live_chat_tap(tid, word)) break;   // in a live call
                if (!strcmp(word, "Ask") || !strcmp(word, "Tell Puffs")) {   // Ask (or a camera card's Tell Puffs) under an alert: the mic opens, as a press would (11 Dec)
                    ESP_LOGI(TAG, "Ask on %s: listening", tid);
                    if (!strcmp(word, "Tell Puffs")) nav_chat_camera_told(tid);   // every way in: its button goes
                    if (talk == TALK_IDLE && !audio_note_active()) {
                        talk_ask_about(tid);   // the question carries the alert: a question about a name in it (11 Dec)
                        app_post(EV_PTT_START, 3);
                    } else if (!take_on && !barge && (talk == TALK_WAITING || talk == TALK_SPEAKING)) {
                        take_want = true;   // still on an earlier one: recorded now, asked after it, about this alert
                        strlcpy(take_about, tid, sizeof(take_about));
                    }
                    break;
                }
                if (talk != TALK_IDLE || audio_note_active()) { ESP_LOGW(TAG, "tap on %s while busy: ignored", tid); break; }
                ask_tap = false;
                ask_tap_started = true;   // a failure says so (it's never a false wake)
                ask_chat_was_open = true;
                ask_dismissed = false;
                ask_by_voice = false;
                ask_heard_voice = false;
                ask_handsfree = false;
                ask_home = false;
                home_conv_until = 0;
                reply_until = 0;
                ask_started = now_ms();
                ambient_before_talk = audio_ambient_enabled();
                audio_set_ambient(false);
                if (talk_start_text(word, tid)) {
                    s_draft_until = 0;
                    talk = TALK_WAITING;
                    nav_chat_listen();     // your bubble...
                    nav_chat_released();  // ...and Puffs' typing dots under it
                    ESP_LOGI(TAG, "ask: tapped %s on %s", word, tid);
                } else audio_set_ambient(ambient_before_talk);
                break;
            }
            }
        }

        // Waking up (a tap, a double-tap on the case, picking it up, a
        // button): show the status line for a few seconds.
        if (s_just_woke && app_alert_only()) { s_just_woke = false; s_cam_hello = true; }
        if (s_cam_hello && s_screen == SCREEN_AWAKE && !app_alert_only() && !cam_alert_showing()) {   // touched, and the alert has left
            s_cam_hello = false;
            if (MILESTONE >= 5 && talk == TALK_IDLE && !audio_note_active()) music_on_wake();
        }
        if (s_just_woke && MILESTONE >= 1) {
            // waking from a doze, screen-off or deep sleep (not a fresh power-on):
            // it shakes its head and waves, then carries on
            if (!s_first_wake || woke != WAKE_POWER_ON) {
                if (talk == TALK_IDLE && !audio_note_active() && now_ms() >= overlay_until) {
                    overlay = MOOD_WAKE;
                    overlay_until = now_ms() + WAKE_ANIM_MS;
                }
            }
            // a speaker is playing: wake to Music's Now playing instead of home (11 Dec)
            if ((!s_first_wake || woke != WAKE_POWER_ON) && MILESTONE >= 5 && talk == TALK_IDLE && !audio_note_active())
                music_on_wake();
            s_first_wake = false;
            s_just_woke = false;
            if (talk == TALK_IDLE) {
                show_status_line();
                status_until = now_ms() + 4000;
            }
        }

        // Milestone 1 demo: step through every mood by itself, named on screen.
        static int64_t next_demo;
        static const char *DEMO_NAMES[MOOD_COUNT] = {
            "idle", "listening", "note", "thinking", "muted", "error", "asking",
            "talking", "working", "sleep", "wake" };
        if (MILESTONE == 1 && CONFIG_PUFFS_DEMO_CYCLE_SEC > 0 && now_ms() >= next_demo) {
            if (next_demo) demo_mood = (demo_mood + 1) % MOOD_COUNT;
            next_demo = now_ms() + CONFIG_PUFFS_DEMO_CYCLE_SEC * 1000LL;
            overlay = (mood_t)demo_mood;
            overlay_until = now_ms() + 600000;
            screen_wake();   // keep the screen on while the demo runs
            char line[48];
            snprintf(line, sizeof(line), "%d/%d  %s", demo_mood + 1, MOOD_COUNT, DEMO_NAMES[demo_mood]);
            ESP_LOGI(TAG, "demo mood %s", line);
            shown = (mood_t)-1;   // set the mood first, then the label (moods may set their own text)
            avatar_set_mood(overlay);
            shown = overlay;
            avatar_set_status(line);
            status_until = 0;
        }

        // ---- recordings made meanwhile (take_queue.h): kept in order, each asked once the one before it is answered
        if (take_want && talk == TALK_IDLE && !takes.n) {   // it finished first: an ordinary press
            take_want = false;
            if (*take_about) talk_ask_about(take_about);
            app_post(EV_PTT_START, 3);
        } else if (take_want && !take_on && (talk_sent() || talk == TALK_IDLE)) {   // (the mic keeps the 1.5 s before this)
            take_want = false;
            watch_warm_free();
            if (talk == TALK_SPEAKING) {
                talk_interrupt();
                avatar_reply_flush();
                nav_chat_flush();
            }
            if (takes.n < TAKE_MAX) audio_ptt_begin_preroll();
            if (takes.n < TAKE_MAX && audio_ptt_ok()) {
                audio_chime(true);
                take_on = true;
                take_press = take_heard = false;
                take_chat = nav_chat_open();
                take_t0 = now_ms();
                voicechat_take(true, false);
                ESP_LOGI(TAG, "recording another while the last is worked on (%d waiting)", takes.n);
            } else {
                ESP_LOGW(TAG, "can't record another: %d waiting, buffer %d", takes.n, audio_ptt_ok());
                ui_micro_buzz("Error", false);
            }
        }
        if (take_on || takes.n) {
            s_last_activity = now_ms();
            home_conv_until = 0;     // no follow-up listening in between
            s_boot_ended = true;
        }
        if (take_on) {
            if (talk == TALK_SPEAKING) talk_hush();   // the answer comes in as text only while you talk
            int64_t t = now_ms() - take_t0;
            uint32_t quiet = audio_quiet_ms();
            if (t > 700 && quiet < 200) take_heard = true;
            if (nav_chat_open()) take_chat = true;
            int how = take_end(t, take_heard, quiet, take_press, take_chat && !nav_chat_open());
            if (how) {
                size_t n = 0;
                ptt_rec_t *rec = audio_ptt_take(&n);
                bool kept = how > 0 && rec && take_push(&takes, rec, n, take_about);
                if (kept) nav_chat_queue_add();
                else audio_ptt_drop(rec);
                voicechat_take(false, kept);
                take_on = false;
                take_about[0] = 0;
                end_chime();
                storage_event("another recording %s: %lld ms, %u samples, %d waiting", kept ? "kept" : "dropped", t, (unsigned)n, takes.n);
            }
        }
        if (talk == TALK_IDLE && !take_on && takes.n && !n_deferred && !audio_note_active()) {
            take_t next = takes.t[0];
            if (talk_start_take(next.rec, next.n, next.about)) {
                take_pop(&takes, &next);
                ask_tap = tap_end = false;
                ask_tap_started = true;    // a failure says so
                ask_chat_was_open = true;
                ask_dismissed = voices_chat_replies() && !nav_chat_open();   // Messages was put away: answered in it, quietly
                if (ask_dismissed || cam_alert_showing()) talk_hush();   // (nor under a video)
                ask_swiped = ask_by_voice = ask_heard_voice = ask_handsfree = ask_home = false;
                barge = barge_voice = barge_ask = false;
                reply_until = 0;
                s_boot_ended = false;
                ask_started = now_ms();
                ambient_before_talk = audio_ambient_enabled();
                audio_set_ambient(false);
                s_draft_until = 0;
                talk = TALK_WAITING;
                nav_chat_queue_next();
                nav_chat_listen();
                nav_chat_released();
                ESP_LOGI(TAG, "asking the next recording (%d still waiting)", takes.n);
            }
        }

        // What should the critter look like right now?
        mood_t mood;
        // the wake wave gives way at once if you start asking or a note starts
        if (overlay == MOOD_WAKE && (talk != TALK_IDLE || audio_note_active())) overlay_until = 0;
        if (now_ms() < overlay_until)            mood = overlay;
        else if (watch_listening())              mood = MOOD_ASKING;    // the mic badge and bars
        else if (watch_speaking())               mood = MOOD_TALKING;
        else if (watch_working())                mood = MOOD_WORKING;
        // the mic badge and bars only while a capture is really listening: an ask, or
        // the home follow-up window while it's still open (never the background mic)
        else if (take_on || talk == TALK_ASKING || ((home_listening || listen_ui_home) && now_ms() < home_conv_until) || chat_listening_now ||
                 (listen_ui_chat && nav_chat_open())) mood = MOOD_ASKING;
        else if (talk == TALK_WAITING)           mood = MOOD_WORKING;   // on its laptop (9 Dec)
        else if (talk == TALK_SPEAKING)          mood = MOOD_TALKING;
        else if (syncing)                        mood = MOOD_THINKING;
        else if (MILESTONE >= 5 && mac_working()) mood = MOOD_WORKING;
        else if (s_screen != SCREEN_AWAKE)       mood = MOOD_SLEEP;
        else if (MILESTONE >= 3 && !audio_ambient_enabled()) mood = MOOD_MUTED;
        else if (audio_ambient_active())         mood = MOOD_LISTENING;
        else                                     mood = MOOD_IDLE;
        if ((mood == MOOD_ASKING) != (shown == MOOD_ASKING))
            ESP_LOGI(TAG, "mic badge and bars %s (%s)", mood == MOOD_ASKING ? "shown" : "hidden",
                     mood == MOOD_ASKING ? (talk == TALK_ASKING ? "an ask is listening" : "home follow-up window")
                                         : talk == TALK_WAITING ? "ask sent" : talk == TALK_IDLE ? "stopped listening" : "reply");
        if (mood != shown) {
            avatar_set_mood(mood);
            shown = mood;
        }
        STAGE("mood");
        {   // green line at the bottom after boot, gone once any sheet opens (9 Dec):
            // repaint the whole screen once, a few seconds in, the way a sheet does
            static int64_t next_repaint = 5000;   // and every 10 s: nothing old stays on the edge
            if (now_ms() > next_repaint || flushwatch_take_lost()) {
#if CONFIG_PUFFS_ROTATION != 0
                next_repaint = now_ms() + 10000;
#else
                next_repaint = INT64_MAX;   // upright panel (16 Dec): nothing goes stale, so no 10 s full redraws
#endif
                bsp_display_lock(-1);
                lv_obj_invalidate(lv_screen_active());
                lv_obj_invalidate(lv_layer_top());
#if CONFIG_PUFFS_ROTATION != 0
                board_clear_margins();
#endif
                bsp_display_unlock();
            }
        }
        if (status_until && now_ms() > status_until) {
            avatar_set_status(NULL);
            status_until = 0;
        }
        {   // "Weak Wi-Fi" in the capsule on home (26 Dec): held so it doesn't flicker (wifi_weak_logic.h), no
            // click or buzz, only while awake on Wi-Fi; any other message, an ask, a call or the Mac unreachable wins
            static wifi_weak_t ww;
            static int64_t ww_at;
            static bool ww_shown;
            if (now_ms() - ww_at >= WIFI_WEAK_EVERY_MS) {
                ww_at = now_ms();
                bool on = sync_connected() && s_screen == SCREEN_AWAKE;
                int rssi = on ? sync_rssi() : 0;
                bool was = ww.weak;
                if (wifi_weak_feed(&ww, rssi, on, now_ms()) != was) use_log("wifi: weak signal %s (rssi %d)", ww.weak ? "on" : "off", rssi);
                bool other = status_until || talk != TALK_IDLE || live_busy() || (MILESTONE >= 2 && !storage_ready());
                bool pill = wifi_weak_pill(&ww, other, mac_known_offline());
                if (pill) avatar_set_status_quiet(WIFI_WEAK_TEXT);   // again after anything that hid it (nothing redrawn if up)
                else if (ww_shown && !other) avatar_set_status(NULL);   // only ever hides its own
                ww_shown = pill;
            }
        }

        iram_trip_poll();     // internal RAM under 12 KB: what was running, once a boot (iram_trip.h)
        iram_stacks_poll();   // the internal stacks' least left, hourly
        STAGE("power");
        // Power: every 2 s
        static plug_t plug = PLUG_INIT;
        if (now_ms() - last_power > (plug_settling(&plug) ? PLUG_SETTLE_MS : 2000)) {   // a plug-in: once more, soon, to be sure
            last_power = now_ms();
            power_status_t p = power_read();
            plugged = p.usb;
            on_battery = p.ok && p.battery && !p.usb;
            batt_pct = p.ok ? p.percent : -1;
            // plugging in or unplugging counts as using it: back to home, and the
            // doze / dark timers start over (9 Dec: unplugging went
            // straight to a dark screen, the USB timer had already run out)
            static int8_t was_batt = -1;
            bool plugged_edge = p.ok && was_batt == 1 && !on_battery;
            if (p.ok && was_batt >= 0 && was_batt != (int8_t)on_battery) {
                ESP_LOGI(TAG, "power: %s, timers start over", on_battery ? "unplugged" : "plugged in");
                s_on_battery = on_battery;
                // on the charger the time stays: plugged in while off, it comes back; unplugged while it shows, it stays
                // and its wait on battery starts from now. Otherwise: awake.
                if (!on_battery && s_screen == SCREEN_OFF) screen_doze();
                else if (on_battery && s_screen == SCREEN_DOZING) s_time_at = now_ms();
                else screen_wake();
            }
            if (p.ok) { was_batt = on_battery; s_power_known = true; }
            s_on_battery = on_battery;
            {   // the battery in the log: on any change, and every 5 minutes
                static int64_t blog;
                static int bkey = -2;
                static int busb = -1;
                if (p.ok && busb >= 0 && p.usb != busb) owner_mark(p.usb ? "dock" : "undock");   // remote tests give way (owner_guard.h)
                if (p.ok) busb = p.usb;
                int key = p.battery * 1000 + p.usb * 100 + p.charging * 10000 + p.percent;
                if (key != bkey || now_ms() - blog > 300000) {
                    bkey = key; blog = now_ms();
                    ESP_LOGI(TAG, "battery: %s, usb %d, charging %d, %d%% (gauge %d%%), %d mV",
                             p.battery ? "connected" : "not seen", p.usb, p.charging, p.percent, p.gauge, p.battery_mv);
                }
            }
            {   // battery.log: a line a minute, to the card every 5 minutes
                static int64_t tick_at;
                if (p.ok && now_ms() - tick_at >= 60000) {
                    static uint32_t nap_was;   // share of the minute spent in green-dot naps (20 Dec)
                    uint32_t nap_now = pwrsleep_nap_ms();
                    int64_t span = tick_at ? now_ms() - tick_at : 0;
                    unsigned nap_pct = span > 0 ? (unsigned)LV_MIN(100, (int64_t)(nap_now - nap_was) * 100 / span) : 0;
                    nap_was = nap_now;
                    static uint32_t taps_was;
                    uint32_t taps_now = haptic_quick_count();
                    tick_at = now_ms();
                    static EXT_RAM_BSS_ATTR char line[240];   // off main's stack (it overflowed: 21 Dec)
                    snprintf(line, sizeof(line), "tick %d%% %dmV usb %d chg %d stage %s wifi %d rssi %d cpu %d bright %d mic %d amp %d iram %u low %u blk %u ble %s psram %u pblk %u nap %u taps %u mstk %u",
                             p.percent, p.battery_mv, p.usb, p.charging, screen_stage(),
                             sync_connected(), sync_connected() ? sync_rssi() : 0,
                             (int)(esp_clk_cpu_freq() / 1000000), s_panel < 0 ? -1 : (s_panel * 100 + 254) / 255, audio_mic_on(), audio_amp_on(),
                             // internal RAM in KB: free now, lowest since boot, largest block (19 Dec: the
                             // Bluetooth build's +13 KB is judged against these; serial-only before)
                             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024), ble_state_name(),
                             // PSRAM in KB: free now and its largest block (memory audit 19 Dec: the "no room" lines are PSRAM's)
                             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024), nap_pct,
                             (unsigned)(taps_now - taps_was),   // quick buzzes this minute (haptic_quick)
                             (unsigned)uxTaskGetStackHighWaterMark(NULL));   // the main task's least stack left, bytes (17:15 crash: it ran out)
                    taps_was = taps_now;
                    batlog(line);
                    static uint32_t light_n;
                    uint32_t ln = pwrsleep_light_sleeps();
                    if (ln != light_n) {   // the light dot: what its minute was like (asleep: the tick's "nap")
                        unsigned xf, xb;
                        pwrsleep_exit_ram(&xf, &xb);   // internal RAM as the dot last let go (crash: it was out)
                        snprintf(line, sizeof(line), "light dot: %u%% asleep, %u sleeps, Wi-Fi %s, Mac %s, iram at exit %u KB (blk %u)", nap_pct, (unsigned)(ln - light_n),
                                 sync_connected() ? "joined" : "not joined", mac_online() ? "answering" : "not answering", xf, xb);
                        batlog(line);
                        light_n = ln;
                    }
                    {
                        extern bool glyph_cache_minute(char *out, size_t n);   // glyph_cache.c
                        if (glyph_cache_minute(line, sizeof(line))) batlog(line);
                    }
                    haptic_tally_t b;
                    if (haptic_tally_take(&b)) {   // the minute's other buzzes, and any that went wrong (each has a "buzz ..." line)
                        snprintf(line, sizeof(line), "buzz: %u named, %u cut, %u slow, %u fault, %u skipped, %u dropped (%u stuck), tap %u-%u ms, str %d, supply %d mV",
                                 b.named, b.cut, b.slow, b.fault, b.skipped, b.dropped, b.stuck, b.tap_min, b.tap_max, haptic_strength(), haptic_supply_mv());
                        batlog(line);
                    }
                }
                { char u[160]; while (use_log_take(u, sizeof(u))) batlog(u); }   // real-use fps (use_log.h)
                call_mem_poll(batlog);   // the last talk's order of takes and frees (heap_rec.h)
                {   // the SD card each minute: the face's reads and the recordings count (23 Dec restart loop: a slow card
                    // and 3,766 old clips in the inbox, and none of it reached the Mac's logs)
                    static int64_t card_at;
                    {
                        char fl[160];
                        bool failed = false;
                        if (sprites_face_note_take(fl, sizeof(fl), &failed)) {
                            batlog(fl);
                            if (failed) nav_toast("That face didn't fit in memory");
                        }
                    }
                    if (now_ms() - card_at >= 60000) {
                        card_at = now_ms();
                        unsigned rn, rmax, rkb;
                        if (sprites_read_stats_take(&rn, &rmax, &rkb)) {
                            char cl[160];
                            int cn = nav_card_count();
                            snprintf(cl, sizeof(cl), "card: face %s %dpx %u reads %u KB, slowest %u ms; inbox %d%s (counted in %d ms)", sprites_pal(), sprites_frame_w(), rn, rkb, rmax,
                                     cn, cn >= STORAGE_INBOX_COUNT_MAX ? "+" : "", nav_card_scan_ms());
                            batlog(cl);
                        }
                    }
                }
                if (now_ms() - s_batlog_flushed >= 300000) batlog_flush();
                nav_card_count_poll(now_ms());   // Settings' recordings count, off the display lock
                screen_pass_poll();   // an armed screen pass starts once it's been 2 minutes untouched
                {   // to the Mac too, every 2 minutes while Wi-Fi is up (resting: its 25 s camera check), and as a
                    // screen pass ends
                    static int64_t push_at = -BATLOG_PUSH_EVERY_MS;
                    static bool st_was;
                    bool st_now = screen_pass_running();
                    if (st_was && !st_now) push_at = -BATLOG_PUSH_EVERY_MS;
                    st_was = st_now;
                    // (after a check-in: the Mac knows by then who counts the drawings in these lines, month_logic.h)
                    if (sync_connected() && mac_status_checks() && batlog_push_due(s_push_n + s_batlog_n, BATLOG_PUSH_CAP, now_ms() - push_at, s_push_ok)) {
                        push_at = now_ms();
                        batlog_flush();
                        batlog_push();
                    }
                }
                if (ota_restart_wanted() && !audio_note_active()) {   // never through a recording: it waits
                    // a new build came over Wi-Fi (ota.c): save, then start it
                    batlog("restart: new build over Wi-Fi");
                    batlog_flush();
                    live_stop();   // a call hangs up first: OpenAI and the Mac hear it end
                    for (int i = 0; i < 60 && live_busy(); i++) vTaskDelay(pdMS_TO_TICKS(50));
                    storage_drain(2000);   // the queued log lines reach the card first
                    s_rest_boot = s_screen != SCREEN_AWAKE ? REST_BOOT : 0;
                    esp_restart();   // a software restart: no chime or buzz
                }
            }
            avatar_set_battery(p.ok && p.battery ? p.percent : -1, p.charging);
            ui_status_battery(p.ok && p.battery ? p.percent : -1, p.charging);   // redraws only on a 5 % step or a state change
            if (p.ok && plugged_edge) {   // USB just went in, not at boot (person, 17 Dec, #4)
                avatar_bolt_pop();
            }
            {   // ...and "Purr, quick", once it has stayed in (20 Dec; plug_logic.c)
                static int64_t last_plug_buzz = -1;
                int64_t now_ms = esp_timer_get_time() / 1000;
                bool in = p.ok && plug_in_edge(&plug, p.usb, now_ms);
                bool quiet = time(NULL) < 1700000000 || cam_quiet_now();   // the alerts' quiet hours; no clock: quiet
                if (haptic_strength() > 0 && plug_buzz_ok(in, quiet, hlab_showing(), haptic_busy(), now_ms, last_plug_buzz)) {
                    last_plug_buzz = now_ms;
                    ui_micro_buzz("Purr, quick", false);
                }
            }
            if (MILESTONE >= 4) {
                // Wi-Fi while resting (18 Dec, to save battery, cam_rest_wifi): plugged in or
                // awake on; on battery the time on, off (screen dark) off but up for 25 s every 5 minutes to ask
                // the bridge for a camera alert, 9:30 PM to 7 AM up once an hour for the log and a waiting
                // build only (20 Dec): no alert, no screen, no sound. REST_WIFI_OFF (battery
                // test) treats the time like off. An unset clock isn't quiet here, so Wi-Fi can set it.
                bool base = p.usb || !WIFI_ONLY_WHEN_CHARGING;
                int stage = s_screen == SCREEN_AWAKE ? CAM_STAGE_AWAKE : s_screen == SCREEN_DOZING ? CAM_STAGE_ZZZ : CAM_STAGE_DOT;
                bool quiet = time(NULL) > 1700000000 && cam_quiet_now();   // the same quiet hours as the alerts
                cam_wifi_t rw = cam_rest_wifi(!p.usb, stage, quiet, REST_WIFI_OFF);
                // Bluetooth nudges (19 Dec; ble_logic.h): with the Mac linked, the
                // time and off keep Wi-Fi off and bring it up only when the Mac has something
                // (plus a safety check every 30 min). No link: exactly the rules above.
                ble_run(!p.usb && stage != CAM_STAGE_AWAKE);   // on battery, resting only (19 Dec)
                bool linked = ble_mac_linked();
                static int8_t linked_was = -1;
                rw = ble_rest_wifi(rw, !p.usb, stage, linked);
                // Off by day keeps Wi-Fi on lightly (21 Dec; dot_nap_logic.h), while the Mac at home answers
                static int64_t light_heard;
                if (stage != CAM_STAGE_DOT || (sync_connected() && !sync_away() && mac_online())) light_heard = now_ms();
                bool light = base && dot_light_ok(rw == CAM_WIFI_CHECK, stage == CAM_STAGE_DOT, linked, REST_WIFI_OFF, now_ms() - light_heard);
#if CONFIG_PUFFS_LIVE_VOICE
                // the Mac is off, and Puffs hears Google itself (nest.c, 22 Dec): it stays light for that too
                if (!light && base && rw == CAM_WIFI_CHECK && stage == CAM_STAGE_DOT && !linked && !REST_WIFI_OFF && !sync_away())
                    light = nest_light(now_ms() - light_heard);
#endif
                if (light && !s_dot_light) { batlog("off: Wi-Fi stays on, lightly"); watch_camera_check(); }
                if (!light && s_dot_light && rw == CAM_WIFI_CHECK && stage == CAM_STAGE_DOT) batlog("off: Mac not reached, back to a check every 5 minutes");
                s_dot_light = light;
                if (light) rw = CAM_WIFI_ON;
                bool want = base && rw == CAM_WIFI_ON;
                static int64_t cam_check_at, cam_window_until, cam_window_from;
                static bool cam_asked;
                static int cam_done_at;
                bool night = base && rw == CAM_WIFI_NIGHT;
                static bool night_was;
                static int night_checks, night_oks;
                watch_night(night);
                if (night != night_was) { night_was = night; cam_check_at = cam_window_until = 0; }   // each starts its own wait
                int64_t every = night ? NIGHT_CHECK_MS : ble_check_every_ms(linked, CAM_CHECK_MS);
                if (linked_was >= 0 && linked != linked_was) {
                    batlog(linked ? "bluetooth: Mac linked" : stage == CAM_STAGE_AWAKE ? "bluetooth: off (awake)" : "bluetooth: link lost");
                    cam_check_at = linked ? now_ms() + every : now_ms();   // lost it: check now, something may be waiting
                }
                linked_was = linked;
                int nudge = 0;
                bool merged = false;
                if (ble_take_nudge(&nudge, &merged)) {
                    char l[48];
                    snprintf(l, sizeof(l), "bluetooth nudge: %s%s", ble_kind_name(nudge), merged ? " (same window)" : "");
                    batlog(l);
                    if (nudge == BLE_KIND_ALERT) watch_poll_soon();
                    if (nudge == BLE_KIND_BUILD || nudge == BLE_KIND_DONE || nudge == BLE_KIND_CHECK) mac_status_poll_soon();
                }
                if (base && (rw == CAM_WIFI_CHECK || night)) {
                    if (!cam_check_at) cam_check_at = now_ms() + every;
                    if (now_ms() >= cam_check_at) {
                        cam_check_at = now_ms() + every;
                        cam_window_from = now_ms();
                        cam_window_until = now_ms() + CAM_WINDOW_MS;
                        cam_asked = night;   // at night the cameras aren't asked
                        cam_done_at = watch_camera_checks_done();
                        batlog(night ? "wifi up: hourly check, log and updates only" : "wifi up: camera check");
                        if (night) {
                            night_checks = mac_status_checks();
                            night_oks = s_push_oks;
                            mac_status_poll_soon();   // (the log goes by itself as Wi-Fi comes up)
                        }
                    }
                    if (night && mac_status_checks() != night_checks && s_push_oks != night_oks) cam_window_until = 0;   // both done
                    if (!night && cam_asked && cam_window_until && watch_camera_checks_done() != cam_done_at) {
                        char l[48];   // answered: Wi-Fi off now, not at the end of the window
                        snprintf(l, sizeof(l), "camera check done in %d ms", (int)(now_ms() - cam_window_from));
                        batlog(l);
                        cam_window_until = 0;
                        if (sync_connected() && !sync_away() && stage == CAM_STAGE_DOT && !linked && !REST_WIFI_OFF) {   // through again: Wi-Fi stays on
                            light_heard = now_ms();
                            mac_status_poll_soon();
                            want = true;
                        }
                    }
                    if (nudge && !night) {   // the window the nudge asked for; a camera nudge asks for the picture once up
                        if (now_ms() >= cam_window_until) cam_asked = nudge != BLE_KIND_CAMERA;
                        else if (nudge == BLE_KIND_CAMERA) cam_asked = false;
                        cam_done_at = watch_camera_checks_done();   // only a check from here on ends it early
                        cam_window_from = now_ms();
                        cam_window_until = now_ms() + CAM_WINDOW_MS;
                    }
                    if (now_ms() < cam_window_until) {
                        want = true;
                        if (!cam_asked && sync_connected()) {
                            cam_asked = true;
                            cam_done_at = watch_camera_checks_done();
                            watch_camera_check();
                        }
                    }
                } else {
                    cam_check_at = 0;
                    cam_window_until = 0;
                }
                // a build coming in over Wi-Fi keeps it up whatever the screen does (19 Dec: three Wi-Fi
                // flashes broke off "transfer failed" when the rest turned Wi-Fi off mid-fetch)
                if (ota_pulling()) want = true;
                // ...and a new build needs Wi-Fi 60 s after its restart to be kept: resting at night would turn it off first,
                // and the next restart would undo the update (26 Dec: 11 minutes at most, if there's no Wi-Fi here: past
                // 10 an unmarked build with no Wi-Fi gives itself back, ota_guard_logic.h, so it gets the whole 10 to join)
                if (base && ota_settling() && now_ms() < OTA_NO_WIFI_MS + 60000) want = true;
                // what a night check costs (20 Dec): a line a minute after it
                static int64_t n_on, n_say;
                static int n_ms, n_mv0, n_mv1, n_got, n_sent;
                if (!night) n_on = n_say = 0;
                else if (want && !n_on) { n_on = now_ms(); n_mv0 = p.battery_mv; }
                else if (want) n_mv1 = p.battery_mv;
                else if (n_on) {
                    n_ms = (int)(now_ms() - n_on);
                    n_got = mac_status_checks() != night_checks;
                    n_sent = s_push_oks != night_oks;
                    n_on = 0;
                    n_say = now_ms() + 60000;
                }
                if (n_say && now_ms() >= n_say) {
                    char l[128];
                    snprintf(l, sizeof(l), "night check: Wi-Fi on %d.%d s, %d mV before, %d on, %d a minute later, Mac %s, log %s",
                             n_ms / 1000, n_ms / 100 % 10, n_mv0, n_mv1, p.battery_mv, n_got ? "answered" : "didn't answer", n_sent ? "sent" : "not sent");
                    batlog(l);
                    n_say = 0;
                }
                static int8_t wifi_was = -1;
                if (wifi_was >= 0 && want != wifi_was) batlog(want ? "wifi on" : "wifi off");
                wifi_was = want;
                sync_enable(want);
            }
            // battery care: below 3.3 V for ~6 s on battery, finish cleanly and power off
            // (well above the PMU's own 3.0 V cut, so nothing is left half written)
            static int low_n;
            low_n = (p.battery && !p.usb && p.battery_mv > 2500 && p.battery_mv < 3300) ? low_n + 1 : 0;
            if (low_n >= 3) {
                storage_event("battery %d mV: turning off cleanly", p.battery_mv);
                batlog("power off (low battery)");
                batlog_flush();
                audio_set_ambient(false);
                if (audio_note_active()) audio_note_stop(VN_END_BATTERY);
                vTaskDelay(pdMS_TO_TICKS(1500));   // the note's file closes
                storage_drain(2000);
                power_off();
            }
            if (p.battery && !p.usb && p.percent >= 0 && p.percent <= 5) {
                // Close any open recording cleanly before the battery dies.
                ESP_LOGW(TAG, "battery critical (%d%%), stopping capture", p.percent);
                audio_set_ambient(false);
                if (audio_note_active()) audio_note_stop(VN_END_BATTERY);
            }
        }

        STAGE("wake/sleep");
        // Wake word (shelf mode): listen only when idle, not muted, and (by
        // default) plugged in. A voice ask ends itself after a pause.
        if (MILESTONE >= 5) {
            // on battery too (11 Dec: "Hey Puff" always, worth the battery),
            // down to WAKE_LOW_PCT, where it stops so the battery lasts for an ask
            wake_arm(talk == TALK_IDLE && !audio_note_active() && wake_enabled() &&
                     (plugged || !WAKE_PLUGGED_ONLY || wake_on_battery(batt_pct)));
        }
        // Hands-free conversation (9 Dec): while Messages is open and
        // quiet, speaking starts an ask (with the moment before kept) and a
        // pause sends it. Never while a reply is pending or typing out; the
        // chat's own 20 s idle close ends it. Separate from Always on: only
        // the chat is kept.
        {
            static int64_t hf_after;
            if (talk != TALK_IDLE) hf_after = now_ms() + 1200;   // let the reply settle first
            static bool hf_chimed;   // the "your turn" chime once each time it starts listening
            static int64_t hf_open_at;   // when the mic opened after the chime
            static int hf_base = -1, hf_peak;   // the voice count when the mic opened (the chime's echo), the most since
            // a swipe, a panel or Messages opening ends the home conversation
            if (home_conv_until && (nav_panel_open() || nav_chat_open() || s_screen != SCREEN_AWAKE)) home_conv_until = 0;
            {   // the answer set up a watch: once Puffs has said the plan, Cancel / Watch it (9 Dec)
                static char prop_shown[16];
                const char *wid = talk_result_watch();
                if (*wid && strcmp(wid, prop_shown) && talk == TALK_IDLE && nav_chat_open()) {
                    // in the chat: never taken out of it (10 Dec); the plan is in Puffs' reply,
                    // Cancel / Watch it go under it (11 Dec: all of it in the chat)
                    strlcpy(prop_shown, wid, sizeof(prop_shown));
                    watch_propose(wid, talk_heard(), talk_result_plan());
                } else if (*wid && strcmp(wid, prop_shown) && talk == TALK_IDLE && !avatar_reply_busy() && !ask_dismissed && nav_still()) {
                    strlcpy(prop_shown, wid, sizeof(prop_shown));
                    avatar_talk_clear();
                    home_conv_until = 0;
                    watch_propose(wid, talk_heard(), talk_result_plan());
                }
                // an email draft written in the reply: shown to read and change, in
                // the chat too (11 Dec: show it, don't read it out)
                static char draft_shown[24];
                const char *did = talk_result_draft();
                if (*did && strcmp(did, draft_shown) && talk == TALK_IDLE && !avatar_reply_busy() && nav_still()) {
                    strlcpy(draft_shown, did, sizeof(draft_shown));
                    // the email stays in Messages, as Puffs' bubble (11 Dec: no Watching screen)
                    home_conv_until = 0;
                    if (!nav_chat_open()) nav_chat_show();
                    s_draft_turn = true;
                    s_draft_until = 0;
                    ESP_LOGI(TAG, "draft %s shown in Messages: %d s to say changes", did, DRAFT_FOLLOWUP_MS / 1000);
                }
            }
            if (watch_active()) home_conv_until = 0;   // Watching has the mic
            if (s_boot_ended) home_conv_until = 0;   // BOOT ended it: no home follow-up either
            bool home_hf = MILESTONE >= 5 && !watch_active() && talk == TALK_IDLE && !audio_note_active() && now_ms() < home_conv_until;
            // a turn happened since Chat opened (or this is home's follow-up): the
            // mic opens quietly; the rising notes only start a conversation (9 Dec)
            static bool hf_turned;
            if (talk != TALK_IDLE) hf_turned = true;
            else if (!nav_chat_open() && !home_conv_until) hf_turned = false;
            // Messages listens only as the follow-up to an ask: swiping it open just
            // shows the history, no mic, arc or chime (10 Dec)
            bool ready = home_hf || (MILESTONE >= 5 && !s_boot_ended && !watch_active() && talk == TALK_IDLE && !audio_note_active() && hf_turned && nav_chat_ready_for_voice());
            // the mics are open only while something may listen: a turn, or a follow-up window
            // open or coming (battery, 17 Dec); closed, nothing reads them
            // turn by turn (17 Dec): not while it speaks, unless talking over is built
#if CONFIG_PUFFS_TALK_OVER
            audio_mic_hold(AUDIO_MIC_MAIN, ready || talk != TALK_IDLE);
#else
            audio_mic_hold(AUDIO_MIC_MAIN, ready || take_on || talk == TALK_ASKING);
#endif
            static int64_t chat_hf_until;   // Messages: 2.5 s to start talking after the chime
            static bool chat_hf_over;
            if (!ready) { hf_chimed = false; chat_hf_over = false; }
            // never over its own voice, and in chat never while the chime still plays: the mic opens once
            // it has played out, plus the turn-by-turn 150 ms (17 Dec)
            bool hf = ready && now_ms() > hf_after && !(chat_hf_over && !home_hf) && audio_speaker_quiet(150) && audio_chime_done(150);
            if (hf && !hf_chimed) {
                hf_chimed = true;
                // Messages: every turn starts with the listening chime, just before the arc
                // (11 Dec; was quiet after the first turn). Home's follow-ups stay quiet
                // (9 Dec: chimes only start and end a conversation); the arc shows at once either way.
                bool quiet = home_hf;
                listening_began();
                if (!quiet) audio_chime_loud(true);   // a new conversation: "I'm listening"
                hf_after = now_ms() + (quiet ? 200 : audio_chime_settle_ms());   // the mics don't take the chime or the last word for you speaking
                hf_open_at = hf_after;
                hf_base = -1;   // read when the mic opens
                hf_peak = 0;
                if (s_draft_turn) s_draft_until = hf_after + DRAFT_FOLLOWUP_MS;
                s_draft_turn = false;
                chat_hf_until = hf_after + FOLLOWUP_MS;
                if (s_draft_until > chat_hf_until) chat_hf_until = s_draft_until;
                // home: 2.5 s to start talking, counted from the end of the chime (9 Dec)
                if (home_hf && home_conv_until < hf_after + FOLLOWUP_MS) home_conv_until = hf_after + FOLLOWUP_MS;
                ESP_LOGI(TAG, "hands-free: %s, mic open at +%d ms, window until +%lld ms%s", quiet ? "follow-up turn, no chime" : "chime",
                         quiet ? 200 : audio_chime_settle_ms(), (long long)((home_hf ? home_conv_until : chat_hf_until) - now_ms()), home_hf ? " (home)" : "");
                hf = false;
            }
            // nobody started talking: stop listening until the next answer. The
            // voice count leaks down slowly after you've talked (13.7 s of it at
            // the window's start, 10 Dec log), so "under 300 ms" never came and
            // the arc stayed for 18 s: now measured from when the mic
            // opened, and 3 s past the window it closes anyway.
            if (hf && !home_hf && now_ms() > chat_hf_until &&
                (audio_voice_run_ms() < 300 || audio_voice_run_ms() - (hf_base < 0 ? 0 : hf_base) < 300 ||
                 now_ms() > chat_hf_until + 3000)) {
                chat_hf_over = true;
                hf = false;
                ESP_LOGI(TAG, "hands-free (Messages): no follow-up in the window, stopped listening (the chat stays open; voice count %d ms)",
                         audio_voice_run_ms());
            }
            // the arc and bars show with the chime, not when the mic opens 500 ms later (16 Dec:
            // the equalizer showed late: they waited for it and the turn ended
            // on "What's"); the voice count still starts once the chime has rung out
            bool listen_ui = ready && hf_chimed && !(chat_hf_over && !home_hf);
            listen_ui_home = listen_ui && home_hf;
            listen_ui_chat = listen_ui && !home_hf;
            nav_chat_handsfree((listen_ui && !home_hf) || live_chat_listening());   // (a live call: Messages' mic pulses while it hears you)
            {   // Messages was listening and you swiped it away: the falling "stopped" beep (9 Dec)
                static bool chat_listening;
                bool now_listening = hf && !home_hf;
                if (chat_listening && !now_listening && !nav_chat_open() && talk == TALK_IDLE) {
                    ESP_LOGI(TAG, "hands-free (Messages): swiped away, stopped listening");
                    end_chime();
                }
                chat_listening = now_listening;
                chat_listening_now = now_listening && nav_chat_open();
            }
            home_listening = hf && home_hf;   // the mic badge and bars say it, no text (9 Dec)
            // a real start of speech, not a bump, a cough or the chime itself: the
            // voice must have begun after the mic opened (the follow-up was ending
            // at once, the chime counted as you talking, 9 Dec)
            // The voice count leaks down slowly, so the chime left some in it and a
            // reply right after added to that: the old "began after the mic
            // opened" test then never passed (the window closed while you spoke,
            // 9 Dec). Now: 0.6 s of voice more than there was when the mic opened.
            if (hf && hf_base < 0) {
                int64_t late = now_ms() - hf_after;   // the chime ran longer: the window counts from the mic opening
                if (late > 0) { chat_hf_until += late; if (s_draft_until) s_draft_until += late; hf_open_at = now_ms(); }
                hf_base = audio_voice_run_ms();
                ESP_LOGI(TAG, "hands-free: mic open, voice count from the chime %d ms", hf_base);
            }
            if (hf && audio_voice_run_ms() - hf_base > hf_peak) hf_peak = audio_voice_run_ms() - hf_base;
            if (hf && audio_voice_run_ms() >= 600 && audio_voice_run_ms() - hf_base >= 600) {
                hf_after = now_ms() + 2000;   // one ask per utterance
                ESP_LOGI(TAG, "hands-free: you started talking%s, %lld ms after the mic opened", home_hf ? " (home)" : "",
                         (long long)(now_ms() - hf_open_at));
                app_post(EV_WAKE_WORD, home_hf ? 4 : 2);
            }
            if (home_conv_until && now_ms() >= home_conv_until && talk == TALK_IDLE) {
                home_conv_until = 0;
                home_listening = false;
                if (shown == MOOD_ASKING) {   // bars and badge go with the beep, not a loop later
                    ESP_LOGI(TAG, "mic badge and bars hidden (follow-up window over)");
                    avatar_set_mood(MOOD_IDLE);
                    shown = MOOD_IDLE;
                }
                end_chime();   // "stopped listening": the same two notes, falling
                ESP_LOGI(TAG, "home conversation: no follow-up, stopped listening (most voice heard %d ms, needs 600)", hf_peak);
            }
            if (reply_until && avatar_reply_busy()) reply_until = now_ms() + 3000;   // still speaking: keep it, then 3 s
            if (reply_until && now_ms() >= reply_until && talk == TALK_IDLE) {
                reply_until = 0;
                avatar_talk_clear();
            }
        }
        // swiping Messages away while it talks stops the voice at once (9 Dec)
        {
            static bool chat_was_open;
            bool open = nav_chat_open();
            // swiping the chat away always ends the conversation with the falling notes
            // (10 Dec): listening, talking or idle after the answer
            if (chat_was_open && !open) {
                bool timed_out = nav_chat_take_timed_out();   // closed itself after 20 s idle: quietly
                ESP_LOGI(TAG, "Messages closed%s (talk %d)", timed_out ? " by itself, no chime" : ": end chime", (int)talk);
                // only when it was listening or talking: idle after the answer, a swipe is
                // silent (11 Dec)
                if (!timed_out && talk != TALK_IDLE) end_chime();
            }
            if (talk == TALK_ASKING && chat_was_open && !open && !ask_swiped) {
                // swiped away while it listened (a press in the chat): the mic and
                // arc stop now and nothing is sent (10 Dec; found by the tests)
                ask_swiped = true;
                ESP_LOGI(TAG, "Messages swiped away while listening: cancelled");
            }
            if ((talk == TALK_SPEAKING || talk == TALK_WAITING) && chat_was_open && !open) {
                talk_hush();          // no more voice
                ask_dismissed = true; // and the answer doesn't come back on screen (it's still saved)
                ESP_LOGI(TAG, "Messages swiped away: this answer is dropped (still saved)");
            }
            chat_was_open = open;
            // once a swipe (or Messages) dismissed the answer, the rest of it still
            // streams in quietly: that's home again, so the next swipe opens the
            // drawer instead of being taken as another cancel (9 Dec)
            s_speaking_now = (!ask_dismissed && (talk == TALK_SPEAKING || talk == TALK_WAITING || avatar_reply_busy())) ||
                             (talk == TALK_ASKING && !nav_chat_open()) || home_listening;
            if (s_speaking_now) voicechat_wake();   // Voice chat (beta): the small pal's bob
            {   // the battery every 10 s while the pal speaks (the speaker's peaks are the
                // biggest draw; two crashes on battery mid-reply, 13 Dec), kept in events.log
                static int64_t batt_at;
                int64_t now_ms = esp_timer_get_time() / 1000;
                if (talk == TALK_SPEAKING && now_ms - batt_at >= 10000) {
                    batt_at = now_ms;
                    power_status_t bp = power_read();
                    if (!bp.usb) storage_event("speaking on battery: %d mV", bp.battery_mv);
                }
            }
            // a swipe up on home while the pal speaks: stop the voice, the falling
            // notes, and stay home; the drawer doesn't open (9 Dec).
            // While it listens (an ask, or the follow-up window) the same swipe
            // cancels the dictation: the mic stops and nothing is sent (9 Dec)
            if (nav_take_swipe_hush()) {
                if (talk == TALK_ASKING) {
                    size_t n;
                    audio_ptt_end(&n);
                    if (!talk_busy()) audio_ptt_release();   // nothing left to send it
                    if (shown == MOOD_ASKING) { avatar_set_mood(MOOD_IDLE); shown = MOOD_IDLE; }
                    end_chime();
                    avatar_talk_fly_away();
                    ask_tap = tap_end = false;
                    ask_dismissed = true;
                    talk_finish(0);   // 0 = cancelled quietly
                    talk = TALK_WAITING;
                    nav_chat_released();
                    ESP_LOGI(TAG, "swiped up while listening: dictation cancelled, nothing sent");
                } else if (talk == TALK_IDLE && home_listening) {
                    home_conv_until = 0;
                    home_listening = false;
                    if (shown == MOOD_ASKING) { avatar_set_mood(MOOD_IDLE); shown = MOOD_IDLE; }
                    end_chime();
                    avatar_talk_fly_away();   // the last answer flies off too
                    reply_until = 0;
                    ESP_LOGI(TAG, "swiped up in the follow-up window: stopped listening");
                } else {
                    talk_hush();
                    ask_dismissed = true;
                    end_chime();
                    avatar_talk_fly_away();   // the bubbles fly off the top; the words stop typing and are forgotten
                    home_conv_until = 0;    // and no follow-up: back to the plain pal (9 Dec)
                    home_listening = false;
                    reply_until = 0;
                    ESP_LOGI(TAG, "swiped up while talking: stopped, cleared, stayed home");
                }
            }
        }
        if (talk == TALK_ASKING && ask_by_voice) {
            int64_t t = now_ms() - ask_started;
            uint32_t quiet = audio_quiet_ms();
            if (t > 700 && quiet < 200) ask_heard_voice = true;   // past the wake word itself
            // Across the room (wake word) the voice can stay under the level
            // detector while the Mac still writes the words down: a live
            // caption of 8+ characters counts as speech too, and the words
            // stopping for 1.5 s ends it (the tail of the word alone gives ~3).
            static size_t cap_len;
            static int64_t cap_at;
            static bool cap_voice;
            static int64_t cap_ask;
            if (cap_ask != ask_started) { cap_ask = ask_started; cap_len = 0; cap_at = now_ms(); cap_voice = false; }   // a new ask
            // "changed" by the words themselves, not their length: past 200 bytes the
            // length stops moving while you talk (11 Dec: dictations cut at 17 and 22 s)
            const char *pt = talk_partial();
            size_t cl = strlen(pt);
            static uint32_t cap_hash;
            uint32_t hsh = 2166136261u;
            for (const char *q = pt; *q; q++) hsh = (hsh ^ (uint8_t)*q) * 16777619u;
            if (cl != cap_len || hsh != cap_hash) { cap_len = cl; cap_hash = hsh; cap_at = now_ms(); }
            if (!ask_tap && !ask_handsfree && t > 700 && cl >= 8 && !cap_voice) {   // wake-word asks only
                cap_voice = true;
                if (!ask_heard_voice) ESP_LOGI(TAG, "ask: voice heard through the live caption (%u chars)", (unsigned)cl);
                ask_heard_voice = true;
            }
            // the Mac's live words come in every 0.8 to 1.9 s while you talk (9 Dec
            // log), so "unchanged for 1.5 s" happened mid-sentence: 2.5 s now
            bool cap_quiet = cap_voice && now_ms() - cap_at >= 2500 && quiet >= 600;
            // the Mac's words stopped for 3 s: you're done, even if the room is
            // never quiet (10 Dec: a follow-up with a noisy room ran 15 s
            // and was then thrown away)
            // ...but not while the mics still hear you: on a long dictation the Mac's
            // live words slow down (one every 1.6 s at 40 s), and a sign-off was cut
            // off mid-word (11 Dec); a room that's never quiet still ends at 5 s
            bool cap_stalled = cl >= 8 && t > 3000 && now_ms() - cap_at >= 3000 &&
                               (quiet >= 600 || now_ms() - cap_at >= 5000);
            // Once you've started, only a real pause ends it: 1.2 s under the
            // level detector, and the Mac's live words not still growing (soft
            // syllables and breaths between phrases dip under the detector;
            // 900 ms alone cut people off mid-sentence, 9 Dec)
            // follow-ups get 1.6 s: people pause to think mid-reply (10 Dec: cut off)
            const uint32_t end_quiet = ask_handsfree ? 1600 : WAKE_END_SILENCE > 1200 ? WAKE_END_SILENCE : 1200;
            bool words_growing = cl > 0 && now_ms() - cap_at < 2000;
            bool done = (ask_heard_voice && quiet >= end_quiet && !words_growing) ||
                        cap_quiet || cap_stalled || t >= WAKE_MAX_MS;   // a press too: 58 s (was 15, 11 Dec)
            bool nothing = !ask_heard_voice && t >= (ask_tap ? 15000 : WAKE_NO_SPEECH);
            if (tap_end) {   // second press: send what you said, or cancel if nothing yet
                if (ask_heard_voice) done = true; else nothing = true;
                s_boot_ended = true;   // and the conversation ends here: nothing listens again by itself
                home_conv_until = 0;
                ESP_LOGI(TAG, "BOOT press: %s; conversation ended (no follow-up listening)", ask_heard_voice ? "send now" : "cancelled");
            }
            // hands-free: Messages closed (swiped away): stop listening, send nothing.
            // 20 s that never pause: send what was said if the Mac heard words, else nothing
            if (ask_swiped || (ask_handsfree && ((!ask_home && !nav_chat_open()) || (ask_home && nav_panel_open())))) {
                ESP_LOGI(TAG, "%s: stopped listening (Messages closed)", ask_handsfree ? "hands-free" : "ask");
                nothing = true;
                done = false;
                tap_end = false;
            } else if (ask_handsfree && t >= WAKE_MAX_MS) {
                ESP_LOGI(TAG, "hands-free: %.0f s without a pause, %s", WAKE_MAX_MS / 1000.0, cl >= 8 ? "sending what was said" : "nothing heard");
                if (cl >= 8) done = true; else nothing = true;
            }
            if (done || nothing) {
                size_t n;
                audio_ptt_end(&n);
                    if (!talk_busy()) audio_ptt_release();   // nothing left to send it
                ESP_LOGI(TAG, "ask: %s after %lld ms, %u samples (voice heard %d, quiet %u ms, words last changed %lld ms ago)",
                         nothing ? "cancelled, nothing sent" : "sent", t, (unsigned)n, ask_heard_voice, (unsigned)quiet,
                         now_ms() - cap_at);
                // how it ended, on record even on battery (16 Dec: a follow-up sent only
                // "What's..." while the keychain was off USB, and nothing said why)
                const char *why = tap_end ? "BOOT press"
                                : ask_swiped || (ask_handsfree && nothing && t < WAKE_MAX_MS) ? "Messages closed"
                                : t >= WAKE_MAX_MS ? "max length"
                                : nothing ? "no speech"
                                : ask_heard_voice && quiet >= end_quiet && !words_growing ? "pause after voice"
                                : cap_quiet ? "live words stopped"
                                : cap_stalled ? "live words stalled" : "other";
                storage_event("ask ended (%s, %s): %lld ms, %u samples, voice heard %d, quiet %u ms, %u chars of live words",
                              why, ask_home ? "home follow-up" : ask_handsfree ? "hands-free" : ask_tap ? "BOOT" : "wake word",
                              t, (unsigned)n, ask_heard_voice, (unsigned)quiet, (unsigned)cl);
                if (shown == MOOD_ASKING) {   // bars and badge go with the beep
                    ESP_LOGI(TAG, "mic badge and bars hidden (%s)", nothing ? "nothing to send" : "ask sent");
                    avatar_set_mood(nothing ? MOOD_IDLE : MOOD_WORKING);
                    shown = nothing ? MOOD_IDLE : MOOD_WORKING;
                }
                end_chime();   // "stopped listening", every time (9 Dec)
                // silence ends with the falling beep alone, no "didn't catch
                // that" (9 Dec: not speaking is a choice, not a failure)
                ask_tap = tap_end = false;
                talk_finish(nothing ? 0 : n);   // 0 = cancelled quietly
                talk = TALK_WAITING;
                nav_chat_released();
                if (!nothing && !nav_chat_open() && voices_chat_replies() && !ask_handsfree && !ask_dismissed) {
                    ESP_LOGI(TAG, "ask: sent, Messages in");   // one chat (10 Dec)
                    nav_chat_show();
                }
            }
        }

        // Deep sleep on battery (see pwrsleep.h): after dozing a while, or
        // soon after a motion wake that nobody followed up on.
        // While "Hey Puff" listens on battery it never deep-sleeps (the screen
        // just goes dark); at WAKE_LOW_PCT the old deep sleep comes back.
        {
            static bool low_said;
            bool low = on_battery && wake_enabled() && batt_pct >= 0 && batt_pct <= WAKE_LOW_PCT;
            if (low && !low_said) {
                low_said = true;
                ESP_LOGW(TAG, "battery %d%%: \"Hey Puff\" off until it's charged; deep sleep when idle", batt_pct);
                storage_event("battery %d%%: wake word off, deep sleep back on", batt_pct);
                avatar_set_status("Battery low: Hey Puff is off");
                status_until = now_ms() + 8000;
                audio_error_cue();
            }
            if (!on_battery) low_said = false;
        }
        if (on_battery && MILESTONE >= 1 && talk == TALK_IDLE &&
            !audio_note_active() && !syncing && !wake_on_battery(batt_pct)) {
            int64_t idle = now_ms() - s_last_activity;
            bool dozed_long = REST_DEEP_SLEEP && s_screen != SCREEN_AWAKE &&
                              idle > (int64_t)CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000 + DEEP_SLEEP_AFTER_DOZE_MS;
            // the floor with deep sleep off (battery test): resting at REST_SLEEP_PCT or less still sleeps
            bool low_rest = !REST_DEEP_SLEEP && s_screen != SCREEN_AWAKE && batt_pct >= 0 && batt_pct <= REST_SLEEP_PCT &&
                            idle > (int64_t)CONFIG_PUFFS_SCREEN_TIMEOUT_SEC * 1000;
            bool idle_motion_wake = REST_DEEP_SLEEP && woke == WAKE_MOTION && !used_since_boot &&
                                    now_ms() - booted_at > MOTION_WAKE_GRACE_MS;
            if (dozed_long || idle_motion_wake || low_rest) {
                const char *why = dozed_long ? "dozed long" : low_rest ? "low battery" : "no motion";
                storage_event("deep sleep (%s), battery %d mV", why, power_read().battery_mv);
                char b[48];
                snprintf(b, sizeof(b), "deep sleep (%s)", why);
                batlog(b);
                batlog_flush();
                storage_drain(2000);
                pwrsleep_now();
            }
        }

        // The chat went back to the pal (swipe up, ~20 s idle, doze): that
        // conversation's log file is finished; the next answer starts a new one.
        if (MILESTONE >= 5 && talk == TALK_IDLE && !nav_chat_open() && talk_conversation_active())
            talk_conversation_end();

        STAGE("always-on");
        avatar_set_always_on(MILESTONE >= 3 && audio_ambient_enabled() && !nav_panel_open());   // ring and band on home only
        STAGE("avatar");
        avatar_tick();
        STAGE("nav");
        nav_tick();
        watch_tick();
        cam_alert_tick();
        STAGE("draw");
        draw_tick();
        remind_tick();
        STAGE("music");
        music_tick();
        STAGE("screen");
        // any touch (a tap, a swipe up to Apps or down to Settings) wakes the
        // screen to your brightness, and counts as use (9 Dec)
        if (lv_display_get_inactive_time(NULL) < 400) {
            if (s_screen != SCREEN_AWAKE) ESP_LOGI(TAG, "screen: touched while dozing");
            screen_wake();
        }
        if (pwrsleep_light_touch()) line_woke();   // (it let go for the new minute just then)
        screen_maybe_sleep(audio_note_active() || syncing || talk != TALK_IDLE || now_ms() < home_conv_until);
        if (ota_take_close()) {   // an install wants the room the open app holds, resting (ota.c, 26 Dec)
            // woken since it asked: the app stays; an install taken (27 Dec) closes it awake too, never in a talk
            bool resting = talk == TALK_IDLE && (s_screen != SCREEN_AWAKE || ota_close_any());
            if (resting) nav_close_extras();   // as a pull down closes it: the panel's own close, no speaker call
            ota_close_done(resting);
        }
        rest_tick();
        line_note();
#if CONFIG_PUFFS_TEST_HOOKS
        {   // for the Mac's tests (GET /api/test/state)
            static int64_t last_pass;
            int64_t t = now_ms();
            int pass_ms = last_pass ? (int)(t - last_pass) : 0;
            last_pass = t;
            g_test_main.talk = talk;
            g_test_main.screen = s_screen;
            g_test_main.mood = shown;
            g_test_main.arc = shown == MOOD_ASKING;
            g_test_main.mic_recording = talk == TALK_ASKING;
            g_test_main.home_listening = home_listening;
            g_test_main.chat_listening = chat_listening_now;
            g_test_main.followup = now_ms() < home_conv_until;
            g_test_main.voice_run_ms = audio_voice_run_ms();
            if (pass_ms > g_test_main.loop_ms_max) g_test_main.loop_ms_max = pass_ms;
        }
#endif
        // Off on battery naps (20 Dec): light sleep in 2 s naps (pwrsleep_nap). A pick-up, a
        // touch or the rest button wakes it at once; between naps the loop runs one pass and the other
        // tasks get 40 ms (the talk button's expander poll, the log tick, the 5-minute camera check,
        // which turns Wi-Fi on and so stops the naps until it's off again). Only with nothing going on.
        static int64_t dot_since, light_hold;
        static int dot_stage;
        if (s_screen == SCREEN_AWAKE) dot_since = 0;
        else if (!dot_since || dot_stage != (int)s_screen) dot_since = now_ms();
        dot_stage = s_screen;
        bool dot_idle = talk == TALK_IDLE && !s_speaking_now && !audio_note_active() && !syncing &&
                       !(avatar_rest_stage() == 3 && !s_panel_off) &&   // the panel powers down first
                       !s_rest_req && !haptic_busy() && !reply_until && now_ms() >= home_conv_until;
        if (dot_nap_ok(s_screen == SCREEN_OFF, on_battery, dot_since ? now_ms() - dot_since : 0, sync_enabled(),
                       ota_pulling(), dot_idle,
                       strcmp(ble_state_name(), "off") == 0, (int)lv_display_get_inactive_time(NULL)) &&
            bsp_display_lock(0) == ESP_OK) {
            audio_rest();   // the speaker's codec too, once the amplifier is off
            nap_wake_t w = pwrsleep_nap(DOT_NAP_MS);
            bsp_display_unlock();
            s_loop_at = esp_timer_get_time();   // asleep on purpose, not frozen
            if (w == NAP_TOUCH) line_woke();
            if (w != NAP_NONE) {
                vTaskDelay(pdMS_TO_TICKS(40));
                continue;
            }
        }
        // ...and by day it keeps Wi-Fi on lightly (s_dot_light, above): the chip sleeps by itself between beacons, and a pick-up,
        // a touch, a button, an alert or any event brings everything back before the loop acts on it
        // Never while the time shows (31 Dec; it did since 30 Dec): asleep, only the touch line tells of a tap, and one that also
        // jolted the motion sensor was taken for a movement and lost
        bool light = s_dot_light && sync_connected() && now_ms() >= light_hold && !rest_level_saving() && !first_room_due() && !cam_alert_waiting() && !sonos_test_on() &&   // (the silent test looks at each mute four times a second)
                     dot_nap_ok(s_screen == SCREEN_OFF, on_battery, dot_since ? now_ms() - dot_since : 0, false, ota_pulling(), dot_idle,
                                strcmp(ble_state_name(), "off") == 0, (int)lv_display_get_inactive_time(NULL));
        if (light != pwrsleep_light_on()) pwrsleep_light(light);
        if (pwrsleep_light_on()) {
            audio_rest();
            pwrsleep_light_wait(DOT_LIGHT_PASS_MS);
            s_loop_at = esp_timer_get_time();
            if (pwrsleep_light_pin() || uxQueueMessagesWaiting(s_events) || cam_alert_waiting()) {
                pwrsleep_light(false);
                light_hold = now_ms() + DOT_LIGHT_HOLD_MS;
                if (pwrsleep_light_touch()) line_woke();
            }
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
