// nest.h: the task, Google, OpenAI. Everything big is in PSRAM
#include "nest.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "cam_alert_logic.h"
#include "camplay.h"
#include "cam_own.h"     // muted? and a row for what was held back
#include "cam_alert.h"   // cam_alert_make_room_long: the face lets go for a picture (27 Dec)
#include "bigbuf.h"
#include "sprites.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_jpeg_enc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "h264_still.h"
#include "house_notes.h"
#include "live.h"
#include "live_kit.h"
#include "live_kit_logic.h"
#include "mac_status.h"
#include "month_count.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha1.h"
#include "nest_logic.h"
#include "nest_rtc.h"
#include "nvs.h"
#include "sonos_parse.h"      // sp_device_text: only letters the screen can draw
#include "sync.h"
#include "talk.h"
#include "use_log.h"
#include "watch.h"

static const char *TAG = "nest";
#define NS          "nest"          // NVS: "kit", the JSON as the Mac sent it
#define TOKEN_URL   "https://oauth2.googleapis.com/token"
#define PUBSUB      "https://pubsub.googleapis.com/v1/"
#define SDM         "https://smartdevicemanagement.googleapis.com/v1/"
#define OPENAI      "https://api.openai.com/v1/responses"
#define BUF         32768           // Google's answers: a few events, or a live view's description
#define TOKEN_MAX   2048
#define PULL_MS     60000           // Google holds an empty pull for a while; past this it's asked again
#define KIT_HOURLY  (60 * 60 * 1000LL)
#define KIT_RETRY   60000
#define PIC_W       640             // what OpenAI sees
#define ROOM_FREE   (1100 * 1024)   // a live view and then its decoder: about 0.85 MB at the most
#define ROOM_BLOCK  (560 * 1024)
#define ROOM_IRAM   (14 * 1024)     // a call's own low point is 15 KB
#define EVENTS      5

