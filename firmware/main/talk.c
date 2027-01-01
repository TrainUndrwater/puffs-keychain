// talk.c: Milestone 5: quick asks to Claude, out loud.
// (the header, talk.h, describes how it is used)
#include "music.h"
#include "saved_tick.h"
#include "talk.h"
#include "draw.h"
#include "mac_status.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_client.h"
#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "app.h"
#include "audio.h"
#include "sync.h"
#include "wav.h"
#include "cJSON.h"
#include "nav.h"
#include "vnotes_app.h"
#include "voices.h"
#include "ai_choice_logic.h"
#include "avatar.h"
#include "storage.h"
#include "wallclock.h"
#include "test.h"
#include "voicechat.h"

static const char *TAG = "talk";
static volatile bool s_hush;   // Messages swiped away: stop speaking this answer
static volatile bool s_cut;    // BOOT pressed mid-answer: no more voice, the rest of the words at once
static int64_t s_cut_at;
static volatile bool s_busy, s_released, s_working;
static volatile size_t s_total;
static char s_err[64];
static char s_show[96];
static char s_caption[2][400];          // double buffer: readers get a stable copy
static volatile int s_cap_idx;
static char s_session[17];
static char s_typed[24], s_typed_alert[24];   // a tapped turn: the word and the alert it answers
static ptt_rec_t *s_take;        // this ask is a recording made earlier (talk_start_take), not the live mic
static size_t s_take_n;
static char s_ask_alert[24];   // Ask under an alert: the next spoken question is about it (11 Dec)
static char s_res_show[48], s_res_state[12];
static char s_res_watch[16], s_res_plan[168];   // a watch to confirm: its id and the whole plan line
static bool s_res_added;      // the Mac did something this turn (added to a list, saved a draft...): Added! (17 Dec)
static char s_res_draft[24];   // an email draft written this turn: shown to review (11 Dec)
static EXT_RAM_BSS_ATTR char s_heard[2400];   // all of what you said (was 400: a dictated email was cut, 11 Dec)
static char s_answer[320];
static char s_partial[208];             // newest rough caption while you talk
static volatile bool s_replied;        // the answer has started (EV_TALK_SPEAKING sent)
// Big scratch buffers live in PSRAM: internal RAM is for Wi-Fi.
static int16_t *s_pcm;                 // 1024 samples of reply audio
static char *s_text;                   // 480: one text frame
static char *s_last;                   // 208: the last caption fetched

#ifdef CONFIG_PUFFS_SPEAKER
#define SPEAKER_ON 1
#else
#define SPEAKER_ON 0                   // replies show on screen only; audio frames are skipped
#endif

#define MIN_SAMPLES (CONFIG_PUFFS_SAMPLE_RATE / 4)

bool talk_busy(void) { return s_busy; }
const char *talk_last_error(void) { return s_err; }
const char *talk_show_text(void) { return s_show; }
const char *talk_result_show(void) { return s_res_show; }
const char *talk_result_state(void) { return s_res_state; }
const char *talk_result_watch(void) { return s_res_watch; }
const char *talk_result_plan(void) { return s_res_plan; }
const char *talk_result_draft(void) { return s_res_draft; }
bool talk_result_added(void) { return s_res_added; }
const char *talk_heard(void) { return s_heard; }
const char *talk_answer(void) { return s_answer; }
const char *talk_caption(void) { return s_caption[s_cap_idx]; }
const char *talk_partial(void) { return s_partial; }

// The answer has begun (its first sentence, text or audio): once per ask.
static void replied(void)
{
    if (s_replied) return;
    s_replied = true;
    s_working = false;
    app_post(EV_TALK_SPEAKING, 0);
}

