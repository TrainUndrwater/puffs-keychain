// ready_place.c: see ready_place.h
#include "ready_place.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "app.h"
#include "cJSON.h"
#include "chores.h"
#include "draw.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "live.h"
#include "live_kit.h"
#include "live_kit_logic.h"
#include "mac_status.h"
#include "mapbox.h"
#include "maps_logic.h"
#include "month_count.h"
#include "mycal.h"
#include "nav.h"
#include "place_logic.h"
#include "ready_logic.h"
#include "storage.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"

#define FILE_PATH  STORAGE_ROOT "/puffs/myplace"
#define LOOK_MS    5000
#define RAM_FREE   (40 * 1024)                                    // as mycal.c: a handshake never comes near the 20 KB floor
#define RAM_BLOCK  (16 * 1024)
#define PSRAM_FREE (300 * 1024)
#define REPLY_MAX  (128 * 1024)
#define MAC_MAX    4096
#define CONNECT_MS 3000
#define SEARCH_MS  60000                                          // it reads the web first: 10 to 30 s
typedef struct { uint32_t magic, sum; rd_kept_t k; } kept_t;
#define MAGIC (0x43414C50u ^ (uint32_t)sizeof(kept_t))
static SemaphoreHandle_t s_mu;
static EXT_RAM_BSS_ATTR kept_t s_kept;                            // s_mu
static EXT_RAM_BSS_ATTR nt_out_t s_out;                           // the job's, set before its task starts
static EXT_RAM_BSS_ATTR nt_days_t s_days;                         // the main task's: looked through there
static rd_act_t s_act;
static atomic_bool s_on;
static int64_t s_tried, s_mac_at;                                 // epoch s; ms after the start. the main task's