static SemaphoreHandle_t s_mu;
static TaskHandle_t s_task;
static EXT_RAM_BSS_ATTR nest_kit_t s_kit;                 // the task's own; s_raw is shared with nest_tick (s_mu)
static EXT_RAM_BSS_ATTR char s_raw[NEST_KIT_MAX + 1];
static EXT_RAM_BSS_ATTR char s_token[TOKEN_MAX], s_auth[TOKEN_MAX + 8];
static EXT_RAM_BSS_ATTR nest_limits_t s_limits;
static int64_t s_token_until, s_kit_next, s_kit_tried = -KIT_RETRY;
static atomic_bool s_have, s_save, s_erase, s_signin_bad, s_big;   // s_big: a live view or its decoder has memory
static _Atomic int64_t s_heard;
static int64_t s_try;                                     // nest_light's (main task)
static char *s_buf;                                       // BUF, the task's; only while it fetches or listens (buf_take)
static EXT_RAM_BSS_ATTR char s_seen[16][12];              // the last alerts, shown or not: Google sends an event again as it goes on
static int s_seen_at;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static void *ps(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
static bool busy(void) { return live_busy() || talk_busy(); }
// The 32 KB answer buffer only while it's used (27 Dec memory batch: held all day for a Google listen that comes only
// with the Mac off): taken for a kit fetch or a listening stretch, given back after. None: that round waits.
static bool buf_take(void)
{
    if (!s_buf) s_buf = heap_caps_calloc(1, BUF, MALLOC_CAP_SPIRAM);
    return s_buf != NULL;
}
static void buf_drop(void)
{
    if (s_buf) { memset(s_buf, 0, BUF); heap_caps_free(s_buf); s_buf = NULL; }
}

// ---------------------------------------------------------------- the kit
void nest_init(void)
{
    s_mu = xSemaphoreCreateMutex();
    nvs_handle_t h;
    if (!s_mu || nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof(s_raw);
    if (nvs_get_str(h, "kit", s_raw, &n) == ESP_OK && nest_kit_read(&s_kit, s_raw)) atomic_store(&s_have, true);
    else memset(s_raw, 0, sizeof(s_raw));
    nvs_close(h);
    ESP_LOGI(TAG, "%s", atomic_load(&s_have) ? "Google's sign-in is kept" : "none kept");
}

void nest_tick(void)
{
    if (!s_mu || !(atomic_load(&s_save) || atomic_load(&s_erase))) return;
    if (xSemaphoreTake(s_mu, 0) != pdTRUE) return;        // next time round
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        esp_err_t e = ESP_OK;
        if (atomic_exchange(&s_erase, false)) nvs_erase_key(h, "kit");
        if (atomic_exchange(&s_save, false) && s_raw[0]) e = nvs_set_str(h, "kit", s_raw);
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
        if (e != ESP_OK) use_log("nest: its kit wasn't saved (%s)", esp_err_to_name(e));
    }
    unlock();
}

static void kit_fetch(void)   // at home, from the Mac, sealed (as live_kit.c)
{
    char url[192];
    snprintf(url, sizeof(url), "%s/camera/kit?have=%s", sync_bridge_url(), s_kit.v);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 5000, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return;
    sync_seal_t *seal = NULL;
    int status = 0, n = 0, k;
    sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
    bool reached = seal && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0;
    if (reached) {
        status = esp_http_client_get_status_code(c);
        if (status == 200 || status == 410) {
            while (n < NEST_KIT_MAX && (k = sync_http_read(c, seal, s_buf + n, NEST_KIT_MAX - n)) > 0) n += k;
            reached = sync_http_complete(seal);
        }
    }
    s_buf[n] = 0;
    nest_kit_t *got = ps(sizeof(*got));
    bool good = reached && status == 200 && got && nest_kit_read(got, s_buf);
    kit_act_t a = kit_reply(status, reached, good);
    lock();
    if (a == KIT_STORE) {
        strlcpy(s_raw, s_buf, sizeof(s_raw));
        s_kit = *got;
        s_token[0] = 0;
        atomic_store(&s_have, true);
        atomic_store(&s_signin_bad, false);
        atomic_store(&s_save, true);
    } else if (a == KIT_ERASE) {
        memset(s_raw, 0, sizeof(s_raw));
        memset(&s_kit, 0, sizeof(s_kit));
        memset(s_token, 0, sizeof(s_token));
        if (atomic_exchange(&s_have, false)) atomic_store(&s_erase, true);
    }
    unlock();
    if (a == KIT_STORE || a == KIT_ERASE || !reached || (status != 204 && status != 404 && status != 503))
        use_log("nest: kit %s %d%s", reached ? "answer" : "no answer", status, a == KIT_STORE ? ", kept" : a == KIT_ERASE ? ", none now" : "");
    if (got) memset(got, 0, sizeof(*got));
    heap_caps_free(got);
    memset(s_buf, 0, NEST_KIT_MAX + 1);
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    s_kit_next = reached && status != 503 ? now_ms() + KIT_HOURLY : 0;   // 503: the Mac is asking Google
}

// ---------------------------------------------------------------- HTTPS
static bool may_listen(void)
{
    nest_when_t w = { .kit = atomic_load(&s_have), .wifi = sync_connected(), .away = sync_away(), .mac_gone = mac_known_offline(),
                      .night = watch_is_night(), .busy = busy(), .signin_bad = atomic_load(&s_signin_bad) };
    return nest_listen(&w);
}
static bool give_up(void) { return busy() || !sync_connected(); }

static esp_http_client_handle_t https(const char *url)
{
    esp_http_client_config_t cfg = { .url = url, .method = HTTP_METHOD_POST, .timeout_ms = 10000, .buffer_size = 2048,
                                     .buffer_size_tx = 3072, .crt_bundle_attach = esp_crt_bundle_attach, .keep_alive_enable = true,
                                     .disable_auto_redirect = true };
    return esp_http_client_init(&cfg);
}

// One POST; its answer into s_buf. Looks up every second, so a call or the Mac coming back is never held up by it.
// The status; 0: no answer; -1: stopped (still = may_listen or not give_up)
static int post(esp_http_client_handle_t c, const char *url, const char *type, bool auth, const char *body, int wait_ms, bool (*go_on)(void))
{
    int n = strlen(body), out = 0, in = 0, k;
    s_buf[0] = 0;
    esp_http_client_set_url(c, url);
    esp_http_client_set_timeout_ms(c, 10000);
    esp_http_client_set_header(c, "Content-Type", type);
    if (auth) esp_http_client_set_header(c, "Authorization", s_auth); else esp_http_client_delete_header(c, "Authorization");
    if (esp_http_client_open(c, n) != ESP_OK) { esp_http_client_close(c); return 0; }
    while (out < n && (k = esp_http_client_write(c, body + out, n - out)) > 0) out += k;
    esp_http_client_set_timeout_ms(c, 1000);
    int64_t end = now_ms() + wait_ms, h = -1;
    while (out == n) {
        h = esp_http_client_fetch_headers(c);
        if (h != -ESP_ERR_HTTP_EAGAIN) break;
        if (!go_on()) { esp_http_client_close(c); return -1; }
        if (now_ms() > end) break;
    }
    if (h < 0) { esp_http_client_close(c); return 0; }
    int status = esp_http_client_get_status_code(c);
    while (in < BUF - 1) {
        k = esp_http_client_read(c, s_buf + in, BUF - 1 - in);
        if (k == -ESP_ERR_HTTP_EAGAIN && now_ms() < end && go_on()) continue;
        if (k <= 0) break;
        in += k;
    }
    s_buf[in] = 0;
    if (!esp_http_client_is_complete_data_received(c)) { esp_http_client_close(c); return 0; }
    return status;
}
static bool until_stopped(void) { return !give_up(); }

static int form(char *out, size_t n, const char *key, const char *val)   // &key=val, percent-coded
{
    int k = snprintf(out, n, "&%s=", key);
    for (; *val && k + 4 < (int)n; val++) {
        unsigned char ch = *val;
        if ((ch >= '0' && ch <= '9') || ((ch | 32) >= 'a' && (ch | 32) <= 'z') || strchr("-_.~", ch)) out[k++] = ch;
        else k += snprintf(out + k, 4, "%%%02X", ch);
    }
    out[k] = 0;
    return k;
}

static bool token(void)   // an hour's pass from Google; false: none (s_signin_bad: ask the owner)
{
    if (s_token[0] && now_ms() < s_token_until) return true;
    esp_http_client_handle_t c = https(TOKEN_URL);
    const size_t cap = 3 * (sizeof(s_kit.client) + sizeof(s_kit.secret) + sizeof(s_kit.refresh)) + 128;
    char *b = ps(cap);
    int status = 0;
    if (c && b) {
        int k = snprintf(b, cap, "grant_type=refresh_token");
        k += form(b + k, cap - k, "client_id", s_kit.client);
        k += form(b + k, cap - k, "client_secret", s_kit.secret);
        form(b + k, cap - k, "refresh_token", s_kit.refresh);
        status = post(c, TOKEN_URL, "application/x-www-form-urlencoded", false, b, 15000, until_stopped);
    }
    if (b) memset(b, 0, cap);
    heap_caps_free(b);
    if (c) esp_http_client_cleanup(c);
    if (status == 200) {
        cJSON *j = cJSON_Parse(s_buf);
        char *t = cJSON_GetStringValue(cJSON_GetObjectItem(j, "access_token"));
        double secs = cJSON_GetNumberValue(cJSON_GetObjectItem(j, "expires_in"));
        if (t && strlen(t) < sizeof(s_token)) {
            strcpy(s_token, t);
            snprintf(s_auth, sizeof(s_auth), "Bearer %s", s_token);
            s_token_until = now_ms() + (int64_t)((secs > 300 ? secs : 300) - 120) * 1000;
            memset(t, 0, strlen(t));
        } else status = 0;
        cJSON_Delete(j);
    }
    memset(s_buf, 0, BUF);
    if (status == 200) return true;
    use_log("nest: Google's pass: %d", status);
    if (status == 400 || status == 401) {      // the sign-in ended: say so once, listen again with the Mac's next kit
        atomic_store(&s_signin_bad, true);
        watch_cam_local("csignin", "Cameras", "Camera sign-in expired: sign in on the Mac", time(NULL), false);
    }
    return false;
}

// ---------------------------------------------------------------- the picture
static bool still_row(void *ctx) { static int n; if (!(++n & 3)) vTaskDelay(1); return !give_up(); }

// w x h of an I420 picture (from x0, y0) as a JPEG in PSRAM, made 16 lines at a time: no whole second picture
static uint8_t *jpeg(const still_pic_t *p, int x0, int y0, int w, int h, int quality, int *n)
{
    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width = w; cfg.height = h;
    cfg.src_type = JPEG_PIXEL_FORMAT_YCbYCr;
    cfg.subsampling = JPEG_SUBSAMPLE_420;
    cfg.quality = quality;
    jpeg_enc_handle_t e = NULL;
    *n = 0;
    if (jpeg_enc_open(&cfg, &e) != JPEG_ERR_OK) return NULL;
    const int cap = 120 * 1024, bs = jpeg_enc_get_block_size(e), lines = bs / (2 * w);
    uint8_t *out = ps(cap), *blk = bs > 0 ? heap_caps_aligned_alloc(16, bs, MALLOC_CAP_SPIRAM) : NULL;
    jpeg_error_t r = JPEG_ERR_FAIL;
    if (out && blk && lines > 0 && lines % 2 == 0) for (int y = 0; y < h; y += lines) {
        int k = h - y < lines ? h - y : lines;
        nest_yuyv(p->i420, p->w, p->h, x0, y0 + y, w, k, blk);
        for (int i = k; i < lines; i++) memcpy(blk + i * 2 * w, blk + (k - 1) * 2 * w, 2 * w);   // the last block: its last line again
        r = jpeg_enc_process_with_block(e, blk, bs, out, cap, n);
        if (r < JPEG_ERR_OK) break;
    }
    jpeg_enc_close(e);
    heap_caps_free(blk);
    if (r != JPEG_ERR_OK || *n <= 4) { heap_caps_free(out); return NULL; }
    return out;
}

typedef struct { const char *device; char session[400]; } trade_t;
static bool trade(const char *offer, char *answer, size_t n, void *ctx)
{
    trade_t *t = ctx;
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "command", "sdm.devices.commands.CameraLiveStream.GenerateWebRtcStream");
    cJSON_AddStringToObject(cJSON_AddObjectToObject(b, "params"), "offerSdp", offer);
    char *body = cJSON_PrintUnformatted(b), url[280];
    cJSON_Delete(b);
    snprintf(url, sizeof(url), SDM "%s:executeCommand", t->device);
    esp_http_client_handle_t c = body ? https(url) : NULL;
    int status = c ? post(c, url, "application/json", true, body, 15000, until_stopped) : 0;
    if (c) esp_http_client_cleanup(c);
    cJSON_free(body);
    bool ok = false;
    cJSON *j = cJSON_Parse(s_buf);
    if (status == 200) {
        cJSON *r = cJSON_GetObjectItem(j, "results");
        const char *a = cJSON_GetStringValue(cJSON_GetObjectItem(r, "answerSdp")), *s = cJSON_GetStringValue(cJSON_GetObjectItem(r, "mediaSessionId"));
        if (s && strlen(s) < sizeof(t->session)) strcpy(t->session, s);
        if (a && strlen(a) < n) { strcpy(answer, a); ok = true; }
    } else {   // Google's own words about what it didn't like: no secret in them
        const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "error"), "message"));
        char shape[96];
        nest_offer_shape(offer, shape, sizeof(shape));
        use_log("nest: live view refused: %d %.80s (offer: %s)", status, m ? m : "", shape);
        if (status == 401) s_token[0] = 0;
    }
    cJSON_Delete(j);
    memset(s_buf, 0, BUF);
    return ok;
}

