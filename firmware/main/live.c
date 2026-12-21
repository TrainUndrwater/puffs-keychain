// One live call from start to end (live.h). Two tasks, both with their stacks in PSRAM, and only
// during a call: "live" asks the Mac for the call and reads its beats until the end; "livespk"
// plays what OpenAI says, or silence, so the echo canceller stays in step with the speaker.
#include "live.h"
#include <stdatomic.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "cJSON.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "live_logic.h"
#include "live_rtc.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"

#if CONFIG_PUFFS_LIVE_VOICE
static const char *TAG = "live";
#define FRAME      320                 // 20 ms at 16 kHz
#define RING       16384               // about 1 s of sound waiting for the speaker
#define LEAD       (FRAME * 4)         // 80 ms gathered first: Wi-Fi delivers in bursts
#define WORDS      400
#define SPEAKING_MS 700                // a pause between two words is still speaking

static atomic_int s_state = LIVE_OFF;
static atomic_bool s_busy, s_stop, s_up, s_down, s_spk_run, s_spk_gone, s_mic_run;
static live_ring_t s_ring;
static live_early_t s_early;           // what you said before the call was up
static EXT_RAM_BSS_ATTR char s_about[24];   // the camera video this call is about, or ""
static live_hush_t s_hush;
static atomic_bool s_hush_want, s_flush;
// what the Mac did during a lookup, for the screen (live_extra)
static atomic_bool s_added, s_prop_new;
static _Atomic(char *) s_card;
static EXT_RAM_BSS_ATTR char s_prop[24], s_plan[200];
static atomic_int s_loud_at;            // ms after the press: when Puffs was last heard
static volatile float s_spk_db = -90;    // how loud Puffs is right now, for the strip
static EXT_RAM_BSS_ATTR char s_voice[16], s_why[160], s_words[WORDS];
static bool s_words_you, s_words_new;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;   // the words and the reason: short copies only

// every piece of the words, for Messages (live_next); the Live app shows only the newest line
#define PIECES 8
typedef struct { bool you; char t[LIVE_TEXT_MAX + 1]; } piece_t;
static EXT_RAM_BSS_ATTR piece_t s_piece[PIECES];
static int s_piece_at, s_piece_n;
// the call's times for the log, ms after the press (0: never got there)
static EXT_RAM_BSS_ATTR char s_from[8];
static int64_t s_t0;
static int s_ms_offer, s_ms_mac, s_ms_answer, s_ms_up;
static atomic_int s_ms_sound, s_cut_ins;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void why(const char *text)      // the first reason is the real one
{
    portENTER_CRITICAL(&s_mux);
    if (!s_why[0]) strlcpy(s_why, text, sizeof(s_why));
    portEXIT_CRITICAL(&s_mux);
}

static void words(bool you, const char *t)
{
    portENTER_CRITICAL(&s_mux);
    size_t have = strlen(s_words), add = strlen(t);
    if (you != s_words_you || have + add >= sizeof(s_words)) s_words[0] = 0;   // the other's turn, or full: a new line
    strlcat(s_words, t, sizeof(s_words));
    s_words_you = you;
    s_words_new = true;
    piece_t *p = s_piece_n ? &s_piece[(s_piece_at + s_piece_n - 1) % PIECES] : NULL;
    if (!p || p->you != you || strlen(p->t) + add > LIVE_TEXT_MAX) {
        if (s_piece_n == PIECES) { s_piece_at = (s_piece_at + 1) % PIECES; s_piece_n--; }   // nobody's reading (the Live app)
        p = &s_piece[(s_piece_at + s_piece_n++) % PIECES];
        p->you = you;
        p->t[0] = 0;
    }
    strlcat(p->t, t, sizeof(p->t));
    portEXIT_CRITICAL(&s_mux);
}

// ---- memory: a call's lowest internal RAM, stage by stage, in the battery log (21 Dec: 9 KB left)
#define SMALL_IN_CALL 128              // malloc() keeps only blocks this small in internal RAM during a call (normally 1 KB)
static EXT_RAM_BSS_ATTR char s_mem[96];
static size_t s_ps_low;                // the call's lowest free PSRAM
static size_t s_blk;                   // the smallest "largest block" seen in this stage

