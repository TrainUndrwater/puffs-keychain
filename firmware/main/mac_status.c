// mac_status.c: What the Mac is up to (milestone 5+).
// (the header, mac_status.h, describes how it is used)
#include "mac_status.h"
#include "mynotes.h"
#include "voicechat.h"
#include "storage.h"
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "live.h"
#include "cam_own.h"
#include "live_allow.h"
#include "live_kit_logic.h"
#include "month_count.h"
#include "app.h"
#include "sync.h"
#include "talk.h"
#include "ota.h"
#include "watch.h"
#include "draw.h"
#include "use_log.h"
#include "voices.h"
#include "vnotes.h"

static SemaphoreHandle_t s_lock;
static bool s_working;
static volatile bool s_online;
static int s_count;
static char s_task[48];
static char s_wkind[12];
static char s_wtext[48];
static char s_sugg[160];
static volatile bool s_live_none;    // the Mac answers with live voice off ("live": null): no such talk while it's there, what is kept stays
static char s_done[48];
static int s_done_seq = -1;
// A drawing asked as a call was hung up on went out on the call's closed line and was never drawn.
// The Mac now offers it on this check-in (puffs_live_link.py status_draw, until it sees its answer echoed); each seq
// is drawn once, however many answers carry it
static double s_draw_seq;   // -1: not seen yet, so old news isn't announced at boot

#define POLL_MS     5000    // while you're using it, or the Mac is working on something
#define POLL_IDLE_MS 20000  // nobody around: a quarter of the Wi-Fi wake-ups (efficiency, 10 Dec)
#define ACTIVE_MS   120000
#define BODY_MAX    2048
// The Mac speaks up (19 Dec: option 4): at home, once the bridge has shown it can hold an
// answer ("v" in it), each check-in asks it to hold up to HOLD_S until something changes. A resting
// keychain then makes about one request a minute instead of 3 to 12, and a camera event arrives
// within a second. An older bridge answers at once with no "v": the 5 s / 20 s cadence stays.
#define HOLD_S      50
#define HOLD_GAP_MS 1000    // never two check-ins closer than this, whatever the bridge does
static char s_v[17];        // the bridge's key for what we last got ("" = it can't hold)

static void copy_str(char *dst, size_t n, const cJSON *item)
{
    const char *v = cJSON_IsString(item) ? item->valuestring : "";
    snprintf(dst, n, "%s", v);
}

static int said(const cJSON *live, const char *what)   // live_allow_said's
{
    const cJSON *v = cJSON_GetObjectItem(live, what);
    return cJSON_IsBool(v) ? cJSON_IsTrue(v) : -1;
}