static void live_stop_google(const trade_t *t)
{
    if (!t->session[0]) return;
    cJSON *b = cJSON_CreateObject();
    cJSON_AddStringToObject(b, "command", "sdm.devices.commands.CameraLiveStream.StopWebRtcStream");
    cJSON_AddStringToObject(cJSON_AddObjectToObject(b, "params"), "mediaSessionId", t->session);
    char *body = cJSON_PrintUnformatted(b), url[280];
    cJSON_Delete(b);
    snprintf(url, sizeof(url), SDM "%s:executeCommand", t->device);
    esp_http_client_handle_t c = body ? https(url) : NULL;
    if (c) { post(c, url, "application/json", true, body, 5000, until_stopped); esp_http_client_cleanup(c); }
    cJSON_free(body);
}

static bool room(bool say, bool made)
{
    size_t f = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), l = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
           i = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (f >= ROOM_FREE && l >= ROOM_BLOCK && i >= ROOM_IRAM) return true;
    if (say) use_log("nest: no room for a picture%s: PSRAM %u KB, largest %u, iram %u", made ? " (face let go)" : "", (unsigned)(f / 1024),
                     (unsigned)(l / 1024), (unsigned)(i / 1024));
    return false;
}
// 27 Dec: the 9th "no picture" (Puffs' own Google path, the Mac down: "nest: no room") gets the Mac path's room-making
// (watch.c camera_still): what the camera player lets go when it lands goes first (the face's stills and read-ahead,
// the Alerts face's pictures, the cards' pixels), held while the live view and its decoder run (cam_alert_make_room_long),
// then kept ROOM_HOLD_MS for the alert's player when the still was saved, else given back at once
#define NEST_ROOM_WAIT_MS 1000
static bool make_room(void)   // true: room now; the hold is on either way (room_done)
{
    cam_alert_make_room_long(true);
    sprites_poke();   // the light dot polls slowly
    for (int w = 0; w < NEST_ROOM_WAIT_MS && !sprites_frames_released(); w += 50) vTaskDelay(pdMS_TO_TICKS(50));
    bigbuf_trim_all();   // pooled big blocks nobody holds: back to the heap, which the live view's decoder uses
    bool ok = room(true, true);
    if (ok) use_log("nest: room made for a picture (the face let go first)");
    return ok;
}
static void room_done(bool kept)
{
    cam_alert_make_room_long(false);
    if (!kept) cam_alert_make_room(false);
}