// A failed ask: what the chat shows (short, with what to do), and a reason
// code with the timings for the log, so slow or failed asks can be traced to
// the upload, the Wi-Fi or the Mac (10 Dec)
static int64_t s_t_start, s_t_sent, s_t_headers;
// The Mac speaks within 5 s, or says "Checking your mail." and answers within
// 30 s more (15 s for the calendar or the web; it says too slow itself
// past that); this is the backstop for a Mac that went quiet: 40 s with
// nothing arriving ends the ask (was 20 s; mail needs longer, 10 Dec)
#define REPLY_WAIT_MS 40000
// A closed or sleeping Mac (17 Dec: too slow after the whole wait, lid closed):
// said at once when the bridge is known not to answer, and after a short connect or a quick /status
// check instead of too slow when the ask went nowhere. "Took too long" stays for a Mac that
// took the question and didn't answer in time.
#define MAC_OFFLINE_MSG "Your Mac is asleep or offline."
#define MAC_UNSENT_MSG  "Not sent: your Mac is asleep or offline."   // nothing of the ask reached it (29 Dec)
#define CONNECT_MS      2500
static void fail_why(const char *code, const char *msg)
{
    snprintf(s_err, sizeof(s_err), "%s", msg);
    int64_t now = esp_timer_get_time() / 1000;
    ESP_LOGW(TAG, "ask failed [%s] \"%s\": sent %lld ms after the press, Mac answered after %lld ms, %lld ms in all", code, msg,
             s_t_sent ? s_t_sent - s_t_start : -1, s_t_headers ? s_t_headers - s_t_sent : -1, now - s_t_start);
    storage_event("ask failed [%s]: upload %lld ms, answer %lld ms", code,
                  s_t_sent ? s_t_sent - s_t_start : -1LL, s_t_headers ? s_t_headers - s_t_sent : -1LL);
}

// No answer in time: a quick /status says whether the Mac is there at all (asleep, lid closed)
// or took the question and was slow
static void fail_slow(const char *code)
{
    bool up = mac_probe(CONNECT_MS);
    fail_why(up ? code : "mac-offline", up ? "Your Mac took too long. Try again." : MAC_OFFLINE_MSG);
}

// Live captions: while you hold the button, ask the bridge every 0.7 s
// what it has heard so far (GET /partial) and show it in your chat bubble.
static int64_t s_ask_t0;
static void caption_task(void *arg)
{
    s_ask_t0 = esp_timer_get_time() / 1000;
    char url[200];
    snprintf(url, sizeof(url), "%s/partial?s=%s", sync_bridge_url(), s_session);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 1500, .keep_alive_enable = true };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    sync_seal_t *seal = NULL;
    char *last = s_last;
    last[0] = 0;
    while (s_busy && !s_released) {
        vTaskDelay(pdMS_TO_TICKS(700));
        if (s_released) continue;
        sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);   // a fresh signature each time when away
        if (esp_http_client_open(c, 0) != ESP_OK) continue;
        char text[208];
        int n = 0;
        if (esp_http_client_fetch_headers(c) >= 0 && esp_http_client_get_status_code(c) == 200)
            n = sync_http_read(c, seal, text, sizeof(text) - 1);
        esp_http_client_close(c);
        if (n <= 0 || s_released) continue;
        text[n] = 0;
        if (strcmp(text, last)) {
            ESP_LOGI(TAG, "live caption: %d chars, %lld ms into the ask", n, (long long)(esp_timer_get_time() / 1000 - s_ask_t0));
            snprintf(last, 208, "%s", text);
            snprintf(s_partial, sizeof(s_partial), "%s", text);
            nav_chat_partial(text);
        }
    }
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    vTaskDeleteWithCaps(NULL);
}

static void set_caption(const char *text, size_t n)
{
    int next = s_cap_idx ^ 1;
    if (n >= sizeof(s_caption[0])) n = sizeof(s_caption[0]) - 1;
    memcpy(s_caption[next], text, n);
    s_caption[next][n] = 0;
    if (strcmp(s_caption[next], s_caption[s_cap_idx]) == 0) return;
    s_cap_idx = next;
    app_post(EV_TALK_CAPTION, 0);
}

// Away from home the question and the answer are sealed (sync.h); NULL at home.
static sync_seal_t *s_ask_seal;

// One HTTP chunk of the upload.
static bool send_raw_chunk(esp_http_client_handle_t c, const void *data, size_t len)
{
    char head[12];
    int h = snprintf(head, sizeof(head), "%x\r\n", (unsigned)len);
    return esp_http_client_write(c, head, h) == h &&
           (len == 0 || esp_http_client_write(c, data, len) == (int)len) &&
           esp_http_client_write(c, "\r\n", 2) == 2;
}