static void apply(const char *body)
{
    cJSON *root = cJSON_Parse(body);
    if (!root) return;
    const cJSON *tasks = cJSON_GetObjectItem(root, "tasks");
    int count = cJSON_IsArray(tasks) ? cJSON_GetArraySize(tasks) : 0;
    const cJSON *first = count ? cJSON_GetArrayItem(tasks, 0) : NULL;
    const cJSON *weather = cJSON_GetObjectItem(root, "weather");

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was = s_working;
    s_count = count;
    s_working = count > 0;
    copy_str(s_task, sizeof(s_task), first ? cJSON_GetObjectItem(first, "name") : NULL);
    copy_str(s_wkind, sizeof(s_wkind), cJSON_IsObject(weather) ? cJSON_GetObjectItem(weather, "kind") : NULL);
    copy_str(s_wtext, sizeof(s_wtext), cJSON_IsObject(weather) ? cJSON_GetObjectItem(weather, "text") : NULL);
    copy_str(s_sugg, sizeof(s_sugg), cJSON_GetObjectItem(root, "suggestion"));
    const char *model = cJSON_GetStringValue(cJSON_GetObjectItem(root, "model"));
    if (model) voices_gpt_from_mac(!strcmp(model, "gpt"));   // the main switch is Puffs': told if it differs
    const cJSON *pick = cJSON_GetObjectItem(root, "pick"), *pick_id = cJSON_GetObjectItem(pick, "id");   // ...but a pick in the Mac's app
    const char *pick_use = cJSON_GetStringValue(cJSON_GetObjectItem(pick, "use"));
    if (cJSON_IsNumber(pick_id) && pick_use) voices_gpt_picked(pick_id->valueint, pick_use);
    const cJSON *live = cJSON_GetObjectItem(root, "live");   // not there, or null: what is kept stays
    s_live_none = cJSON_IsNull(live);
    live_allow_said(said(live, "video"), said(live, "alerts"));
    const cJSON *done = cJSON_GetObjectItem(root, "done");
    const cJSON *seq = cJSON_IsObject(done) ? cJSON_GetObjectItem(done, "seq") : NULL;
    bool announce = false;
    if (cJSON_IsNumber(seq) && seq->valueint != s_done_seq) {
        announce = s_done_seq >= 0;
        s_done_seq = seq->valueint;
        copy_str(s_done, sizeof(s_done), cJSON_GetObjectItem(done, "show"));
    } else if (!cJSON_IsObject(done) && s_done_seq < 0) {
        s_done_seq = 0;
    }
    bool now = s_working;
    xSemaphoreGive(s_lock);
    // the Mac can't open a connection to the keychain (19 Dec), so the check-in carries a new
    // build for it to fetch, and the newest camera event
    const cJSON *dr = cJSON_GetObjectItem(root, "draw");
    const cJSON *dseq = cJSON_IsObject(dr) ? cJSON_GetObjectItem(dr, "seq") : NULL;
    const char *dsub = cJSON_IsObject(dr) ? cJSON_GetStringValue(cJSON_GetObjectItem(dr, "subject")) : NULL;
    if (cJSON_IsNumber(dseq) && dsub && *dsub && dseq->valuedouble != s_draw_seq) {
        s_draw_seq = dseq->valuedouble;
        bool started = draw_start_change(dsub, cJSON_IsTrue(cJSON_GetObjectItem(dr, "animated")), cJSON_GetStringValue(cJSON_GetObjectItem(dr, "change")));
        use_log("drawing: asked as a call closed, handed over on the check-in (%s)", started ? "started" : "not started");
    }
    const cJSON *ota = cJSON_GetObjectItem(root, "ota");
    const cJSON *osz = cJSON_IsObject(ota) ? cJSON_GetObjectItem(ota, "size") : NULL;
    const cJSON *osha = cJSON_IsObject(ota) ? cJSON_GetObjectItem(ota, "sha256") : NULL;
    if (cJSON_IsNumber(osz) && cJSON_IsString(osha))   // "now": the owner said push (puffs_ota.py --now, 27 Dec)
        ota_offer((long)osz->valuedouble, osha->valuestring, cJSON_IsTrue(cJSON_GetObjectItem(ota, "now")));
    else ota_offer(0, NULL, false);
    const cJSON *shot = cJSON_GetObjectItem(root, "shot");   // a screenshot asked for on the Mac (tools/puffs_screen.py --via-bridge)
    const cJSON *shot_scr = cJSON_GetObjectItem(root, "shot_screen");
    if (cJSON_IsNumber(shot)) sync_shot_wanted((long)shot->valuedouble, cJSON_IsString(shot_scr) ? shot_scr->valuestring : "");
    const cJSON *fp = cJSON_GetObjectItem(root, "fp");   // the Mac's face profiles' stamp (voicechat.c fetches a new one)
    if (cJSON_IsString(fp) && strlen(fp->valuestring) < 20) voicechat_profiles_offer(fp->valuestring);
    const cJSON *cam = cJSON_GetObjectItem(root, "camera");
    if (cJSON_IsString(cam)) watch_camera_seen(cam->valuestring);
    cam_own_mac_mutes(cJSON_GetObjectItem(root, "mutes"));   // the cameras' mutes and pause, as the Mac has them
#if CONFIG_PUFFS_LIVE_VOICE
    mynotes_offer(cJSON_GetStringValue(cJSON_GetObjectItem(root, "mn")));   // the notes' copy: the Mac's stamp, or "off"
#endif
#if CONFIG_PUFFS_LIVE_VOICE
    month_heard(cJSON_GetObjectItem(root, "oa"));   // what the Mac paid OpenAI this month (month_logic.h)
#endif
    const cJSON *v = cJSON_GetObjectItem(root, "v");
    bool v_ok = cJSON_IsString(v) && strlen(v->valuestring) < sizeof(s_v) && strspn(v->valuestring, "0123456789abcdef") == strlen(v->valuestring);
    snprintf(s_v, sizeof(s_v), "%s", v_ok ? v->valuestring : "");
    cJSON_Delete(root);

    if (now != was) app_post(EV_MAC_WORKING, now);
    if (announce) app_post(EV_MAC_DONE, 0);
}