// The live view's first keyframe: the still onto the SD card, and the JPEG for OpenAI (yours to free). false: no picture
static bool picture_in(const char *id, const char *device, uint8_t **ai, int *ai_n);
static bool picture(const char *id, const char *device, uint8_t **ai, int *ai_n)
{
    bool made = !room(false, false);
    if (made && !make_room()) { room_done(false); return false; }
    bool saved = picture_in(id, device, ai, ai_n);
    if (made) room_done(saved);
    return saved;
}
static bool picture_in(const char *id, const char *device, uint8_t **ai, int *ai_n)
{
    trade_t *t = heap_caps_calloc(1, sizeof(*t), MALLOC_CAP_SPIRAM);
    if (!t) return false;
    t->device = device;
    nest_rtc_ask_t ask = { .trade = trade, .stop = give_up, .ctx = t };
    nest_rtc_log_t log;
    still_pic_t pic = { 0 };
    still_err_t e = STILL_NO_KEYFRAME;
    bool saved = false;
    size_t low = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    wifi_ps_type_t was = WIFI_PS_MIN_MODEM;
    esp_wifi_get_ps(&was);
    atomic_store(&s_big, true);
    if (busy()) { atomic_store(&s_big, false); heap_caps_free(t); return false; }   // a call began this moment
    esp_wifi_set_ps(WIFI_PS_NONE);
    for (int i = 0; i < 2 && e != STILL_OK && !give_up(); i++) {     // a second try, as the Mac does
        size_t n;
        t->session[0] = 0;
        uint8_t *key = nest_rtc_key(&ask, &n, &log);
        size_t now = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        if (now < low) low = now;
        live_stop_google(t);
        int64_t t1 = now_ms();
        if (key) {
            still_cfg_t cfg = { .alloc = ps, .release = heap_caps_free, .row = still_row, .max_w = PIC_W };
            e = h264_still(key, n, &cfg, &pic);
            heap_caps_free(key);
        }
        use_log("nest: live view try %d: offer %d google %d up %d key %d ms, %u KB, decode %d ms %dx%d%s%s%s%s", i + 1, log.offer_ms,
                log.google_ms, log.up_ms, log.key_ms, (unsigned)(n / 1024), (int)(now_ms() - t1), pic.w, pic.h, *log.why ? ", " : "", log.why,
                key && e != STILL_OK ? ", " : "", key && e != STILL_OK ? still_why() : "");
        if (key && e == STILL_UNSUPPORTED) break;                     // the next one would be the same kind
    }
    if (sync_connected() && !busy()) esp_wifi_set_ps(was);
    if (e == STILL_OK) {
        int n;
        if (pic.w >= CAM_STILL_PX && pic.h >= CAM_STILL_PX) {
            uint8_t *j = jpeg(&pic, nest_crop_x(&s_kit, device, pic.w, CAM_STILL_PX), (pic.h - CAM_STILL_PX) / 2, CAM_STILL_PX, CAM_STILL_PX, 85, &n);
            saved = j && camplay_still_save(id, j, n);
            heap_caps_free(j);
        }
        *ai = jpeg(&pic, 0, 0, pic.w & ~15, pic.h & ~1, 75, ai_n);
        heap_caps_free(pic.i420);
    }
    heap_caps_free(t);
    atomic_store(&s_big, false);
    use_log("nest: picture %s, iram low %u KB", saved ? "kept" : "not kept", (unsigned)(low / 1024));
    return saved;
}