static void mem_look(void)
{
    size_t b = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    if (b < s_blk) s_blk = b;
}

static void mem_begin(void)
{
    s_mem[0] = 0;
    s_ps_low = SIZE_MAX;
    s_blk = SIZE_MAX;
    heap_caps_malloc_extmem_enable(SMALL_IN_CALL);
    heap_caps_monitor_local_minimum_free_size_start();
}

static void mem_stage(const char *name)   // the stage that just ended: its lowest free / its smallest largest block, KB
{
    mem_look();
    size_t n = strlen(s_mem);
    snprintf(s_mem + n, sizeof(s_mem) - n, " %s %u/%u", name,
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(s_blk / 1024));
    size_t ps = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
    if (ps < s_ps_low) s_ps_low = ps;
    s_blk = SIZE_MAX;
    heap_caps_monitor_local_minimum_free_size_start();   // again: the next stage has its own lowest
}

static void mem_end(size_t before)
{
    mem_stage("close");
    heap_caps_monitor_local_minimum_free_size_stop();    // "low" is since boot again
    heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
    use_log("live mem: from %u,%s, after %u KB, psram low %u", (unsigned)(before / 1024), s_mem,
            (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(s_ps_low / 1024));
}

// ---- the sound
static void on_sound(const int16_t *x, size_t n)
{
    if (atomic_exchange(&s_hush_want, false)) live_hush_start(&s_hush, now_ms());
    int most = 0;
    for (size_t i = 0; i < n; i += 4) if (abs(x[i]) > most) most = abs(x[i]);
    if (live_hush_drop(&s_hush, most > 200, now_ms())) return;
    if (!atomic_load(&s_ms_sound)) atomic_store(&s_ms_sound, (int)(now_ms() - s_t0));
    live_ring_put(&s_ring, x, n);
}
static void on_up(void) { atomic_store(&s_up, true); }
static void on_down(void) { atomic_store(&s_down, true); }
static atomic_bool s_mic_shut;           // the call is closing: nothing more goes out
static void on_mic(const int16_t *x, size_t n)   // the capture task, from the press on
{
    static EXT_RAM_BSS_ATTR int16_t out[1024];
    if (n > 1024 || atomic_load(&s_mic_shut)) return;
    size_t k = live_early(&s_early, x, n, atomic_load(&s_mic_run), out);
    if (k) live_rtc_mic(out, k);
    if (s_hush.on && !s_early.quiet) s_hush.voice += n;   // you're speaking
}

static live_level_t s_level;           // GPT's sound, as loud as the Mac's voices
static void speaker_task(void *arg)
{
    static EXT_RAM_BSS_ATTR int16_t out[FRAME];
    while (atomic_load(&s_spk_run)) {
        int64_t t = esp_timer_get_time();
        if (atomic_exchange(&s_flush, false)) __atomic_store_n(&s_ring.r, __atomic_load_n(&s_ring.w, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);   // interrupted: what waited is dropped
        live_ring_get(&s_ring, out, FRAME);
        double sq = 0;
        for (int i = 0; i < FRAME; i++) sq += (double)out[i] * out[i];
        s_spk_db = sq > 0 ? 10.0f * log10f((float)(sq / FRAME)) - 90.3f : -90.0f;
        if (s_spk_db > -55) atomic_store(&s_loud_at, (int)(now_ms() - s_t0));
        live_level(&s_level, out, FRAME);
        audio_play(out, FRAME);        // waits for the speaker, which keeps the pace
        if (esp_timer_get_time() - t < 1000) vTaskDelay(pdMS_TO_TICKS(20));   // Silent switched on: it returns at once
    }
    atomic_store(&s_spk_gone, true);
    vTaskDeleteWithCaps(NULL);
}

// ---- the Mac
static void on_frame(void *arg, char type, const char *p, size_t n)
{
    if (type == 'S') {
        s_ms_answer = now_ms() - s_t0;
        if (!live_rtc_answer(p)) { why("Couldn't connect to OpenAI. Try again."); atomic_store(&s_stop, true); }
    } else if (type == 'U' || type == 'W') {
        if (n) words(type == 'U', p);
    } else if (type == 'F' && n) {
        char *c = heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM);
        if (c) { memcpy(c, p, n); c[n] = 0; free(atomic_exchange(&s_card, c)); }
    } else if (type == 'L') {
        cJSON *j = cJSON_ParseWithLength(p, n);
        const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(j, "s"));
        const char *w = cJSON_GetStringValue(cJSON_GetObjectItem(j, "why"));
        if (s && !strcmp(s, "live") && atomic_load(&s_up)) atomic_store(&s_state, LIVE_LISTENING);
        if (s && !strcmp(s, "looking")) atomic_store(&s_state, LIVE_LOOKING);
        if (s && !strcmp(s, "ended")) { if (w) why(w); atomic_store(&s_stop, true); }
        if (cJSON_IsTrue(cJSON_GetObjectItem(j, "added"))) atomic_store(&s_added, true);
        const char *wid = cJSON_GetStringValue(cJSON_GetObjectItem(j, "watch"));   // not there: no change; "": answered
        const char *plan = cJSON_GetStringValue(cJSON_GetObjectItem(j, "show"));
        if (wid && strlen(wid) < sizeof(s_prop)) {
            portENTER_CRITICAL(&s_mux);
            strlcpy(s_prop, wid, sizeof(s_prop));
            strlcpy(s_plan, plan ? plan : "", sizeof(s_plan));
            portEXIT_CRITICAL(&s_mux);
            atomic_store(&s_prop_new, true);
        }
        cJSON_Delete(j);
    }
}

