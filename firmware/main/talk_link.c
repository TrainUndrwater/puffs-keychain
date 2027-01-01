#include "talk_link.h"
#include <stdatomic.h>
#include <stdint.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "live.h"
#include "live_rtc.h"
#include "motion.h"
#include "sdkconfig.h"
#include "sync.h"
#include "talk_hold_logic.h"
#include "use_log.h"

#if CONFIG_PUFFS_LIVE_VOICE
#define TICK_MS  200
#define FRESH_MS 8000   // the kept words' sending (10 s at twice the pace, pauses left out) and OpenAI's hearing them

static esp_timer_handle_t s_t;
static atomic_bool s_on, s_practice, s_holding, s_over, s_weak_quiet;
static atomic_bool s_dead;             // (practice)
static atomic_bool s_again_used, s_again_on, s_again_up;   // the talk's second link: had; being made; up
static atomic_llong s_back_at, s_hold_at, s_wifi_at;      // 0: not
static atomic_int s_now_rssi;
static talk_hold_t s_h;
static int s_rssi, s_rssi0;            // the last reading while joined; and at the hold's start
static char s_ap = '-', s_ap0 = '-';
static live_rtc_kept_t s_k0;           // the counts as the hold began
static int s_hold_ms;
static const char *s_how;              // a hold to be logged, once its words are out

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void line(const char *how)
{
    live_rtc_kept_t k;
    live_rtc_kept(&k);
    use_log_keep("talk hold: %d ms, %s; AP %c %d dBm, then AP %c %d dBm; your voice: kept %d ms, sent %d, lost %d, waiting %d", s_hold_ms, how,
                 s_ap0, s_rssi0, s_ap, s_rssi, (k.kept - s_k0.kept) * 20, (k.sent - s_k0.sent) * 20, (k.lost - s_k0.lost) * 20, k.waiting * 20);
    s_how = NULL;
}

static void tick(void *arg)
{
    (void)arg;
    const bool practice = atomic_load(&s_practice);
    const live_state_t st = live_state();
    if (!atomic_load(&s_on) || (!practice && st != LIVE_LISTENING && st != LIVE_LOOKING)) return;
    const int64_t now = now_ms();
    const bool wifi = sync_connected();
    const int rssi = wifi ? sync_rssi() : 0;
    const int64_t rx = live_rtc_rx_ms();
    int64_t sound = practice ? (wifi && !atomic_load(&s_dead) ? 0 : now - s_h.since) : rx ? now - rx : 0;
    const bool again = atomic_load(&s_again_on);
    if (again && (!atomic_load(&s_again_up) || (!rx && !practice))) sound = now - s_h.since;   // (the old link's last sound says nothing)
    int64_t ended = 0;
    const bool carried = motion_carried(&ended);
    const hold_ev_t e = talk_hold_step(&s_h, now, wifi, rssi, practice ? sound : live_rx_age_ms(), sound,
                                       again || carried || (ended && now - ended < HOLD_MOVED_MS));
    atomic_store(&s_holding, s_h.on);
    atomic_store(&s_hold_at, s_h.on ? s_h.since : 0);
    atomic_store(&s_now_rssi, rssi);
    if (!wifi) atomic_store(&s_wifi_at, 0);
    else if (!atomic_load(&s_wifi_at)) atomic_store(&s_wifi_at, now);
    // up only after the hold ran out is back too (31 Dec: else every word was kept to the end of the talk and none sent)
    const bool late = again && atomic_load(&s_again_up) && e == HOLD_NONE && !s_h.over;
    if (e == HOLD_BACK || late) atomic_store(&s_again_on, false);
    if (late) { atomic_store(&s_back_at, now); use_log_keep("talk hold: the new link came up after the hold ran out"); }
    atomic_store(&s_over, s_h.over);
    atomic_store(&s_weak_quiet, talk_keep_voice(wifi, s_h.on, rssi, sound));
    if (e == HOLD_BEGAN) {
        if (s_how) line(s_how);        // the one before, its words not all out yet
        s_ap0 = s_ap;
        s_rssi0 = s_rssi;
        live_rtc_kept(&s_k0);
    }
    if (wifi && rssi) { s_rssi = rssi; s_ap = sync_ap(); }
    if (e == HOLD_BACK || e == HOLD_OVER) {
        s_hold_ms = (int)(now - s_h.since);
        s_how = e == HOLD_BACK ? (again ? "back over a new link" : "back") : "ran out";
        if (e == HOLD_BACK) atomic_store(&s_back_at, now);
    }
    if (s_how) {
        live_rtc_kept_t k;
        live_rtc_kept(&k);
        if (e != HOLD_BACK && (s_h.over || !k.waiting)) line(s_how);
    }
    if (s_h.over) return;              // the talk is ending
    int voiced, quiet;
    unsigned utt;
    live_mic_voice(&voiced, &quiet, &utt);
    sync_talk_tick(rssi, sound, carried, s_h.on, e == HOLD_BEGAN, live_speaking() || (utt && quiet < 400));
}