// A piece of the question (len 0 = the end). Away, it goes out as sealed
// records, and the end is a sealed "last" record so a cut-off question is refused.
static bool send_chunk(esp_http_client_handle_t c, const void *data, size_t len)
{
    if (!s_ask_seal) return !sync_away() && send_raw_chunk(c, data, len);   // away, nothing goes out unsealed
    const uint8_t *rec;
    if (len == 0) {
        int k = sync_http_record(s_ask_seal, NULL, 0, true, &rec);
        return k && send_raw_chunk(c, rec, k) && send_raw_chunk(c, NULL, 0);
    }
    for (size_t off = 0; off < len;) {
        size_t part = len - off > 4096 ? 4096 : len - off;
        int k = sync_http_record(s_ask_seal, (const uint8_t *)data + off, part, false, &rec);
        if (!k || !send_raw_chunk(c, rec, k)) return false;
        off += part;
    }
    return true;
}

// Reads exactly n bytes (or fewer at the end of the stream).
static int read_full(esp_http_client_handle_t c, uint8_t *buf, int n)
{
    int got = 0, k;
    for (;;) {
        // interrupted: short reads, and no waiting past 0.8 s for the Mac's next
        // sentence (it blocked here for seconds while the mic waited, 10 Dec tests)
        if (s_cut) {
            if (esp_timer_get_time() - s_cut_at > 800000) return got;
            esp_http_client_set_timeout_ms(c, 250);
        }
        if (got >= n) break;
        k = sync_http_read(c, s_ask_seal, (char *)buf + got, n - got);
        if (k > 0) { got += k; continue; }
        if (s_cut && esp_timer_get_time() - s_cut_at <= 800000) continue;   // a timeout: check again
        break;
    }
    return got;
}