static void run_call(char *sdp)
{
    static const live_rtc_events_t ev = { .sound = on_sound, .up = on_up, .down = on_down };
    int64_t began = now_ms();
    if (!sync_connected()) { why("Not on Wi-Fi. Try again in a moment."); return; }
    esp_wifi_set_ps(WIFI_PS_NONE);
    bool opened = live_rtc_open(&ev);
    const char *offer = opened ? live_rtc_offer(5000) : NULL;
    esp_http_client_handle_t c = NULL;
    sync_seal_t *seal = NULL;
    mem_stage("open");
    s_ms_offer = now_ms() - s_t0;
    if (!offer) { why("Couldn't get the call ready. Try again."); goto done; }

    char url[160];
    snprintf(url, sizeof(url), "%s/live/call?voice=%s%s%s", sync_bridge_url(), s_voice, s_about[0] ? "&about=" : "", s_about);
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = LIVE_CONNECT_MS, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    c = esp_http_client_init(&cfg);
    if (!c) { why("Couldn't get the call ready. Try again."); goto done; }
    esp_http_client_set_header(c, "Content-Type", "application/sdp");
    sync_http_auth(c, HTTP_METHOD_POST, url, true, &seal);
    int n = strlen(offer);
    if (!seal || esp_http_client_open(c, sync_http_len(seal, n)) != ESP_OK || !sync_http_write(c, seal, offer, n, true)) {
        why("Your Mac isn't answering. Is it on?");
        goto done;
    }
    int len = esp_http_client_fetch_headers(c), status = esp_http_client_get_status_code(c);
    s_ms_mac = now_ms() - s_t0;
    if (len < 0 || status != 200) {
        ESP_LOGW(TAG, "the Mac answered %d", len < 0 ? len : status);
        why(len < 0 ? "Your Mac isn't answering. Is it on?" : status == 404 ? "Live voice is off on your Mac." :
            status == 401 ? "Your Mac didn't accept the keychain." : "Your Mac had a problem. Try again.");
        goto done;
    }
    live_frames_t f = { .buf = sdp };
    char in[256];
    int64_t beat = now_ms();
    bool talking = false;
    while (!atomic_load(&s_stop)) {
        int k = sync_http_read(c, seal, in, sizeof(in));   // the Mac says something every second
        if (k <= 0) { why("Lost your Mac, so I ended the call."); break; }
        beat = now_ms();
        if (audio_incognito()) { why("Silent is on, so I ended the call."); break; }   // no sound to talk with, and it costs
        mem_look();
        live_frames_feed(&f, (const uint8_t *)in, k, on_frame, NULL);
        if (atomic_load(&s_down)) { why("The connection to OpenAI dropped."); break; }
        if (!talking && atomic_load(&s_up)) {
            talking = true;
            mem_stage("connect");
            s_ms_up = now_ms() - s_t0;
            esp_http_client_set_timeout_ms(c, LIVE_BEAT_LOST_MS);
            if (atomic_load(&s_state) == LIVE_CONNECTING) atomic_store(&s_state, LIVE_LISTENING);
            atomic_store(&s_mic_run, true);
            ESP_LOGI(TAG, "talking %lld ms after the start", now_ms() - began);
        }
        live_end_t e = live_check(now_ms(), began, beat, talking);
        if (e == LIVE_NO_ANSWER) why("OpenAI didn't answer. Try again.");
        if (e == LIVE_TOO_LONG) why("That was ten minutes, so I ended the call.");
        if (e != LIVE_GO) break;
    }
done:
    mem_stage("talk");
    atomic_store(&s_mic_shut, true);
    if (c) { esp_http_client_close(c); esp_http_client_cleanup(c); }   // the Mac sees this and ends the paid call
    sync_http_done(&seal);
    if (opened) {
        vTaskDelay(pdMS_TO_TICKS(40));   // a mic frame may still be on its way in
        live_rtc_close();
    }
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
}