// ---------------------------------------------------------------- OpenAI's words for it
#define HOLE "@picture@"
static char *look_body(const char *where, bool chime)
{
    house_t *h = ps(sizeof(*h));
    int notes = h ? house_notes_copy(h) : 0;
    const size_t cap = HOUSE_FILE_MAX + 200;
    char *say = ps(cap), *out = NULL;
    cJSON *b = cJSON_CreateObject(), *schema = cJSON_Parse(NEST_SCHEMA);
    if (say && b && schema) {
        int k = 0;
        if (notes) k = snprintf(say, cap, "This household's notes about what the cameras see:\n");
        for (int i = 0; i < notes && k < (int)cap - 160; i++) k += snprintf(say + k, cap - k, "%s\n", h->t[i]);
        snprintf(say + k, cap - k, "Camera: %s. Google said: %s.", where, chime ? "doorbell" : "person");
        cJSON_AddStringToObject(b, "model", HOUSE_MODEL);
        cJSON_AddStringToObject(b, "instructions", notes ? NEST_ASK NEST_ASK_NOTES : NEST_ASK);
        cJSON *m = cJSON_CreateObject(), *c;
        cJSON_AddItemToArray(cJSON_AddArrayToObject(b, "input"), m);
        cJSON_AddStringToObject(m, "role", "user");
        cJSON *parts = cJSON_AddArrayToObject(m, "content");
        cJSON_AddItemToArray(parts, c = cJSON_CreateObject());
        cJSON_AddStringToObject(c, "type", "input_image");
        cJSON_AddStringToObject(c, "image_url", "data:image/jpeg;base64," HOLE);
        cJSON_AddItemToArray(parts, c = cJSON_CreateObject());
        cJSON_AddStringToObject(c, "type", "input_text");
        cJSON_AddStringToObject(c, "text", say);
        cJSON_AddBoolToObject(b, "store", false);
        cJSON_AddStringToObject(cJSON_AddObjectToObject(b, "reasoning"), "effort", "none");
        cJSON_AddNumberToObject(b, "max_output_tokens", 200);
        cJSON *f = cJSON_AddObjectToObject(cJSON_AddObjectToObject(b, "text"), "format");
        cJSON_AddStringToObject(f, "type", "json_schema");
        cJSON_AddStringToObject(f, "name", "clip");
        cJSON_AddItemToObject(f, "schema", schema);
        schema = NULL;
        cJSON_AddBoolToObject(f, "strict", true);
        out = cJSON_PrintUnformatted(b);
    }
    cJSON_Delete(schema);
    cJSON_Delete(b);
    heap_caps_free(say);
    heap_caps_free(h);
    return out;
}