static void forget(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was = s_working;
    s_working = false;
    s_count = 0;
    s_task[0] = 0;
    xSemaphoreGive(s_lock);
    if (was) app_post(EV_MAC_WORKING, 0);
}

static volatile bool s_poll_now;   // a Bluetooth nudge: check in as soon as Wi-Fi is up
void mac_status_poll_soon(void) { s_poll_now = true; }

static volatile int s_checks;
int mac_status_checks(void) { return s_checks; }

static volatile bool s_gone;      // /status unanswered 3 times in a row over 15 s, outside a call (mac_gone)
static volatile bool s_call_unreached;   // a call found the Mac not answering (22 Dec: 11 s to connect, twice):
void mac_call_unreached(void) { s_call_unreached = true; }   // the next calls go straight to OpenAI until it answers again
bool mac_known_offline(void) { return s_gone || s_call_unreached; }

// The client's two buffers over 1 KB, so they come from PSRAM: the default 512 bytes each were internal RAM, held
// through every long poll (22 Dec, internal RAM at 6 KB)
#define HTTP_BUF 1536

// One quick GET /status: does the bridge answer within timeout_ms? (an ask checks before saying
// the Mac is asleep, so a Mac that just woke isn't called offline)
bool mac_probe(int timeout_ms)
{
    if (!sync_connected()) return false;
    char url[160];
    snprintf(url, sizeof(url), "%s/status", sync_bridge_url());
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = timeout_ms, .buffer_size = HTTP_BUF, .buffer_size_tx = HTTP_BUF };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    sync_seal_t *seal = NULL;
    sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
    bool ok = esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
              esp_http_client_get_status_code(c) == 200;
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    if (ok) s_gone = false, s_call_unreached = false;
    return ok;
}