static bool play_reply(esp_http_client_handle_t c)
{
    int16_t *samples = s_pcm;
    const size_t samples_bytes = 1024 * sizeof(int16_t);
    bool started = false, spk = false;
    uint32_t voice_n = 0, played_n = 0;   // samples of voice from the Mac / sent to the speaker
    int peak = 0;
    uint8_t hdr[4];
    while (read_full(c, hdr, 4) == 4) {
        // interrupted: the rest of the answer comes in as fast as the Mac sends
        // it (no voice), but at most 4 s, then the line is dropped
        if (s_cut && esp_timer_get_time() - s_cut_at > 800000) {   // 0.8 s: the mic waits on this (was 4 s; the press keeps 1.5 s of you, so nothing said meanwhile is lost)
            ESP_LOGI(TAG, "interrupted: stopped reading the rest of the answer");
            return started;
        }
        uint8_t type = hdr[0];
        uint32_t len = hdr[1] | (hdr[2] << 8) | ((uint32_t)hdr[3] << 16);
        if (type == 'A') {
            while (len >= 2) {
                int want = len > samples_bytes ? samples_bytes : (len & ~1u);
                int got = read_full(c, (uint8_t *)samples, want);
                if (got <= 0) return started;
                started = true;
                replied();
                if (SPEAKER_ON && !spk && !s_hush) {
                    spk = true;
                    audio_speaker_on(true);
                }
                voice_n += got / 2;
                for (int i = 0; i < got / 2; i += 8) { int v = abs(samples[i]); if (v > peak) peak = v; }
                if (SPEAKER_ON && !s_hush) { audio_play(samples, got / 2); played_n += got / 2; }
                len -= got;
            }
            if (len) read_full(c, hdr, len);   // odd byte: skip
        } else if ((type == 'F' || type == 'L') && len < 8192) {   // the weather card (JSON) or a list for the chat, read whole
            char *json = heap_caps_malloc(len + 1, MALLOC_CAP_SPIRAM);
            if (!json) {
                for (uint32_t skip = len; skip > 0;) {
                    uint8_t junk[32];
                    int k = read_full(c, junk, skip > sizeof(junk) ? sizeof(junk) : skip);
                    if (k <= 0) return started;
                    skip -= k;
                }
                continue;
            }
            if (read_full(c, (uint8_t *)json, len) != (int)len) { heap_caps_free(json); return started; }
            json[len] = 0;
            if (type == 'L') {
                nav_chat_note(json, true);   // e.g. everything Puffs remembers: shown, never spoken
            } else {
                started = true;
                replied();
                nav_chat_weather(json);
            }
            heap_caps_free(json);
        } else {
            char *text = s_text;
            const uint32_t text_size = 2400;
            uint32_t keep = len < text_size - 1 ? len : text_size - 1;
            if (read_full(c, (uint8_t *)text, keep) != (int)keep) return started;
            for (uint32_t skip = len - keep; skip > 0;) {   // drop the rest of a long text
                uint8_t junk[32];
                int k = read_full(c, junk, skip > sizeof(junk) ? sizeof(junk) : skip);
                if (k <= 0) return started;
                skip -= k;
            }
            text[keep] = 0;
            if (type == 'P') {   // Claude is using a tool, not talking: laptop pose
                s_working = strcmp(text, "working") == 0;
                if (!strcmp(text, "music")) music_ask_go_on();   // "play", with music asked for that hasn't started
                if (!strcmp(text, "musicoff")) music_later_cancel();   // "pause", done by the Mac: one that failed or waits is over too
                if (!strcmp(text, "vnote")) vnotes_app_ask();   // Claude was asked for a voice note: once this answer's said
            } else if (type == 'J') {   // a long job's label: read and ignored (no long-job chip: 19 Dec)
            } else if (type == 'W') {   // "<ms>\t<sentence>": type it out while its audio plays
                char *tab = strchr(text, '\t');
                if (tab) {
                    started = true;   // text counts as the answer when there is no audio
                    replied();
                    const int ai = ai_said_switched(tab + 1);   // "switch to OpenAI", said to the Mac: Puffs' own choice moves with it
                    if (ai >= 0) voices_ask_gpt(ai);
                    int ms = s_cut ? -1 : atoi(text);   // interrupted: all at once
                    nav_chat_say(tab + 1, ms);
                    // replies spoken on home (Settings > Voices): the words appear as they're said
                    if ((!s_hush || s_cut) && !voices_chat_replies() && !nav_chat_open()) avatar_talk_say(tab + 1, ms);
                }
            } else if (type == 'T') {
                snprintf(s_heard, sizeof(s_heard), "%s", text);   // before the event: main reads it
                set_caption(text, keep);
                nav_chat_heard(text);
            } else if (type == 'Z') {
                snprintf(s_answer, sizeof(s_answer), "%s", text);
                if (*text) { started = true; replied(); }
            }
            else if (type == 'R') {
                cJSON *r = cJSON_Parse(text);
                const cJSON *show = cJSON_GetObjectItem(r, "show"), *st = cJSON_GetObjectItem(r, "state");
                if (cJSON_IsString(show)) {
                    snprintf(s_res_show, sizeof(s_res_show), "%s", show->valuestring);
                    if (*s_res_show) set_caption(s_res_show, strlen(s_res_show));   // result replaces the echo
                }
                if (cJSON_IsString(st)) snprintf(s_res_state, sizeof(s_res_state), "%s", st->valuestring);
                const cJSON *wid = cJSON_GetObjectItem(r, "watch");
                if (cJSON_IsString(wid)) {
                    snprintf(s_res_watch, sizeof(s_res_watch), "%s", wid->valuestring);
                    snprintf(s_res_plan, sizeof(s_res_plan), "%s", cJSON_IsString(show) ? show->valuestring : "");
                    ESP_LOGI(TAG, "a watch to confirm: %s", s_res_watch);
                }
                if (cJSON_IsTrue(cJSON_GetObjectItem(r, "added"))) s_res_added = true;   // a bridge from 17 Dec on
                const cJSON *did = cJSON_GetObjectItem(r, "draft");
                if (cJSON_IsString(did)) {
                    snprintf(s_res_draft, sizeof(s_res_draft), "%s", did->valuestring);
                    ESP_LOGI(TAG, "a draft to review: %s", s_res_draft);
                }
                // "draw a ___" through the Mac's Claude (draw.h): Puffs asks OpenAI for the picture itself
                const char *dr = cJSON_GetStringValue(cJSON_GetObjectItem(r, "draw"));
                if (dr && *dr) draw_start_anim(dr, cJSON_IsTrue(cJSON_GetObjectItem(r, "animated")));
                cJSON_Delete(r);
            }
            else if (type == 'S') snprintf(s_show, sizeof(s_show), "%.95s", text);
            else if (type == 'N') nav_chat_note(text, false);   // a quiet note under the answer ("Saved to memory")
            else if (type == 'K') saved_tick_request(text);   // a save went through on the Mac: the tick once the voice is done
            else ESP_LOGI(TAG, "ignoring frame '%c'", type);   // 'C' confirm: not used yet
        }
    }
    if (spk) audio_speaker_on(false);
    // why a reply could be silent (10 Dec: a mail answer showed but wasn't heard)
    // into events.log too, so a silent answer on battery (no USB log) can still be read back
    // (13 Dec: the chat stopped speaking, unplugged, nothing on serial)
    storage_event("answer voice: %.1f s from the Mac, %.1f s played (peak %d, volume %d%s%s%s)",
                  voice_n / (float)CONFIG_PUFFS_SAMPLE_RATE, played_n / (float)CONFIG_PUFFS_SAMPLE_RATE, peak, audio_volume(),
                  s_hush ? ", hushed" : "",
                  audio_incognito() ? ", incognito" : "", SPEAKER_ON ? "" : ", no speaker");
    return started;
}