static void live_task(void *arg)
{
    size_t in0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), ps0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    s_t0 = now_ms();
    live_level_begin(&s_level, s_voice);
    s_ms_offer = s_ms_mac = s_ms_answer = s_ms_up = 0;
    atomic_store(&s_ms_sound, 0);
    atomic_store(&s_cut_ins, 0);
    mem_begin();
    char *sdp = heap_caps_malloc(LIVE_SDP_MAX + 1, MALLOC_CAP_SPIRAM);
    s_ring = (live_ring_t){ .buf = heap_caps_malloc(RING * sizeof(int16_t), MALLOC_CAP_SPIRAM), .cap = RING, .lead = LEAD };
    // no room for it: the call still works, as before, without the first words
    s_early = (live_early_t){ .buf = heap_caps_malloc(LIVE_EARLY_CAP * sizeof(int16_t), MALLOC_CAP_SPIRAM), .cap = LIVE_EARLY_CAP };
    atomic_store(&s_mic_run, false);
    atomic_store(&s_mic_shut, false);
    s_spk_db = -90;
    s_hush = (live_hush_t){ 0 };
    atomic_store(&s_loud_at, 0);
    atomic_store(&s_hush_want, false);
    atomic_store(&s_flush, false);
    atomic_store(&s_spk_run, true);
    atomic_store(&s_spk_gone, false);
    bool spk = false;
    if (sdp && s_ring.buf) spk = xTaskCreateWithCaps(speaker_task, "livespk", 4096, NULL, 6, NULL, MALLOC_CAP_SPIRAM) == pdPASS;
    if (spk) {
        audio_live(on_mic);
        run_call(sdp);
        audio_live(NULL);
        atomic_store(&s_spk_run, false);
        while (!atomic_load(&s_spk_gone)) vTaskDelay(pdMS_TO_TICKS(5));
        vTaskDelay(pdMS_TO_TICKS(60));   // the canceller goes back on the capture task's next frame
    } else {
        why("Not enough memory for a call right now.");
    }
    heap_caps_free(sdp);
    heap_caps_free(s_early.buf);
    s_early.buf = NULL;
    unsigned dry = s_ring.dry, lost = s_ring.lost;
    heap_caps_free(s_ring.buf);
    s_ring = (live_ring_t){ 0 };
    mem_end(in0);
    // for tools/fps_report.py. No words from the call in here, ever
    use_log("live call: from %s, offer %d mac %d answer %d up %d sound %d ms, lasted %d s", s_from, s_ms_offer, s_ms_mac,
            s_ms_answer, s_ms_up, atomic_load(&s_ms_sound), (int)((now_ms() - s_t0) / 1000));
    use_log("live early: %u ms said while connecting, %u ms lost", (unsigned)(s_early.most / 16), (unsigned)(s_early.lost / 16));
    if (s_level.frames)                // (peaks are rounded off, so nothing clips)
        use_log("live level: came at %.0f dBFS, gain %+.1f dB, %.1f%% rounded", live_level_db(&s_level), 20 * log10f(s_level.gain),
                s_level.samples ? 100.0f * s_level.rounded / s_level.samples : 0.0f);
    use_log("live end: gaps %u, lost %u ms, cut-ins %d, %s", dry, lost / 16, atomic_load(&s_cut_ins), s_why[0] ? s_why : "hung up");
    ESP_LOGI(TAG, "ended (%s); internal %+d, PSRAM %+d bytes against before", s_why[0] ? s_why : "hung up",
             (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL) - (int)in0, (int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM) - (int)ps0);
    atomic_store(&s_state, LIVE_ENDED);
    atomic_store(&s_busy, false);
    vTaskDeleteWithCaps(NULL);
}