static void poll_task(void *arg)
{
    static char body[BODY_MAX];
    char url[200];
    sync_seal_t *seal = NULL;
    int failures = 0;
    int64_t failing_since = 0, wifi_since = 0;   // the first of these failures; Wi-Fi gone since, ms
    int wifi_gone = 0;           // checks skipped in a row, no Wi-Fi
    bool last_ok = false;
    for (;;) {
        // held: straight on (after a short gap). Otherwise 5 s when in use, 20 s when idle; a
        // touch while idle polls again within 5 s
        bool hold = last_ok && s_v[0] && !sync_away() && !ota_settling();   // away is TLS through the funnel: no holding
        if (hold) {
            vTaskDelay(pdMS_TO_TICKS(HOLD_GAP_MS));
        } else {
            int64_t since = 0;
            for (;;) {
                vTaskDelay(pdMS_TO_TICKS(1000));
                since += 1000;
                bool busy = s_working || app_idle_ms() < ACTIVE_MS || !app_on_battery();   // on the charger: every 5 s (camera events, flashes)
                if (since >= (busy ? POLL_MS : POLL_IDLE_MS) || (s_poll_now && sync_connected())) break;
            }
        }
        if (sync_connected() && !talk_busy()) s_poll_now = false;
        if (!sync_connected() || talk_busy()) {
            if (!sync_connected()) {
                s_v[0] = 0;   // a new connection starts with a plain check-in
                int64_t now = esp_timer_get_time() / 1000;
                failures = 0;   // the check-ins count afresh once it's back
                if (!wifi_gone++) wifi_since = now;
                if (s_online && mac_gone(wifi_gone, now - wifi_since, live_busy())) {   // Wi-Fi gone a while, not a blip
                    s_online = false;
                    forget();
                }
            }
            last_ok = false;
            continue;
        }
        wifi_gone = 0;
        if (hold) snprintf(url, sizeof(url), "%s/status?wait=%d&v=%s", sync_bridge_url(), HOLD_S, s_v);
        else snprintf(url, sizeof(url), "%s/status", sync_bridge_url());   // home or away, as of now
        // a voice note that waits here is said each time, so a Mac that slept, restarted or failed to fetch it needs no timer
        int notes = vnotes_waiting();
        if (notes) snprintf(url + strlen(url), sizeof(url) - strlen(url), "%cnotes=%d", hold ? '&' : '?', notes);
#if CONFIG_PUFFS_LIVE_VOICE
        char month[24];
        month_say(month, sizeof(month));
        snprintf(url + strlen(url), sizeof(url) - strlen(url), "%cp=%s", hold || notes ? '&' : '?', month);
#endif
        voices_gpt_report(url, sizeof(url));
        esp_http_client_config_t cfg = { .url = url, .timeout_ms = hold ? (HOLD_S + 8) * 1000 : 3000, .buffer_size = HTTP_BUF,
                                         .buffer_size_tx = HTTP_BUF };
        sync_http_tls(&cfg);
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
        bool ok = false;
        if (esp_http_client_open(c, 0) == ESP_OK) {
            esp_http_client_fetch_headers(c);
            if (esp_http_client_get_status_code(c) == 200) {
                int n = 0, k;
                while (n < BODY_MAX - 1 && (k = sync_http_read(c, seal, body + n, BODY_MAX - 1 - n)) > 0) n += k;
                body[n] = 0;
                if (sync_http_complete(seal) || n == BODY_MAX - 1) {
                    apply(body);
                    ok = true;
                }
            }
        }
        esp_http_client_cleanup(c);
        sync_http_done(&seal);
        sync_bridge_checkin(ok);   // the Mac's address: kept after a good one, looked up again in the background
        last_ok = ok;
        if (!ok) s_v[0] = 0;   // back to the plain cadence until the bridge answers again
        if (ok) ota_poll();   // a flash's report (ota.c)
        int64_t now = esp_timer_get_time() / 1000;
        if (ok) {
            if (s_gone) storage_event("mac: bridge answering again");
            failures = 0;
            s_gone = false;
            s_call_unreached = false;
            s_checks++;
            s_online = true;
        } else {
            if (!failures++) failing_since = now;
            // a short gap (weak Wi-Fi, -71 dBm on 22 Dec) says nothing, and a call goes on without the Mac: offline only
            // after 15 s of it, outside a call (owner: a "Mac not connected" notice while chatting)
            if (!s_gone && mac_gone(failures, now - failing_since, live_busy())) {   // bridge not running: stop showing old jobs
                storage_event("mac: bridge not answering /status (Wi-Fi up)");
                s_gone = true;
                s_online = false;
                forget();
            }
        }
    }
}

bool mac_online(void)
{
    return s_online;
}

void mac_status_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    xTaskCreatePinnedToCoreWithCaps(poll_task, "mac_status", 6144, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM);
}

#define GETTER(name, var) \
    const char *name(void) { static char out[sizeof(var)]; if (!s_lock) return ""; xSemaphoreTake(s_lock, portMAX_DELAY); \
        memcpy(out, var, sizeof(var)); xSemaphoreGive(s_lock); return out; }
GETTER(mac_task_name, s_task)
GETTER(mac_weather_kind, s_wkind)
GETTER(mac_weather_text, s_wtext)
bool mac_live_video(void) { return live_allow_video() && !(s_live_none && s_online); }
bool mac_live_alerts(void) { return live_allow_alerts() && !(s_live_none && s_online); }
GETTER(mac_suggestion, s_sugg)
GETTER(mac_done_text, s_done)

bool mac_working(void) { return s_working; }
int mac_task_count(void) { return s_count; }