void talk_link_begin(bool practice)
{
    if (!s_t) {
        const esp_timer_create_args_t a = { .callback = tick, .name = "talk_link", .skip_unhandled_events = true };
        if (esp_timer_create(&a, &s_t) != ESP_OK) { s_t = NULL; return; }
    }
    s_h = (talk_hold_t){ 0 };
    s_how = NULL;
    atomic_store(&s_back_at, 0);
    atomic_store(&s_hold_at, 0);
    atomic_store(&s_wifi_at, 0);
    atomic_store(&s_dead, false);
    atomic_store(&s_again_used, false);
    atomic_store(&s_again_on, false);
    atomic_store(&s_again_up, false);
    atomic_store(&s_holding, false);
    atomic_store(&s_over, false);
    atomic_store(&s_weak_quiet, false);
    atomic_store(&s_practice, practice);
    atomic_store(&s_on, true);
    sync_talk_on(true);
    esp_timer_start_periodic(s_t, TICK_MS * 1000);
}

void talk_link_end(void)
{
    if (!atomic_exchange(&s_on, false)) return;
    esp_timer_stop(s_t);
    vTaskDelay(pdMS_TO_TICKS(20));     // (a tick under way)
    if (s_h.on) { s_hold_ms = (int)(now_ms() - s_h.since); s_how = "the talk ended"; }
    if (s_how) line(s_how);
    atomic_store(&s_holding, false);
    atomic_store(&s_over, false);
    atomic_store(&s_weak_quiet, false);
    sync_talk_on(false);
}

bool talk_link_holding(void) { return atomic_load(&s_holding); }
bool talk_link_over(void) { return atomic_load(&s_over) || !atomic_load(&s_on); }
bool talk_link_fresh(void) { int64_t b = atomic_load(&s_back_at); return b && now_ms() - b < FRESH_MS; }
bool talk_link_keep(void) { return atomic_load(&s_on) && (atomic_load(&s_again_on) || atomic_load(&s_weak_quiet) || !sync_connected()); }
relink_t talk_link_again(bool down)
{
    if (!atomic_load(&s_on)) return RELINK_NO;
    const int64_t now = now_ms(), h = atomic_load(&s_hold_at), w = atomic_load(&s_wifi_at);
    return talk_relink(atomic_load(&s_again_used), h ? now - h : -1, down, w && sync_connected() && !sync_moving() ? now - (h > w ? h : w) : -1,
                       atomic_load(&s_now_rssi));
}
void talk_link_again_begin(void)
{
    atomic_store(&s_again_up, false);
    atomic_store(&s_again_used, true);
    atomic_store(&s_again_on, true);
}
void talk_link_practice_dead(void) { atomic_store(&s_dead, true); }
void talk_link_again_up(void)
{
    if (!atomic_load(&s_again_on)) return;
    atomic_store(&s_dead, false);
    atomic_store(&s_again_up, true);
}
#endif