static bool put(esp_http_client_handle_t c, const char *p, int n)
{
    for (int k; n > 0; p += k, n -= k) if ((k = esp_http_client_write(c, p, n)) <= 0) return false;
    return true;
}

static void look(const char *where, bool chime, const uint8_t *jpg, int n, nest_said_t *said)
{
    memset(said, 0, sizeof(*said));
    int64_t t0 = now_ms();
    int status = 0, in = 0, k;
    char *key = heap_caps_calloc(1, KIT_KEY_MAX + 1, MALLOC_CAP_SPIRAM), *body = look_body(where, chime), *hole = body ? strstr(body, HOLE) : NULL;   // puffs-allow-secret: a buffer, filled from the kit at run time
    unsigned char chunk[1025];
    if (key && hole && live_kit_key(key, KIT_KEY_MAX + 1)) {
        esp_http_client_handle_t c = live_openai_post(OPENAI, key, 20000);
        const char *tail = hole + strlen(HOLE);
        if (c && esp_http_client_open(c, (hole - body) + (n + 2) / 3 * 4 + strlen(tail)) == ESP_OK) {
            bool ok = put(c, body, hole - body);
            for (int i = 0; ok && i < n; i += 768) {      // base64 as it goes: no second copy of the picture
                size_t o = 0;
                ok = !mbedtls_base64_encode(chunk, sizeof(chunk), &o, jpg + i, n - i < 768 ? n - i : 768) && put(c, (char *)chunk, o) && !busy();
            }
            const bool sent = ok && put(c, tail, strlen(tail));
            if (sent && esp_http_client_fetch_headers(c) >= 0) status = esp_http_client_get_status_code(c);
            while (status == 200 && in < BUF - 1 && (k = esp_http_client_read(c, s_buf + in, BUF - 1 - in)) > 0) in += k;
            s_buf[in] = 0;
            month_asked(sent, status, s_buf, in, (int)strlen(body) / 4 + MO_IN_PICTURE, 200);
        }
        if (c) esp_http_client_cleanup(c);
    }
    if (key) memset(key, 0, KIT_KEY_MAX + 1);
    heap_caps_free(key);
    cJSON_free(body);
    if (status == 200) {
        cJSON *r = cJSON_Parse(s_buf), *o, *p;
        cJSON_ArrayForEach(o, cJSON_GetObjectItem(r, "output"))
            cJSON_ArrayForEach(p, cJSON_GetObjectItem(o, "content")) {
                const char *w = cJSON_GetStringValue(cJSON_GetObjectItem(p, "text"));
                if (w && !said->ok) nest_said_read(said, w);
            }
        cJSON_Delete(r);
        sp_device_text(said->line);
        if (!said->line[0]) said->ok = false;
    }
    use_log("nest: OpenAI looked: %d, %s, %d ms", status, said->ok ? said->kind : "no words", (int)(now_ms() - t0));   // never what it said
}

// ---------------------------------------------------------------- one alert
typedef struct { nest_event_t e; char id[12]; int cam; int64_t in; } alert_t;