static void talk_task(void *arg)
{
    int result = 0;
    s_err[0] = 0;
    s_show[0] = 0;
    s_res_show[0] = 0;
    s_res_state[0] = 0;
    s_res_watch[0] = 0;
    s_res_draft[0] = 0;
    s_res_added = false;
    s_res_plan[0] = 0;
    s_heard[0] = 0;
    s_answer[0] = 0;
    s_partial[0] = 0;
    s_replied = false;
    s_t_start = esp_timer_get_time() / 1000;
    s_t_sent = s_t_headers = 0;
    char url[160];
    snprintf(url, sizeof(url), "%s/ask", sync_bridge_url());
    esp_http_client_handle_t c = NULL;
    bool caption_up = false;
    if (sync_connected() && mac_known_offline() && !mac_probe(CONNECT_MS)) {   // no recording wait, no long timeout
        s_typed[0] = 0;
        fail_why("mac-offline", MAC_UNSENT_MSG);
        goto done;
    }
    // the radio stays awake for the whole ask: in power save the keychain lost
    // the router's beacons mid-answer and dropped the reply ("No answer from
    // the Mac", Wi-Fi back 10 s later, 9 Dec)
    esp_wifi_set_ps(WIFI_PS_NONE);
    // One retry when the upload breaks off (Wi-Fi dropped for a moment: "Upload
    // failed" at 9:11, Wi-Fi back 1.6 s later, 10 Dec). The whole question is
    // still in memory, so it's sent again from the start once Wi-Fi is back.
    // Only the upload is retried: once the Mac has all of it, it may already be
    // acting on it, so later failures are never sent twice.
    if (*s_typed) {   // a tap: no audio, the word is the turn (11 Dec)
        esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = REPLY_WAIT_MS, .buffer_size = 4096 };
        sync_http_tls(&cfg);
        c = esp_http_client_init(&cfg);
        esp_http_client_set_header(c, "Content-Type", "audio/wav");
        sync_http_auth(c, HTTP_METHOD_POST, url, true, &s_ask_seal);
        esp_http_client_set_header(c, "X-Puffs-Session", s_session);
        esp_http_client_set_header(c, "X-Puffs-Text", s_typed);
        if (*s_typed_alert) esp_http_client_set_header(c, "X-Puffs-Alert", s_typed_alert);
        if (music_ask_lately()) esp_http_client_set_header(c, "X-Puffs-Music", "1");   // "play" is that request then, not the old queue
        if (audio_incognito()) esp_http_client_set_header(c, "X-Puffs-Silent", "1");
        ESP_LOGI(TAG, "ask: tapped \"%s\" on %s", s_typed, *s_typed_alert ? s_typed_alert : "-");
        s_typed[0] = 0;
        esp_http_client_set_timeout_ms(c, CONNECT_MS);
        if (!sync_connected() || esp_http_client_open(c, -1) != ESP_OK) {
            fail_why(sync_connected() ? "mac-offline" : "wifi", sync_connected() ? MAC_UNSENT_MSG : "Not on Wi-Fi. Try again in a moment.");
        } else if (esp_http_client_set_timeout_ms(c, REPLY_WAIT_MS) != ESP_OK || !send_chunk(c, NULL, 0)) {
            fail_why("upload", "Couldn't send that to your Mac. Try again.");
        } else {
            s_t_sent = esp_timer_get_time() / 1000;
            int len = esp_http_client_fetch_headers(c);
            int status = esp_http_client_get_status_code(c);
            s_t_headers = esp_timer_get_time() / 1000;
            if (len < 0) fail_slow("no-answer");
            else if (status != 200) fail_why(status == 401 ? "auth" : "bridge-error",
                                             status == 401 ? "Your Mac didn't accept the keychain. Check the token." : "Your Mac had a problem. Try again.");
            else if (play_reply(c)) result = 1;
            else fail_why("empty", "Puffs didn't answer. Try again.");
        }
        goto done;
    }
    for (int attempt = 0; attempt < 2; attempt++) {
        if (attempt) {
            esp_http_client_close(c);
            esp_http_client_cleanup(c);
            s_err[0] = 0;
            set_caption("One sec...", 10);
            ESP_LOGW(TAG, "upload broke off: waiting for Wi-Fi, then sending the question again");
            for (int t = 0; t < 5000 && !sync_connected(); t += 100) vTaskDelay(pdMS_TO_TICKS(100));
        }
        esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = REPLY_WAIT_MS, .buffer_size = 4096 };
        sync_http_tls(&cfg);
        c = esp_http_client_init(&cfg);
        esp_http_client_set_header(c, "Content-Type", "audio/wav");
        sync_http_auth(c, HTTP_METHOD_POST, url, true, &s_ask_seal);   // a fresh signature for every try (single use when away)
        esp_http_client_set_header(c, "X-Puffs-Session", s_session);
        if (*s_ask_alert) esp_http_client_set_header(c, "X-Puffs-Alert", s_ask_alert);   // about that alert
        if (music_ask_lately()) esp_http_client_set_header(c, "X-Puffs-Music", "1");   // "play" is that request then, not the old queue
        if (audio_incognito()) esp_http_client_set_header(c, "X-Puffs-Silent", "1");   // no voice made on the Mac

        esp_http_client_set_timeout_ms(c, CONNECT_MS);   // a short connect: a closed Mac is said fast
        bool reachable = sync_connected() && esp_http_client_open(c, -1) == ESP_OK;   // -1: chunked upload
        esp_http_client_set_timeout_ms(c, REPLY_WAIT_MS);
        if (!reachable) {
            if (attempt == 0 && s_total >= MIN_SAMPLES / 4) continue;   // already talking: try once more
            // Keep listening while BOOT is held (the voice arc and bars still
            // move), and say what went wrong only when you let go
            for (int t = 0; t < 30000 && !s_released; t += 50) vTaskDelay(pdMS_TO_TICKS(50));
            if (!sync_connected()) fail_why("wifi", "Not on Wi-Fi. Try again in a moment.");
            else fail_why("mac-offline", MAC_UNSENT_MSG);
            break;
        }
        // WAV header with an open-ended length, then audio as it's captured
        uint8_t hdr[44];
        wav_make_header(hdr, CONFIG_PUFFS_SAMPLE_RATE, 1, 0x7FFFFFF0);
        bool ok = send_chunk(c, hdr, sizeof(hdr));
        if (!caption_up) {
            caption_up = true;
            xTaskCreateWithCaps(caption_task, "caption", 8192, NULL, 4, NULL, MALLOC_CAP_SPIRAM);   // stacks in PSRAM: internal RAM is for Wi-Fi; 8 KB because away each poll is a TLS handshake plus the seal
        }
        size_t sent = 0;
        for (;;) {
            size_t have;
            const ptt_rec_t *rec = audio_ptt_peek(&have);
            if (s_take) { rec = s_take; have = s_take_n; }
            bool released = s_released;
            if (released) have = s_total;
            if (ok && have > sent) {
                size_t n = have - sent;
                const int16_t *buf = ptt_rec_at(rec, sent, n > 4096 ? 4096 : n, &n);   // (up to its piece's end)
                ok = buf && send_chunk(c, buf, n * sizeof(int16_t));
                sent += n;
                continue;
            }
            if (!ok || released) break;
            vTaskDelay(pdMS_TO_TICKS(60));
        }
        if (!ok && attempt == 0) {   // broke off mid-question: wait for the let-go, then send it all again
            for (int t = 0; t < 30000 && !s_released; t += 50) vTaskDelay(pdMS_TO_TICKS(50));
            if (s_total >= MIN_SAMPLES) continue;
        }
        if (s_total < MIN_SAMPLES) {
            result = 2;   // just a tap-and-hold blip: drop it quietly
        } else if (!ok || !send_chunk(c, NULL, 0)) {
            fail_why("upload", "Couldn't send that to your Mac. Try again.");
        } else {
            if (attempt) ESP_LOGI(TAG, "question sent on the second try");
            s_t_sent = esp_timer_get_time() / 1000;
            int len = esp_http_client_fetch_headers(c);
            int status = esp_http_client_get_status_code(c);
            s_t_headers = esp_timer_get_time() / 1000;
            ESP_LOGI(TAG, "ask: all sent %lld ms after the press, the Mac answered %lld ms after that", s_t_sent - s_t_start, s_t_headers - s_t_sent);
            if (len < 0) {
                fail_slow("no-answer");
            } else if (status != 200) {
                ESP_LOGW(TAG, "bridge status %d", status);
                fail_why(status == 401 ? "auth" : "bridge-error",
                         status == 401 ? "Your Mac didn't accept the keychain. Check the token." : "Your Mac had a problem. Try again.");
            } else if (play_reply(c)) {
                result = 1;
            } else if (!*s_heard) {
                result = 2;   // the Mac heard no words: close quietly, beep only (9 Dec)
            } else if (esp_timer_get_time() / 1000 - s_t_headers > REPLY_WAIT_MS - 1000) {
                fail_slow("reply-timeout");
            } else {
                fail_why("empty", "Puffs didn't answer. Try again.");
            }
        }
        break;
    }