static void *ps(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM); }
static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static void wipe(void *p, size_t n) { if (p) { memset(p, 0, n); heap_caps_free(p); } }
static bool talking(void) { return live_busy() || talk_busy(); }
static uint32_t sum(const kept_t *k)
{
    uint32_t h = 2166136261u;
    for (const uint8_t *p = (const uint8_t *)&k->k; p < (const uint8_t *)(k + 1); p++) h = (h ^ *p) * 16777619u;
    return h;
}
void ready_init(void)
{
    s_mu = xSemaphoreCreateMutex();
    static const char *const F[] = { FILE_PATH, FILE_PATH ".part" };   // the second: the power went between its two names, and the day's count is in it
    for (int i = 0; s_mu && i < 2; i++) {
        FILE *f = fopen(F[i], "rb");
        if (!f) continue;
        const bool ok = fread(&s_kept, 1, sizeof(s_kept), f) == sizeof(s_kept) && s_kept.magic == MAGIC && s_kept.sum == sum(&s_kept);
        fclose(f);
        if (ok) return;
        memset(&s_kept, 0, sizeof(s_kept));
    }
}
static bool save(void)                                            // false: not on the card, so nothing may be paid for: it couldn't be counted
{
    kept_t *k = ps(sizeof(*k));
    FILE *f = k && storage_ready() ? fopen(FILE_PATH ".part", "wb") : NULL;
    bool ok = false;
    if (f) {
        lock();
        s_kept.magic = MAGIC;
        s_kept.sum = sum(&s_kept);
        *k = s_kept;
        unlock();
        ok = fwrite(k, 1, sizeof(*k), f) == sizeof(*k);
        if (fclose(f) != 0) ok = false;
        if (ok) { unlink(FILE_PATH); ok = rename(FILE_PATH ".part", FILE_PATH) == 0; }
    }
    wipe(k, sizeof(*k));
    return ok;
}
static int ask_mac(char *b)                                       // sealed, at home, as the kits
{
    char url[160];
    snprintf(url, sizeof(url), "%s/place/ready", sync_bridge_url());
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = CONNECT_MS, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    sync_seal_t *seal = NULL;
    int status = 0, n = 0, k;
    if (!c) return 0;
    sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
    if (seal && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
        status = esp_http_client_get_status_code(c);
        while (status == 200 && n < MAC_MAX && (k = sync_http_read(c, seal, b + n, MAC_MAX - n)) > 0) n += k;
        if (status == 200 && !sync_http_complete(seal)) status = 0;   // forged or cut short: as if nothing came
    }
    b[n] = 0;
    esp_http_client_cleanup(c);
    sync_http_done(&seal);
    return status;
}
static int search(const char *key, const char *body, char *out, bool *paid)   // paid: it was asked, so it may cost. given up the moment a talk begins. The status; 0: no whole answer
{
    esp_http_client_handle_t c = live_openai_step("https://api.openai.com/v1/responses", key, 100);
    const int64_t t0 = esp_timer_get_time() / 1000, end = t0 + SEARCH_MS;
    int n = (int)strlen(body), sent = 0, k, in = 0, status = 0;
    if (!c) return 0;
    esp_err_t e = ESP_ERR_HTTP_EAGAIN;                            // step by step: a talk that begins has its memory back at once (31 Dec: up to 10 s)
    while (!talking() && esp_timer_get_time() / 1000 - t0 < CONNECT_MS && (e = esp_http_client_open(c, n)) == ESP_ERR_HTTP_EAGAIN) vTaskDelay(pdMS_TO_TICKS(20));
    if (e == ESP_OK && !talking()) {
        *paid = true;
        while (sent < n && (k = esp_http_client_write(c, body + sent, n - sent)) > 0) sent += k;
        esp_http_client_set_timeout_ms(c, 500);                    // looked round twice a second
        int64_t got = sent == n ? -ESP_ERR_HTTP_EAGAIN : -1;
        while (got == -ESP_ERR_HTTP_EAGAIN && !talking() && esp_timer_get_time() / 1000 < end) got = esp_http_client_fetch_headers(c);
        if (got >= 0) {
            while (in < REPLY_MAX && !talking() && esp_timer_get_time() / 1000 < end) {
                k = esp_http_client_read(c, out + in, REPLY_MAX - in);
                if (k == -ESP_ERR_HTTP_EAGAIN) continue;
                if (k <= 0) break;
                in += k;
            }
            if (esp_http_client_is_complete_data_received(c)) status = esp_http_client_get_status_code(c);
        }
    }
    out[in] = 0;
    esp_http_client_cleanup(c);
    return status;
}
static void look(void)
{
    const int64_t t0 = esp_timer_get_time(), now = time(NULL);
    const size_t cap = s_act == RD_SEARCH ? REPLY_MAX : MAC_MAX;
    char *b = ps(cap + 1);
    rd_kept_t *k = ps(sizeof(*k));
    int status = 0, usd = 0;
    bool asked = false;
    if (b && k) {
        lock(); *k = s_kept.k; unlock();
        if (s_act == RD_ASK_MAC) {
            status = ask_mac(b);
            if (status == 200) rd_mac(b, &s_out, now, k);
        } else {
            char *key = ps(KIT_KEY_MAX + 1), *sess = ps(KIT_SESSION_MAX + 1), *body = NULL, in[RD_INPUT_MAX];
            wx_place_t home = { 0 };
            int most;
            live_kit_place(&home);
            if (key && sess && live_kit_take(key, KIT_KEY_MAX + 1, sess, KIT_SESSION_MAX + 1, &most) && rd_input(in, sizeof(in), &s_out, home.city, now)) {
                cJSON *s = cJSON_Parse(sess);                      // the same model as a talk's lookups
                const char *model = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(s, "delegation"), "responses"), "model"));
                body = model ? rd_request(model, in, k->tries > 0) : NULL;
                cJSON_Delete(s);
            }
            wipe(sess, KIT_SESSION_MAX + 1);
            if (body) {
                rd_count(k, now);
                lock(); s_kept.k = *k; unlock();
                asked = save();
            }
            bool paid = false;
            if (asked && (status = search(key, body, b, &paid)) == 200) {
                k->have = rd_read(b, &s_out, now, &k->p, &usd);
                k->none = !k->have;
            }
            if (paid && status <= 0) usd = RD_USD_MOST;
            rd_paid(k, now, usd);
            month_spend(usd);
            wipe(key, KIT_KEY_MAX + 1);
            cJSON_free(body);
        }
        lock(); s_kept.k = *k; unlock();
        if (k->have || k->none || usd) save();
        use_log("place ahead: %s, %s, status %d, %d tries, %d today, $0.%03d, %d ms, internal RAM %u KB, PSRAM %u KB, $%d.%02d this month", s_act == RD_ASK_MAC ? "from the Mac" : "looked up here",
                k->have ? "ready" : k->none ? "none fits" : "not yet", status, (int)k->tries, (int)k->day_n, usd / 1000, (int)((esp_timer_get_time() - t0) / 1000),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (int)(k->month_usd / 1000000), (int)(k->month_usd / 10000 % 100));   // never what or where. the bridge counts the $ (lookup_usd)
    }
    wipe(b, cap + 1);
    wipe(k, sizeof(*k));
}
static void task(void *arg)
{
    (void)arg;
    look();
    atomic_store(&s_on, false);
    chore_end();
    vTaskDeleteWithCaps(NULL);
}
static bool quiet(void)                                           // on power or with the screen off, nothing going on, and room for a handshake
{
    return sync_connected() && (app_screen_dark() || !app_on_battery()) && !talking() && !draw_busy() && !nav_sheet_busy() && !mapbox_on() && !mycal_on()
        && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= RAM_FREE && heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= RAM_BLOCK
        && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= PSRAM_FREE && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= REPLY_MAX + 32 * 1024;
}
static void with_map(const rd_kept_t *k, const nt_out_t *o, int64_t now)   // its map and the drive: asked for once, by mapbox.c
{
    static EXT_RAM_BSS_ATTR char card[PLACE_CARD_JSON_MAX], ask[212];
    static EXT_RAM_BSS_ATTR place_t p;
    char id[12];
    if (!rd_card(k, card, sizeof(card)) || !place_parse(card, &p) || !maps_place(p.name, p.addr, ask, sizeof(ask))) return;   // (as place_card.c finds it)
    maps_id(id, 0, ask);
    if (k->drive && mapbox_has(id)) return;                       // both there
    const int min = mapbox_ahead(id, ask, rd_at(o, now));
    if (min <= 0 || k->drive) return;
    lock();
    if (s_kept.k.id == k->id) s_kept.k.drive = min;
    unlock();
    save();
}
void ready_tick(void)
{
    static int64_t next;
    static EXT_RAM_BSS_ATTR rd_kept_t k;
    const int64_t ms = esp_timer_get_time() / 1000, now = time(NULL);
    if (!s_mu || ms < next) return;
    next = ms + LOOK_MS;
    if (mac_online()) s_mac_at = ms;
    if (now < 1735689600 || atomic_load(&s_on) || app_idle_ms() < CHORE_STILL_MS || !storage_ready() || talking()) return;
    lock();
    const bool over = rd_forget(&s_kept.k, now);
    unlock();
    if (over) { save(); mapbox_ahead("", "", 0); }                // the day after: off the card, and out of what Mapbox may be asked
    if (!quiet() || !mycal_days(&s_days)) return;
    if (!nt_out(&s_days, now, &s_out)) return;
    lock();
    s_act = rd_next(&s_kept.k, &s_out, now, mac_online(), !sync_away(), (ms - s_mac_at) / 1000, s_tried);
    k = s_kept.k;
    unlock();
    if (k.have && rd_good(&k, &s_out, now)) with_map(&k, &s_out, now);
    if (s_act == RD_NOTHING || (s_act == RD_SEARCH && !live_kit_have()) || !chore_begin()) return;
    atomic_store(&s_on, true);
    s_tried = now;
    if (xTaskCreateWithCaps(task, "myplace", 8192, NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) { atomic_store(&s_on, false); chore_end(); }
}
size_t ready_tell(const nt_days_t *d, int64_t now, char *out, size_t n)
{
    nt_out_t o;
    if (!s_mu || !nt_out(d, now, &o)) return 0;
    rd_kept_t *k = ps(sizeof(*k));
    char *card = ps(PLACE_CARD_JSON_MAX);
    size_t w = 0;
    if (k && card) {
        lock(); *k = s_kept.k; unlock();
        if (rd_good(k, &o, now) && (w = rd_tell(k, o.tomorrow, out, n)) && rd_card(k, card, PLACE_CARD_JSON_MAX)) live_place_after(card, true);
    }
    wipe(k, sizeof(*k));
    wipe(card, PLACE_CARD_JSON_MAX);
    return w;
}
#endif