static bool seen(const char *id)
{
    for (int i = 0; i < 16; i++) if (!strcmp(s_seen[i], id)) return true;
    strlcpy(s_seen[s_seen_at++ % 16], id, sizeof(s_seen[0]));
    return false;
}

static bool held_back(const alert_t *a)   // nothing is said until its picture was looked at
{
    return s_kit.deliveries_only || (nest_people_only(&s_kit, a->e.device) && !a->e.chime);
}

static bool muted(const nest_event_t *e)   // on Puffs or on the Mac, whichever was last (cam_own.h). Asked again at the end, as the Mac does
{
    uint8_t sum[20];
    char key[12];
    mbedtls_sha1((const unsigned char *)e->device, strlen(e->device), sum);
    nest_id(sum, key);
    return cam_own_quiet(key);
}

static void finish(const alert_t *a)   // the words are up already: its picture, then OpenAI's line
{
    const char *where = nest_where(&s_kit, a->e.device);
    uint8_t *jpg = NULL;
    int n = 0;
    nest_said_t said = { 0 };
    const bool people = nest_people_only(&s_kit, a->e.device) && !a->e.chime, held = held_back(a);
    bool pic = nest_may_live(&s_limits, a->cam, now_ms()) && picture(a->id, a->e.device, &jpg, &n);
    int pic_ms = now_ms() - a->in;
    if (pic && !held) watch_cam_local_more(a->id, NULL, true);
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    if (jpg && !give_up() && !muted(&a->e) && nest_may_look(&s_limits, a->cam, now_ms(), lt.tm_yday, a->e.chime || people)) look(where, a->e.chime, jpg, n, &said);
    heap_caps_free(jpg);
    char plain[48];
    nest_plain(plain, sizeof(plain), where, a->e.chime);
    nest_verdict_t v = nest_decide(&said, a->e.person, a->e.chime, s_kit.deliveries_only, people);
    const bool off = muted(&a->e);
    if (off) v = NEST_TAKE_BACK;
    if (v == NEST_TAKE_BACK) {
        watch_cam_local_drop(a->id);
        // only "deliveries only" held it back: no alert, but it did happen (the Mac lists it too)
        nest_verdict_t all = s_kit.deliveries_only && !off ? nest_decide(&said, a->e.person, a->e.chime, false, people) : NEST_TAKE_BACK;
        if (all != NEST_TAKE_BACK) cam_own_seen(a->id, where, all == NEST_SHOW ? said.line : plain, a->e.at ? a->e.at : t, true);
    } else {
        if (held) watch_cam_local(a->id, where, v == NEST_SHOW ? said.line : plain, a->e.at, true);
        if (v == NEST_SHOW || held || !pic) watch_cam_local_more(a->id, v == NEST_SHOW ? said.line : NULL, pic);
    }
    use_log("nest: alert done: event %d s old when heard, picture at %d ms, all at %d ms, %s", (int)(a->e.at ? a->in / 1000 + (t - now_ms() / 1000) - a->e.at : 0),
            pic_ms, (int)(now_ms() - a->in), v == NEST_TAKE_BACK ? "taken back" : v == NEST_SHOW ? "OpenAI's words" : "Google's words");
}