done:
    s_ask_alert[0] = 0;   // only the one question
    if (c) {
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }
    sync_http_done(&s_ask_seal);
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    ESP_LOGI(TAG, "ask %s: %u samples captured, %u sent%s", result == 1 ? "answered" : result == 2 ? "dropped (too short)" : "failed",
             (unsigned)s_total, (unsigned)(s_total), *s_err ? "" : "");
    audio_ptt_drop(s_take);
    s_take = NULL;
    audio_ptt_release();   // done reading the question: its pieces go back (no-op while still listening)
    s_busy = false;
    app_post(EV_TALK_DONE, result);
    vTaskDeleteWithCaps(NULL);
}

void talk_hush(void)
{
    if (!s_hush) ESP_LOGI(TAG, "speech stopped (Messages closed)");
    s_hush = true;
}

static volatile bool s_quieted;
bool talk_hushed(void) { return s_hush; }
bool talk_take_quieted(void) { bool q = s_quieted; s_quieted = false; return q; }
void talk_quiet(void)
{
    if (!s_busy || s_hush) return;
    s_hush = true;
    s_quieted = true;
    if (SPEAKER_ON) audio_speaker_on(false);   // what's already queued too
    ESP_LOGI(TAG, "speech stopped (a video opened)");
}

// BOOT while it answers: the voice stops now, every word of the answer shows,
// and main opens the mic for your next turn once this one is closed
void talk_interrupt(void)
{
    if (s_cut) return;
    s_cut_at = esp_timer_get_time();
    s_cut = true;
    s_hush = true;
    // silence now: the sound already queued for the speaker (up to ~100 ms) would
    // otherwise still play out after the press
    if (SPEAKER_ON) audio_speaker_on(false);
    ESP_LOGI(TAG, "interrupted: voice stopped (muted in %lld us)", esp_timer_get_time() - s_cut_at);
}