bool live_start(const char *voice, const char *from, const char *about)
{
    if (audio_incognito() || talk_busy() || atomic_exchange(&s_busy, true)) return false;   // a question has the mics
    const char *v = voice && (!strcmp(voice, "gleam") || !strcmp(voice, "meridian")) ? voice : "marin";
    strlcpy(s_voice, v, sizeof(s_voice));
    strlcpy(s_from, from, sizeof(s_from));
    strlcpy(s_about, about ? about : "", sizeof(s_about));
    if (s_about[strspn(s_about, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")]) s_about[0] = 0;   // it goes in an address
    portENTER_CRITICAL(&s_mux);
    s_why[0] = s_words[0] = 0;
    s_words_new = false;
    s_piece_at = s_piece_n = 0;
    portEXIT_CRITICAL(&s_mux);
    atomic_store(&s_added, false);
    free(live_card());
    atomic_store(&s_prop_new, false);
    atomic_store(&s_stop, false);
    atomic_store(&s_up, false);
    atomic_store(&s_down, false);
    atomic_store(&s_state, LIVE_CONNECTING);
    if (xTaskCreateWithCaps(live_task, "live", 8192, NULL, 5, NULL, MALLOC_CAP_SPIRAM) == pdPASS) return true;
    atomic_store(&s_state, LIVE_OFF);
    atomic_store(&s_busy, false);
    return false;
}

void live_stop(void) { atomic_store(&s_stop, true); }
live_state_t live_state(void) { return atomic_load(&s_state); }
bool live_busy(void) { return atomic_load(&s_busy); }

void live_why(char *out, size_t n)
{
    portENTER_CRITICAL(&s_mux);
    strlcpy(out, s_why, n);
    portEXIT_CRITICAL(&s_mux);
}

bool live_puffs_level(float *db)
{
    *db = s_spk_db;
    return atomic_load(&s_busy) && s_ring.playing;
}

char *live_card(void) { return atomic_exchange(&s_card, NULL); }
bool live_added(void) { return atomic_exchange(&s_added, false); }

bool live_proposed(char *id, size_t n, char *plan, size_t pn)
{
    if (!atomic_exchange(&s_prop_new, false)) return false;
    portENTER_CRITICAL(&s_mux);
    strlcpy(id, s_prop, n);
    strlcpy(plan, s_plan, pn);
    portEXIT_CRITICAL(&s_mux);
    return true;
}

bool live_speaking(void)
{
    return atomic_load(&s_busy) && atomic_load(&s_loud_at) && (int)(now_ms() - s_t0) - atomic_load(&s_loud_at) <= SPEAKING_MS;
}

bool live_hush(void)
{
    if (!live_speaking()) return false;
    atomic_store(&s_loud_at, 0);         // a second press hangs up
    atomic_store(&s_hush_want, true);
    atomic_store(&s_flush, true);
    return true;
}

void live_note_cut_in(void) { atomic_fetch_add(&s_cut_ins, 1); }

bool live_next(char *out, size_t n, bool *you)
{
    portENTER_CRITICAL(&s_mux);
    bool any = s_piece_n > 0;
    if (any) {
        strlcpy(out, s_piece[s_piece_at].t, n);
        *you = s_piece[s_piece_at].you;
        s_piece_at = (s_piece_at + 1) % PIECES;
        s_piece_n--;
    }
    portEXIT_CRITICAL(&s_mux);
    return any;
}

bool live_words(char *out, size_t n, bool *you)
{
    portENTER_CRITICAL(&s_mux);
    bool fresh = s_words_new;
    s_words_new = false;
    strlcpy(out, s_words, n);
    if (you) *you = s_words_you;
    portEXIT_CRITICAL(&s_mux);
    return fresh;
}
#endif