static void take_events(esp_http_client_handle_t c)   // s_buf: a pull's answer
{
    static EXT_RAM_BSS_ATTR alert_t got[EVENTS];
    int n = 0, msgs = 0;
    cJSON *j = cJSON_Parse(s_buf), *m, *acks = cJSON_CreateObject(), *ids = cJSON_AddArrayToObject(acks, "ackIds");
    cJSON_ArrayForEach(m, cJSON_GetObjectItem(j, "receivedMessages")) {
        msgs++;
        const char *ack = cJSON_GetStringValue(cJSON_GetObjectItem(m, "ackId"));
        const char *b64 = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(m, "message"), "data"));
        if (ack) cJSON_AddItemToArray(ids, cJSON_CreateString(ack));
        size_t len = b64 ? strlen(b64) : 0, o = 0;
        unsigned char *txt = len ? ps(len + 1) : NULL;
        alert_t *a = &got[n];
        if (txt && n < EVENTS && !mbedtls_base64_decode(txt, len, &o, (const unsigned char *)b64, len)) {
            txt[o] = 0;
            if (nest_event_read(&a->e, (char *)txt) && ((a->e.person && s_kit.person) || (a->e.chime && s_kit.chime)) &&
                nest_fresh(&a->e, time(NULL))) {
                uint8_t sum[20];
                mbedtls_sha1((const unsigned char *)a->e.session, strlen(a->e.session), sum);
                nest_id(sum, a->id);
                a->in = now_ms();
                a->cam = -1;
                for (int i = 0; i < s_kit.cams; i++) if (!strcmp(s_kit.cam[i].device, a->e.device)) a->cam = i;
                if (!seen(a->id) && !watch_cam_known(a->id) && !muted(&a->e)) n++;
            }
        }
        heap_caps_free(txt);
    }
    cJSON_Delete(j);
    char *body = msgs ? cJSON_PrintUnformatted(acks) : NULL, url[280];
    cJSON_Delete(acks);
    // the words at once, for all of them (Google's own, as the Mac: words first)
    for (int i = 0; i < n; i++) {
        if (held_back(&got[i])) continue;
        char plain[48];
        const char *where = nest_where(&s_kit, got[i].e.device);
        nest_plain(plain, sizeof(plain), where, got[i].e.chime);
        watch_cam_local(got[i].id, where, plain, got[i].e.at, true);
    }
    snprintf(url, sizeof(url), PUBSUB "%s:acknowledge", s_kit.sub);
    if (body) post(c, url, "application/json", true, body, 5000, until_stopped);
    cJSON_free(body);
    if (n) esp_http_client_close(c);          // the picture wants the memory this line holds
    for (int i = 0; i < n; i++) finish(&got[i]);
}

// ---------------------------------------------------------------- the task
static void task(void *arg)
{
    esp_http_client_handle_t c = NULL;
    char url[280];
    int fails = 0;
    int64_t again = 0, since = 0;
    unsigned pulls = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(since ? 20 : 2000));
        int64_t t = now_ms();
        if (!may_listen()) {
            if (c) { esp_http_client_cleanup(c); c = NULL; }
            buf_drop();
            if (since) { use_log("nest: listened for %d s, %u pulls", (int)((t - since) / 1000), pulls); since = 0; }
            atomic_store(&s_heard, 0);
            if (sync_connected() && !sync_away() && mac_online() && !busy() && t >= s_kit_next && t - s_kit_tried >= KIT_RETRY) {
                s_kit_tried = t;
                if (buf_take()) kit_fetch();   // none: tried again in KIT_RETRY
                buf_drop();
            }
            continue;
        }
        if (t < again) { vTaskDelay(pdMS_TO_TICKS(500)); continue; }
        if (!since) { since = t; pulls = 0; use_log("nest: the Mac isn't answering, listening to Google"); }
        if (!buf_take()) { again = t + 30000; continue; }   // no room for Google's answers: in 30 s
        if (!token()) { again = now_ms() + nest_backoff_ms(++fails); continue; }
        snprintf(url, sizeof(url), PUBSUB "%s:pull", s_kit.sub);
        if (!c) c = https(url);
        if (!c) { again = t + 30000; continue; }
        if (!fails) atomic_store(&s_heard, now_ms());
        int status = post(c, url, "application/json", true, "{\"maxMessages\":5}", PULL_MS, may_listen);
        pulls++;
        if (status == 200) {
            fails = 0;
            atomic_store(&s_heard, now_ms());
            if (strstr(s_buf, "receivedMessages")) take_events(c);
        } else if (status >= 0) {
            bool held = !status && now_ms() - t >= PULL_MS;   // an empty minute isn't a failure
            if (held) { fails = 0; atomic_store(&s_heard, now_ms()); }
            else {
                if (status == 401) s_token[0] = 0;
                again = now_ms() + nest_backoff_ms(++fails);
                if (fails < 4 || !(fails % 12)) use_log("nest: pull failed: %d, time %d", status, fails);
            }
        }
    }
}

void nest_start(void)
{
    if (!s_mu) return;
    if (xTaskCreatePinnedToCoreWithCaps(task, "nest", 12 * 1024, NULL, 2, &s_task, 0, MALLOC_CAP_SPIRAM) != pdPASS)
        ESP_LOGW(TAG, "no task: no camera alerts without the Mac this boot");
}

bool nest_light(int64_t unheard)
{
    return nest_light_ok(atomic_load(&s_have) && !atomic_load(&s_signin_bad), now_ms(), atomic_load(&s_heard), &s_try, unheard);
}

bool nest_hearing(void)
{
    const int64_t h = atomic_load(&s_heard);
    return h && now_ms() - h < NEST_HEARD_MS;
}

void nest_make_room(void)
{
    for (int i = 0; i < 75 && atomic_load(&s_big); i++) vTaskDelay(pdMS_TO_TICKS(20));   // it looks at busy() every 20 ms
}
#endif