bool talk_start(void)
{
    s_hush = false;
    s_quieted = false;
    s_cut = false;
    if (s_busy) return false;
    if (!s_pcm) s_pcm = heap_caps_malloc(1024 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_text) s_text = heap_caps_malloc(2400, MALLOC_CAP_SPIRAM);   // a whole dictated email
    if (!s_last) s_last = heap_caps_malloc(208, MALLOC_CAP_SPIRAM);
    if (!s_pcm || !s_text || !s_last) return false;
    s_busy = true;
    s_released = s_take != NULL;   // (made earlier: nothing to listen for)
    s_working = false;
    s_t_sent = 0;
    s_total = s_take ? s_take_n : 0;
    s_cap_idx = 0;
    s_caption[0][0] = 0;
    snprintf(s_session, sizeof(s_session), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    if (xTaskCreateWithCaps(talk_task, "talk", 6144, NULL, 5, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_busy = false;
        return false;
    }
    voicechat_wake();   // Voice chat (beta): its record screen
    return true;
}

bool talk_start_take(ptt_rec_t *rec, size_t n, const char *alert)
{
    if (s_busy || !rec) return false;
    s_take = rec;
    s_take_n = n;
    talk_ask_about(alert);
    if (talk_start()) return true;
    s_take = NULL;
    return false;
}
bool talk_sent(void) { return s_busy && s_released && s_t_sent > 0; }

const char *talk_about_id(void) { return s_ask_alert; }
bool talk_about_alert(void) { return s_ask_alert[0]; }
void talk_ask_about(const char *alert) { strlcpy(s_ask_alert, alert ? alert : "", sizeof(s_ask_alert)); }

bool talk_start_text(const char *word, const char *alert)
{
    if (!word || !*word || s_busy) return false;
    strlcpy(s_typed, word, sizeof(s_typed));
    strlcpy(s_typed_alert, alert ? alert : "", sizeof(s_typed_alert));
    s_released = true;   // nothing to stream
    if (!talk_start()) { s_typed[0] = 0; return false; }
    s_released = true;
    return true;
}

void talk_finish(size_t total_samples)
{
    s_total = total_samples;
    s_released = true;
}

bool talk_working(void) { return s_working; }
// Voice chat (beta, voicechat.c): the mic is open for this ask, and what was sent when it closed (0: cancelled)
bool talk_listening(void) { return s_busy && !s_released; }
size_t talk_sent_samples(void) { return s_total; }

// ------------------------------------------------------------ conversations
//
// Each conversation (from the first answer until the chat goes back to the
// pal) is one Markdown file on the card, in the vault's layout:
//   /sdcard/puffs/Conversations/2026-12-08 17.15.03.md
// Same front matter and lines as the Mac bridge's Conversations/<date>.md.
#define CONV_DIR STORAGE_ROOT "/puffs/Conversations"
static char s_conv_path[80];

bool talk_conversation_active(void) { return s_conv_path[0] != 0; }
void talk_conversation_end(void) { s_conv_path[0] = 0; }

static void clock_text(char *out, size_t n, const struct tm *tm)   // "5:15 PM"
{
    int h = tm->tm_hour % 12;
    snprintf(out, n, "%d:%02d %s", h ? h : 12, tm->tm_min, tm->tm_hour < 12 ? "AM" : "PM");
}

void talk_log_exchange(const char *you, const char *claude)
{
    if (!storage_ready() || !claude || !*claude || test_no_history()) return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    bool dated = wallclock_valid();
    FILE *f;
    if (!s_conv_path[0]) {
        mkdir(CONV_DIR, 0775);
        if (dated) strftime(s_conv_path, sizeof(s_conv_path), CONV_DIR "/%Y-%m-%d %H.%M.%S.md", &tm);
        else snprintf(s_conv_path, sizeof(s_conv_path), CONV_DIR "/undated %08lx.md", (unsigned long)esp_random());
        f = fopen(s_conv_path, "w");
        if (!f) {
            ESP_LOGW(TAG, "can't create %s", s_conv_path);
            s_conv_path[0] = 0;
            return;
        }
        static const char *const DAY[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
        static const char *const MON[] = { "January", "February", "March", "April", "May", "June", "July",
                                           "August", "September", "October", "November", "December" };
        char date[16] = "unknown", hm[12] = "";
        if (dated) {
            strftime(date, sizeof(date), "%Y-%m-%d", &tm);
            clock_text(hm, sizeof(hm), &tm);
        }
        fprintf(f, "---\ntype: puffs-conversation\ndate: %s\nsource: keychain\ntags: [puffs, claude]\n---\n", date);
        if (dated) fprintf(f, "# Talk with Claude, %s, %s %d, %s\n", DAY[tm.tm_wday], MON[tm.tm_mon], tm.tm_mday, hm);
        else fprintf(f, "# Talk with Claude\n");
        ESP_LOGI(TAG, "conversation log: %s", s_conv_path);
    } else {
        f = fopen(s_conv_path, "a");
        if (!f) {
            ESP_LOGW(TAG, "can't append to %s", s_conv_path);
            return;
        }
    }
    char hm[12] = "";
    if (dated) clock_text(hm, sizeof(hm), &tm);
    fprintf(f, "\n**%s%syou:** %s\n\n**Claude:** %s\n", hm, *hm ? ", " : "", you && *you ? you : "(not heard)", claude);
    if (fclose(f) != 0) ESP_LOGW(TAG, "conversation log: write failed");
}
