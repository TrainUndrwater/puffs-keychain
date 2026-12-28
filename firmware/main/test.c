// Test hooks (CONFIG_PUFFS_TEST_HOOKS, debug builds only): the Mac drives the
// keychain like a person would, without touching it or making a sound in the
// room. tests/device/ on the Mac uses these through /api/test (sync.c):
//   - BOOT presses, touches and swipes, fed in where the real ones come in
//     (buttons.c's poll, the touch screen's LVGL read callback)
//   - audio in place of the mics: a question as 16 kHz PCM, then a quiet
//     noise floor, through the same voice detector, wake-word and ask path
//   - wake-word events, Wi-Fi drops
//   - a state dump: screen, conversation, mic, arc, chimes, bubbles, heap,
//     stacks
#include "ui_touch_tick.h"
#include "test.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "lvgl.h"
#include "bsp/esp-bsp.h"
#include "app.h"
#include "nav.h"
#include "audio.h"
#include "haptic.h"
#include "motion.h"

#if CONFIG_PUFFS_TEST_HOOKS

static const char *TAG = "test";
static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---- BOOT
static volatile int64_t s_boot_until;
static bool s_no_history;   // "history off": the chat starts empty and nothing is saved to the card
bool test_no_history(void) { return s_no_history; }

bool test_boot_down(void) { return now_ms() < s_boot_until; }

// ---- audio in place of the mics
static int16_t *s_pcm;            // PSRAM, mono 16 kHz
static volatile size_t s_pcm_n, s_pcm_pos;
static volatile bool s_fake_mics;  // the room is replaced by a quiet noise floor
static uint32_t s_rng = 12345;

// PUT /api/test/play: a clip played on the speaker as it comes, the real mics
// recorded meanwhile (GET /api/test/record): measures the speaker (10 Dec)
#define TEST_REC_MAX (16000 * 16)
static int16_t *s_rec, *s_play;
static volatile size_t s_rec_n, s_play_n;
static volatile bool s_rec_on;

static void play_task(void *arg)
{
    (void)arg;
    s_rec_n = 0;
    s_rec_on = true;
    vTaskDelay(pdMS_TO_TICKS(300));   // some room before the sound
    audio_speaker_on(true);
    audio_play_raw(s_play, s_play_n);
    vTaskDelay(pdMS_TO_TICKS(500));
    audio_speaker_on(false);
    s_rec_on = false;
    ESP_LOGI(TAG, "played %.1f s, recorded %.1f s", s_play_n / 16000.0, s_rec_n / 16000.0);
    vTaskDelete(NULL);
}

int16_t *test_play_buffer(void)
{
    if (!s_play) s_play = heap_caps_malloc(TEST_REC_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_rec) s_rec = heap_caps_malloc(TEST_REC_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    return s_play && s_rec ? s_play : NULL;
}
size_t test_play_max(void) { return TEST_REC_MAX - 16000; }
bool test_play_start(size_t n)
{
    if (s_rec_on || !s_play) return false;
    s_play_n = n;
    return xTaskCreatePinnedToCore(play_task, "testplay", 4096, NULL, 8, NULL, 1) == pdPASS;
}
const int16_t *test_record(size_t *n) { *n = s_rec_on ? 0 : s_rec_n; return s_rec; }

void test_audio_frame(int16_t *in, int frames, int channels)
{
    if (s_rec_on && s_rec)   // the real mics, before any test audio replaces them
        for (int i = 0; i < frames && s_rec_n < TEST_REC_MAX; i++) s_rec[s_rec_n++] = in[i * channels];
    size_t n = s_pcm_n, pos = s_pcm_pos;
    if (!s_fake_mics && pos >= n) return;   // the real mics
    for (int i = 0; i < frames; i++) {
        int16_t v;
        if (pos < n) v = s_pcm[pos++];
        else {   // about -62 dBFS of soft noise: a quiet room
            s_rng = s_rng * 1103515245u + 12345u;
            v = (int16_t)((int)((s_rng >> 16) & 63) - 32);
        }
        for (int c = 0; c < channels; c++) in[i * channels + c] = v;
    }
    s_pcm_pos = pos;
}

bool test_pcm_load(const int16_t *pcm, size_t n)
{
    if (n > TEST_PCM_MAX) n = TEST_PCM_MAX;
    if (!s_pcm) s_pcm = heap_caps_malloc(TEST_PCM_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_pcm) return false;
    s_pcm_n = 0;   // stop playing the old one first
    s_pcm_pos = 0;
    memcpy(s_pcm, pcm, n * sizeof(int16_t));
    s_pcm_n = n;
    ESP_LOGI(TAG, "audio in: %.1f s", n / 16000.0);
    return true;
}
int16_t *test_pcm_buffer(void)
{
    if (!s_pcm) s_pcm = heap_caps_malloc(TEST_PCM_MAX * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_pcm_n = s_pcm_pos = 0;
    return s_pcm;
}
void test_pcm_start(size_t n)
{
    s_pcm_pos = 0;
    s_pcm_n = n > TEST_PCM_MAX ? TEST_PCM_MAX : n;
    ESP_LOGI(TAG, "audio in: %.1f s", s_pcm_n / 16000.0);
}

// ---- touch: a scripted finger, fed through the touch screen's read callback
typedef struct { int16_t x0, y0, x1, y1; int32_t ms; int32_t hold_ms; } stroke_t;
static stroke_t s_stroke;
static volatile int64_t s_stroke_at;    // 0 = no stroke
static lv_indev_read_cb_t s_real_read;

static void read_cb(lv_indev_t *in, lv_indev_data_t *d)
{
    int64_t t0 = s_stroke_at;
    if (!t0) { s_real_read(in, d); return; }
    int64_t t = now_ms() - t0;
    const stroke_t *s = &s_stroke;
    if (t < 0) { d->state = LV_INDEV_STATE_RELEASED; d->point.x = s->x0; d->point.y = s->y0; return; }
    if (t <= s->hold_ms + s->ms) {
        float u = t <= s->hold_ms ? 0 : (float)(t - s->hold_ms) / (s->ms > 0 ? s->ms : 1);
        if (u > 1) u = 1;
        d->point.x = s->x0 + (int)((s->x1 - s->x0) * u);
        d->point.y = s->y0 + (int)((s->y1 - s->y0) * u);
        d->state = LV_INDEV_STATE_PRESSED;
        ui_touch_tick_wake();   // made up in front of the real read, which wakes them otherwise (ui_touch_tick.c)
        return;
    }
    d->point.x = s->x1;
    d->point.y = s->y1;
    d->state = LV_INDEV_STATE_RELEASED;
    if (t > s->hold_ms + s->ms + 60) s_stroke_at = 0;   // the release has been read: back to the real screen
}

static void hook_touch(void)
{
    if (s_real_read) return;
    bsp_display_lock(-1);
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) {
            s_real_read = lv_indev_get_read_cb(in);
            lv_indev_set_read_cb(in, read_cb);
            break;
        }
    bsp_display_unlock();
}

static void stroke(int x0, int y0, int x1, int y1, int ms, int hold_ms)
{
    hook_touch();
    if (!s_real_read) return;
    s_stroke_at = 0;
    s_stroke = (stroke_t){ x0, y0, x1, y1, ms, hold_ms };
    s_stroke_at = now_ms() + 20;
    app_post(EV_TOUCH, 0);   // a touch counts as using it (keeps the screen awake)
}

// ---- counters the device code bumps
static atomic_int s_chimes[3];   // 0 end, 1 start, 2 error cue
static atomic_int s_chime_last;
static volatile int64_t s_chime_at;
void test_note_chime(int kind)
{
    if (kind < 0 || kind > 2) return;
    atomic_fetch_add(&s_chimes[kind], 1);
    atomic_store(&s_chime_last, kind);
    s_chime_at = now_ms();
}

test_main_t g_test_main;

// ---- Wi-Fi drop
static void wifi_back(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Wi-Fi back on");
    esp_wifi_connect();
}
static esp_timer_handle_t s_wifi_timer;

// ---- commands
bool test_command(const char *cmd, char *reply, size_t reply_n)
{
    int a, b, c, d, e;
    char w[24];
    snprintf(reply, reply_n, "{\"ok\":true}");
    ESP_LOGI(TAG, "command: %s", cmd);
    if (sscanf(cmd, "boot %d", &a) == 1) { s_boot_until = now_ms() + a; return true; }
    if (!strcmp(cmd, "boot")) { s_boot_until = now_ms() + 120; return true; }
    if (sscanf(cmd, "tap %d %d", &a, &b) == 2) { stroke(a, b, a, b, 0, 80); return true; }
    if (sscanf(cmd, "hold %d %d %d", &a, &b, &c) == 3) { stroke(a, b, a, b, 0, c); return true; }
    if (sscanf(cmd, "drag %d %d %d %d %d", &a, &b, &c, &d, &e) == 5) { stroke(a, b, c, d, e, 30); return true; }
    if (sscanf(cmd, "swipe %23s", w) == 1) {
        // from well inside the round glass, quick like a flick
        if (!strcmp(w, "up")) stroke(233, 452, 233, 120, 220, 30);   // from the bottom edge (the chat's grabber strip)
        else if (!strcmp(w, "down")) stroke(233, 40, 233, 380, 220, 30);
        else if (!strcmp(w, "left")) stroke(400, 233, 70, 233, 220, 30);
        else if (!strcmp(w, "right")) stroke(70, 233, 400, 233, 220, 30);
        else return false;
        return true;
    }
    if (!strcmp(cmd, "wake")) { app_post(EV_WAKE_WORD, 0); return true; }
    if (sscanf(cmd, "mics %23s", w) == 1) {
        s_fake_mics = !strcmp(w, "fake");
        if (!s_fake_mics) s_pcm_n = s_pcm_pos = 0;
        return true;
    }
    if (!strcmp(cmd, "audio stop")) { s_pcm_n = s_pcm_pos = 0; return true; }
    if (sscanf(cmd, "wifi_off %d", &a) == 1) {
        if (!s_wifi_timer) {
            const esp_timer_create_args_t t = { .callback = wifi_back, .name = "testwifi" };
            esp_timer_create(&t, &s_wifi_timer);
        }
        esp_timer_stop(s_wifi_timer);
        ESP_LOGI(TAG, "Wi-Fi off for %d s", a);
        esp_wifi_disconnect();
        esp_timer_start_once(s_wifi_timer, (uint64_t)a * 1000000);
        return true;
    }
    {
        char url[64];
        if (sscanf(cmd, "bridge %63s", url) == 1) {   // "bridge http://192.168.1.2:8790" or "bridge default"
            extern void sync_set_test_bridge(const char *url);
            sync_set_test_bridge(strcmp(url, "default") ? url : "");
            ESP_LOGI(TAG, "bridge: %s", strcmp(url, "default") ? "the Mac's test bridge" : "the usual one");
            return true;
        }
    }
    if (sscanf(cmd, "incognito %23s", w) == 1) { audio_set_incognito(!strcmp(w, "on")); return true; }
    if (sscanf(cmd, "volume %d", &a) == 1) { audio_set_volume(a, false); return true; }
    if (!strcmp(cmd, "reset_counters")) { for (int k = 0; k < 3; k++) atomic_store(&s_chimes[k], 0); return true; }
    if (sscanf(cmd, "show %23s", w) == 1) return nav_show(w);
    if (sscanf(cmd, "history %23s", w) == 1) { s_no_history = !strcmp(w, "off"); return true; }
    if (!strcmp(cmd, "reboot")) { esp_restart(); return true; }
    // haptics (tests/device/run_haptic.py): info, play <name>, vibe <name>, strength <0-100>
    if (!strcmp(cmd, "haptic info")) {
        haptic_info_t h;
        haptic_info(&h);
        snprintf(reply, reply_n,
                 "{\"present\":%d,\"sda\":%d,\"scl\":%d,\"rev\":%d,\"irq\":%d,\"cfg1\":%d,\"a1\":%d,"
                 "\"a2\":%d,\"a3\":%d,\"v2i\":%d,\"per\":%d,\"played\":%d,\"faults\":%d,\"strength\":%d,"
                 "\"res_per\":%d,\"res_meas\":%d,\"wm_stored\":%d,\"wm_plays\":%d,\"chip\":%d,\"limited\":%d,"
                 "\"no_kick\":%d,\"vdd_mv\":%d,\"imp_mohm\":%d}",
                 h.present, h.sda, h.scl, h.chip_rev, h.irq_event1, h.top_cfg1, h.actuator1, h.actuator2,
                 h.actuator3, h.v2i_h << 8 | h.v2i_l, h.per_h << 7 | h.per_l, h.played, h.faults, haptic_strength(),
                 h.res_per, h.res_meas, h.wm_stored, h.wm_plays, h.chip, h.limited, h.no_kick, h.vdd_mv, h.imp_mohm);
        return true;
    }
    if (sscanf(cmd, "haptic play %23s", w) == 1) {
        int id = haptic_find(w);
        if (id < 0 || !haptic_present()) { snprintf(reply, reply_n, "{\"ok\":false}"); return false; }
        haptic_info_t h0, h1;
        haptic_info(&h0);
        haptic_play((haptic_id_t)id);
        bool done = haptic_wait_idle(3000);
        haptic_info(&h1);
        snprintf(reply, reply_n, "{\"ok\":%s,\"played\":%d,\"faults\":%d}", done ? "true" : "false",
                 h1.played - h0.played, h1.faults - h0.faults);
        return true;
    }
    if (sscanf(cmd, "haptic vibe %23s", w) == 1) {   // the IMU feels the buzz: buzz vs still
        int id = haptic_find(w);
        const haptic_pattern_t *p = haptic_pattern(id);
        if (!p || !haptic_present()) { snprintf(reply, reply_n, "{\"ok\":false}"); return false; }
        int ms = haptic_pattern_ms(p), ev0 = motion_event_count();
        int still = motion_vibe_mg(ms);
        haptic_play((haptic_id_t)id);
        int buzz = motion_vibe_mg(ms);
        haptic_wait_idle(3000);
        vTaskDelay(pdMS_TO_TICKS(300));   // a late tap/raise from the buzz still counts
        snprintf(reply, reply_n, "{\"ok\":true,\"still_mg\":%d,\"buzz_mg\":%d,\"imu_events\":%d}",
                 still, buzz, motion_event_count() - ev0);
        return true;
    }
    if (sscanf(cmd, "haptic strength %d", &a) == 1) { haptic_set_strength(a); return true; }
    if (!strcmp(cmd, "haptic remeasure")) {   // the Resonance card's measure (17 Dec calibration), then its result
        haptic_remeasure();
        haptic_wait_idle(2000);
        vTaskDelay(pdMS_TO_TICKS(100));
        haptic_info_t h;
        haptic_info(&h);
        snprintf(reply, reply_n, "{\"hz\":%d,\"measured\":%d,\"res_per\":%d,\"vdd_mv\":%d,\"imp_mohm\":%d,\"faults\":%d}",
                 haptic_resonance_hz(), haptic_resonance_measured(), h.res_per, h.vdd_mv, h.imp_mohm, h.faults);
        return true;
    }
    // the Haptics lab: "haptic lab <preset> [brake 0|1]" plays a preset as tuned (or with the brake
    // forced on / off), waits, and says whether it ended with a fault bit
    {
        int idx, br = -1;
        int got = sscanf(cmd, "haptic lab %d brake %d", &idx, &br);
        if (got >= 1 && hl_preset(idx)) {
            hl_tune_t t = haptic_lab_tune(idx);
            if (br >= 0) t.brake = br;
            hl_seq_t q;
            hl_tune_apply(hl_preset(idx), &t, &q);
            if (!haptic_present() || hl_check(&q)) { snprintf(reply, reply_n, "{\"ok\":false}"); return false; }
            haptic_info_t h0, h1;
            haptic_info(&h0);
            haptic_play_seq(&q, hl_preset(idx)->name);
            bool done = haptic_wait_idle(3000);
            haptic_info(&h1);
            snprintf(reply, reply_n, "{\"ok\":%s,\"name\":\"%s\",\"steps\":%d,\"brake\":%d,\"played\":%d,\"faults\":%d,\"irq\":%d}",
                     done ? "true" : "false", hl_preset(idx)->name, q.n, t.brake, h1.played - h0.played,
                     h1.faults - h0.faults, h1.irq_event1);
            return true;
        }
    }
    // "haptic trace <preset>": the IMU while a preset plays, for how a hit feels: the peak swing of
    // |a| from the still level before it, and how long until the case is still again.
    // "haptic tracex <level> <ms> <sharp -50..50> <brake 0/1>": the same for one pulse made up here
    // (17 Dec 12:52 PM: Sharpness 177 Hz runs long; Volume feel C's levels)
    {
        int idx, lv, ms, sh, br;
        hl_seq_t q = { 0 };
        const char *name = NULL;
        if (sscanf(cmd, "haptic tracex %d %d %d %d", &lv, &ms, &sh, &br) == 4) {
            q.n = 1;
            q.sharp = (int8_t)sh;
            q.s[0] = (hl_step_t){ (int16_t)lv, (uint16_t)ms };
            if (br) { q.n = 2; q.s[1] = (hl_step_t){ HL_BRAKE_LEVEL, HL_BRAKE_MS }; }
            name = "tracex";
        } else if (sscanf(cmd, "haptic trace %d", &idx) == 1 && hl_preset(idx)) {
            haptic_lab_seq(idx, &q);
            name = hl_preset(idx)->name;
        }
        if (name) {
            static int16_t pre[40], tr[200];
            if (!haptic_present() || !motion_trace(pre, 40)) { snprintf(reply, reply_n, "{\"ok\":false}"); return false; }
            haptic_play_seq(&q, name);
            motion_trace(tr, 200);   // 400 ms from the start
            int mean = 0, sd = 0;
            for (int i = 0; i < 40; i++) mean += pre[i];
            mean /= 40;
            for (int i = 0; i < 40; i++) sd += abs(pre[i] - mean);
            sd /= 40;
            int thr = sd * 3 > 8 ? sd * 3 : 8, peak = 0, settle = 0;
            for (int i = 0; i < 200; i++) {
                int d = abs(tr[i] - mean);
                if (d > peak) peak = d;
                if (d > thr) settle = (i + 1) * 2;
            }
            snprintf(reply, reply_n, "{\"ok\":true,\"name\":\"%s\",\"ms\":%d,\"peak_mg\":%d,\"still_mg\":%d,\"settle_ms\":%d}",
                     name, hl_seq_ms(&q), peak, sd, settle);
            return true;
        }
    }
    snprintf(reply, reply_n, "{\"ok\":false,\"error\":\"unknown command\"}");
    return false;
}

static const char *TALK_NAMES[] = { "idle", "asking", "waiting", "speaking" };
static const char *SCREEN_NAMES[] = { "awake", "dozing", "off" };

char *test_state_json(void)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "uptime_ms", (double)now_ms());
    cJSON_AddNumberToObject(o, "reset_reason", esp_reset_reason());
    test_main_t m = g_test_main;
    cJSON_AddStringToObject(o, "talk", m.talk >= 0 && m.talk < 4 ? TALK_NAMES[m.talk] : "?");
    cJSON_AddStringToObject(o, "screen", m.screen >= 0 && m.screen < 3 ? SCREEN_NAMES[m.screen] : "?");
    cJSON_AddNumberToObject(o, "mood", m.mood);
    cJSON_AddBoolToObject(o, "arc", m.arc);   // the mic badge and bars (listening)
    cJSON_AddBoolToObject(o, "mic_recording", m.mic_recording);   // an ask is being recorded
    cJSON_AddBoolToObject(o, "home_listening", m.home_listening);
    cJSON_AddBoolToObject(o, "chat_listening", m.chat_listening);
    cJSON_AddBoolToObject(o, "followup", m.followup);
    cJSON_AddNumberToObject(o, "voice_run_ms", m.voice_run_ms);
    cJSON_AddNumberToObject(o, "asks", m.asks);
    cJSON_AddNumberToObject(o, "loop_ms_max", m.loop_ms_max);
    cJSON *ch = cJSON_AddObjectToObject(o, "chimes");
    cJSON_AddNumberToObject(ch, "end", atomic_load(&s_chimes[0]));
    cJSON_AddNumberToObject(ch, "start", atomic_load(&s_chimes[1]));
    cJSON_AddNumberToObject(ch, "error", atomic_load(&s_chimes[2]));
    cJSON_AddNumberToObject(ch, "last_ms_ago", s_chime_at ? (double)(now_ms() - s_chime_at) : -1);
    cJSON_AddBoolToObject(o, "audio_injecting", s_pcm_pos < s_pcm_n);
    cJSON_AddBoolToObject(o, "fake_mics", s_fake_mics);
    cJSON_AddNumberToObject(o, "volume", audio_volume());
    cJSON_AddBoolToObject(o, "incognito", audio_incognito());
    nav_test_dump(o);
    cJSON *h = cJSON_AddObjectToObject(o, "heap");
    cJSON_AddNumberToObject(h, "internal_free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(h, "internal_min", heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(h, "internal_largest", heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(h, "psram_free", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(h, "psram_min", heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
    cJSON_AddNumberToObject(h, "psram_largest", heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    // each task's least free stack so far (bytes)
    UBaseType_t nt = uxTaskGetNumberOfTasks();
    TaskStatus_t *ts = heap_caps_malloc(sizeof(TaskStatus_t) * (nt + 4), MALLOC_CAP_SPIRAM);
    if (ts) {
        nt = uxTaskGetSystemState(ts, nt + 4, NULL);
        cJSON *st = cJSON_AddObjectToObject(o, "stack_free");
        for (UBaseType_t i = 0; i < nt; i++)
            cJSON_AddNumberToObject(st, ts[i].pcTaskName, ts[i].usStackHighWaterMark);
        heap_caps_free(ts);
    }
    char *out = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    return out;
}

#endif
