#include "mapbox.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "chores.h"
#include "app.h"
#include "esp_attr.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "live.h"
#include "live_kit_logic.h"
#include "mac_status.h"
#include "mailcal.h"
#include "map_demo.h"
#include "maps_logic.h"
#include "mycal.h"
#include "nav.h"
#include "now.h"
#include "nvs.h"
#include "place_logic.h"
#include "storage.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"

#define NS         "mapkit"                              // NVS: "kit", the JSON as the Mac sent it
#define DIR        STORAGE_ROOT "/puffs/"
#define COUNT_PATH DIR "mapcount"
#define KNOWN_PATH DIR "maptoday"                       // maps_today_t
#define MAP_PATH   DIR "map%d"                           // a kept picture (MAPS_KEEP of them): its id's 11 letters, its age, then the PNG
#define MAP_PART   DIR "map.part"
#define ID_N       PLACE_ID_MAX
#define NET_MS     8000
#define PNG_MAX    (320 * 1024)                          // MAPS_PIC squared; a city's streets are ~200 KB
#define TEXT_MAX   (32 * 1024)
#define IDLE_MS    5000
#define RAM_FREE   (40 * 1024)                           // as mycal.c: a handshake never comes near the 20 KB floor
#define RAM_BLOCK  (16 * 1024)
#define LOOK_MS    5000
#define KIT_MS     (60 * 60 * 1000LL)
#define KIT_NONE_MS (10 * 60 * 1000LL)
#define AGAIN_S    (5 * 60)
#define PLACES     12                                    // as many place cards as Messages keeps: one that can't be placed isn't asked for twice
#define SEEN_MS    2000                                  // a place's card is on the glass (place_card.c says so ten times a second)

static SemaphoreHandle_t s_mu;
static EXT_RAM_BSS_ATTR maps_kit_t s_kit;                // s_mu
static EXT_RAM_BSS_ATTR char s_raw[MAPS_KIT_MAX + 1];    // s_mu: for flash
static atomic_bool s_have, s_save, s_erase, s_on;
static int64_t s_kit_at;                                 // the main task's
static bool s_kit_due;                                   // set before the task starts
// what a map is for (s_mu): [0] the one event Now shows, then the places of the last talks
typedef struct {
    int64_t start, end, drove, next, seen;               // next: nothing asked before this; seen: its card, last on the glass (a place's)
    char ask[sizeof(((mcl_event_t *)0)->ask)], id[12];
    maps_at_t at;
    bool no;                                             // it can't be placed, or not surely
    bool go;                                             // a place of a talk Puffs ran itself: the drive from now, asked for once
    int drive, tries;
} job_t;
#define AHEAD      (PLACES + 1)                          // the one place that is ready before anyone asks
static EXT_RAM_BSS_ATTR job_t s_job[2 + PLACES];
static EXT_RAM_BSS_ATTR unsigned s_places;
static EXT_RAM_BSS_ATTR maps_kept_t s_kept[MAPS_KEEP];   // s_mu: the pictures on the card
// the task's
static EXT_RAM_BSS_ATTR maps_at_t s_home;
static EXT_RAM_BSS_ATTR char s_home_for[MAPS_HOME_MAX];
static maps_count_t s_count;
static EXT_RAM_BSS_ATTR maps_today_t s_today;            // s_mu
static int32_t s_early_day;                              // the part of the day's requests for what nobody looks at yet is used up
static int s_most;                                       // this look's limit
static int32_t s_stop_day;                               // refused or its limit: no more that day

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void *ps(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM); }
static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static void wipe(void *p, size_t n) { if (p) { memset(p, 0, n); heap_caps_free(p); } }
static bool here(const char *id) { return maps_kept_at(s_kept, id) >= 0; }   // s_mu held
static bool talking(void) { return live_busy() || talk_busy(); }
static int32_t today(void)
{
    const time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    return (tm.tm_year + 1900) * 1000 + tm.tm_yday;
}

void mapbox_init(void)
{
    s_mu = xSemaphoreCreateMutex();
    nvs_handle_t h;
    if (!s_mu || nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof(s_raw);
    if (nvs_get_str(h, "kit", s_raw, &n) == ESP_OK) atomic_store(&s_have, maps_kit_read(&s_kit, s_raw));
    memset(s_raw, 0, sizeof(s_raw));
    nvs_close(h);
}
static void flash_tick(void)                             // (the task's stack is PSRAM: it never writes flash itself)
{
    static int64_t again_at;
    if (!(atomic_load(&s_save) || atomic_load(&s_erase)) || now_ms() < again_at) return;
    if (!atomic_load(&s_erase) && !nav_still()) return;   // a write to flash stops both cores: never while something moves (31 Dec)
    if (xSemaphoreTake(s_mu, 0) != pdTRUE) return;
    nvs_handle_t h;
    esp_err_t e = nvs_open(NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        const bool save = atomic_load(&s_save);
        if (save) e = nvs_set_str(h, "kit", s_raw);
        else nvs_erase_key(h, "kit");
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
        if (e == ESP_OK) { atomic_store(&s_save, false); atomic_store(&s_erase, false); memset(s_raw, 0, sizeof(s_raw)); }
        use_log("map kit: %s", e != ESP_OK ? esp_err_to_name(e) : save ? "in flash" : "erased from flash");
    }
    unlock();
    again_at = e == ESP_OK ? 0 : now_ms() + 600000;
}

// ---------------------------------------------------------------- the task
static void kit_ask(void)                                // at home, from the Mac, sealed (as mailcal.c). 410: told to forget, so Puffs does too
{
    char url[192], have[sizeof(s_kit.v)];
    lock(); strlcpy(have, s_kit.v, sizeof(have)); unlock();
    snprintf(url, sizeof(url), "%s/map/kit?have=%s", sync_bridge_url(), have);
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = 5000, .buffer_size = 2048 };
    sync_http_tls(&cfg);
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    char *b = ps(MAPS_KIT_MAX + 1);
    maps_kit_t *got = ps(sizeof(*got));
    sync_seal_t *seal = NULL;
    if (c && b && got) {
        int status = 0, n = 0, k;
        sync_http_auth(c, HTTP_METHOD_GET, url, false, &seal);
        bool reached = seal && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0;
        if (reached) status = esp_http_client_get_status_code(c);
        if (reached && (status == 200 || status == 410)) {
            while (n < MAPS_KIT_MAX && (k = sync_http_read(c, seal, b + n, MAPS_KIT_MAX - n)) > 0) n += k;
            reached = sync_http_complete(seal);
        }
        const bool good = reached && status == 200 && maps_kit_read(got, b);
        const kit_act_t a = kit_reply(status, reached, good);
        lock();
        if (a == KIT_STORE) {
            s_kit = *got;
            strlcpy(s_raw, b, sizeof(s_raw));
            atomic_store(&s_have, true);
            atomic_store(&s_erase, false);
            atomic_store(&s_save, true);
            s_stop_day = 0;                              // another token: tried at once
            for (int i = 0; i <= AHEAD; i++) { s_job[i].tries = 0; s_job[i].next = 0; }
        } else if (a == KIT_ERASE) {
            memset(&s_kit, 0, sizeof(s_kit));
            memset(s_raw, 0, sizeof(s_raw));
            atomic_store(&s_save, false);
            if (atomic_exchange(&s_have, false)) atomic_store(&s_erase, true);
        }
        unlock();
        if (a == KIT_STORE || (reached && status == 200 && !good)) use_log("map kit: %s", a == KIT_STORE ? "from the Mac, kept" : "not one Puffs can use");
    }
    wipe(b, MAPS_KIT_MAX + 1);
    wipe(got, sizeof(*got));
    if (c) esp_http_client_cleanup(c);
    sync_http_done(&seal);
}
static void job_known(job_t *j)                          // s_mu held
{
    const maps_known_t *k = maps_known(&s_today, today(), j->id);
    if (k) { j->at = k->at; j->no = k->no; j->drove = k->drove; j->drive = k->drive; }
}
static void job_new(job_t *j, const char *id, const char *ask, int64_t start, int64_t end)   // s_mu held. With what is known of it today
{
    *j = (job_t){ .start = start, .end = end };
    strlcpy(j->ask, ask, sizeof(j->ask));
    strlcpy(j->id, id, sizeof(j->id));
    job_known(j);
}
static void know(const maps_known_t *k)                  // ...and kept over a restart
{
    lock();
    maps_know(&s_today, today(), k);
    maps_today_t *t = ps(sizeof(*t));
    if (t) *t = s_today;
    unlock();
    FILE *f = t && storage_ready() ? fopen(KNOWN_PATH, "wb") : NULL;
    if (f) {
        const bool ok = fwrite(t, sizeof(*t), 1, f) == 1;
        if (fclose(f) != 0 || !ok) unlink(KNOWN_PATH);
    }
    wipe(t, sizeof(*t));
}
static bool may_ask(void)                                // one more today? The count is kept on the card: a restart doesn't begin again
{
    if (talking() || s_stop_day == today()) return false;
    if (!s_count.day) {
        FILE *f = fopen(COUNT_PATH, "rb");
        if (f && fread(&s_count, sizeof(s_count), 1, f) != 1) s_count = (maps_count_t){ 0 };
        if (f) fclose(f);
    }
    if (!maps_count(&s_count, today(), s_most)) {
        *(s_most < MAPS_DAY_MOST ? &s_early_day : &s_stop_day) = today();
        use_log("map: %d asked today, no more%s", (int)s_count.n, s_most < MAPS_DAY_MOST ? " but for a card on the glass" : "");
        return false;
    }
    FILE *f = storage_ready() ? fopen(COUNT_PATH, "wb") : NULL;
    if (f) { fwrite(&s_count, sizeof(s_count), 1, f); fclose(f); }
    return true;
}
static maps_say_t get(const char *url, char *out, size_t cap, size_t *n)   // whole, into PSRAM; ended by a 0
{
    *n = 0;
    if (!may_ask()) return MAPS_STOP;
    esp_http_client_config_t cfg = { .url = url, .timeout_ms = NET_MS, .buffer_size = 2048, .buffer_size_tx = 2048,
                                     .crt_bundle_attach = esp_crt_bundle_attach, .disable_auto_redirect = true, .user_agent = "puffs" };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    int status = 0, k;
    bool whole = false;
    if (c && esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0) {
        status = esp_http_client_get_status_code(c);
        while (*n < cap - 1 && !talking() && (k = esp_http_client_read(c, out + *n, (int)(cap - 1 - *n))) > 0) *n += (size_t)k;
        whole = esp_http_client_is_complete_data_received(c);
    }
    out[*n] = 0;
    if (c) esp_http_client_cleanup(c);
    const maps_say_t s = maps_say(status);
    if (s == MAPS_STOP) { s_stop_day = today(); use_log("map: Mapbox said %d, no more today", status); }
    return s == MAPS_OK && !whole ? MAPS_WAIT : s;
}
static bool save(const char *id, const char *png, size_t n)
{
    if (n < 100 || memcmp(png, "\x89PNG", 4)) return false;
    FILE *f = storage_ready() ? fopen(MAP_PART, "wb") : NULL;
    if (!f) return false;
    lock();
    const int to = maps_kept_for(s_kept, id, s_job[0].id);   // the event's stays while the talks' places come and go
    const uint32_t age = maps_kept_age(s_kept);
    unlock();
    bool ok = fwrite(id, 1, ID_N, f) == ID_N && fwrite(&age, sizeof(age), 1, f) == 1 && fwrite(png, 1, n, f) == n;
    if (fclose(f) != 0) ok = false;
    if (ok) {
        char path[sizeof(MAP_PATH) + 12];
        snprintf(path, sizeof(path), MAP_PATH, to);
        lock(); s_kept[to] = (maps_kept_t){ 0 }; unlock();
        unlink(path);
        ok = rename(MAP_PART, path) == 0;
        lock();
        if (ok) { strlcpy(s_kept[to].id, id, sizeof(s_kept[to].id)); s_kept[to].age = age; }
        unlock();
    }
    if (!ok) unlink(MAP_PART);
    return ok;
}
static void kept_load(void)                              // once: which ones lie there from before a restart
{
    static bool done;
    if (done || !storage_ready()) return;
    done = true;
    for (int i = 0; i < MAPS_KEEP; i++) {
        maps_kept_t k = { 0 };
        char path[sizeof(MAP_PATH) + 12];
        snprintf(path, sizeof(path), MAP_PATH, i);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        const bool ok = fread(k.id, 1, ID_N, f) == ID_N && fread(&k.age, sizeof(k.age), 1, f) == 1 && place_id_ok(k.id);
        fclose(f);
        if (ok) { lock(); s_kept[i] = k; unlock(); }
    }
    maps_today_t *t = ps(sizeof(*t));
    FILE *f = t ? fopen(KNOWN_PATH, "rb") : NULL;
    if (f && fread(t, sizeof(*t), 1, f) == 1) {
        lock();
        s_today = *t;
        for (int i = 0; i <= AHEAD; i++) job_known(&s_job[i]);   // (a card was on the glass before the SD card was)
        unlock();
    }
    if (f) fclose(f);
    wipe(t, sizeof(*t));
    unlink(DIR "mapnow");                                // the one picture of before 31 Dec
}
static bool room(void) { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= RAM_FREE && heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= RAM_BLOCK; }
static bool drive_due(const job_t *j, int64_t now)       // a ready place's: once is enough
{
    if (j->go) return !j->drove;
    return maps_drive_due(now, j->start, j->drove) && (j != &s_job[AHEAD] || !j->drove);
}
static void look(job_t *j)
{
    const int64_t t0 = now_ms(), now = time(NULL);
    maps_kit_t *k = ps(sizeof(*k));
    char *url = ps(MAPS_URL_MAX), *text = ps(TEXT_MAX), ask[sizeof(j->ask)], id[sizeof(j->id)];
    if (k && url && text) {
        size_t n = 0;
        maps_say_t s = MAPS_OK;
        lock();
        *k = s_kit;
        strlcpy(ask, j->ask, sizeof(ask));
        strlcpy(id, j->id, sizeof(id));
        maps_at_t at = j->at;
        const int64_t start = j->start;
        const bool go = j->go, map = here(id), drive = k->home[0] && drive_due(j, now);
        // all of them: a card on the glass, and Now's own event until it has its map
        s_most = (j > s_job && j < &s_job[AHEAD]) || (j == s_job && !map) ? MAPS_DAY_MOST : MAPS_DAY_EARLY;
        unlock();
        bool no = false, drew = map;
        maps_known_t k2 = { 0 };
        int min = 0, bytes = 0;
        if (strcmp(s_home_for, k->home)) { s_home = (maps_at_t){ 0 }; strlcpy(s_home_for, k->home, sizeof(s_home_for)); }
        if ((!at.ok || drive) && !s_home.ok && k->home[0] && maps_url_find(url, MAPS_URL_MAX, k->home, NULL, k->token) && (s = get(url, text, TEXT_MAX, &n)) == MAPS_OK) maps_find_read(text, &s_home);
        const bool by_name = maps_ask(ask) == MAPS_NAME;
        if (s == MAPS_OK && !at.ok && by_name) {                // one look by its name, near home; home not known: none
            if (!s_home.ok) no = true;
            else if (maps_url_name(url, MAPS_URL_MAX, ask, &s_home, k->token) && (s = get(url, text, TEXT_MAX, &n)) == MAPS_OK) no = !maps_name_read(text, ask, &s_home, &at);
        }
        if (s == MAPS_OK && !at.ok && !by_name && maps_url_find(url, MAPS_URL_MAX, ask, &s_home, k->token) && (s = get(url, text, TEXT_MAX, &n)) == MAPS_OK) {
            const bool sure = maps_find_read(text, &at);
            no = sure ? !maps_has_city(ask) && !maps_near(&at, &s_home, MAPS_NEAR_KM) : !maps_find_fair(text, &at) || !maps_near(&at, &s_home, MAPS_NEAR_KM);
            if (no) {
                char why[160];
                const bool city = maps_has_city(ask), known = s_home.ok;
                maps_find_why(text, why, sizeof(why));
                use_log("map: found %s; a city given: %s, home known: %s", why, city ? "yes" : "no", known ? "yes" : "no");
            }
        }
        if (no) at.ok = false;
        if (s == MAPS_OK && at.ok && !map && maps_url_map(url, MAPS_URL_MAX, &at, k->token)) {
            char *png = heap_caps_malloc(PNG_MAX, MALLOC_CAP_SPIRAM);
            if (png && (s = get(url, png, PNG_MAX, &n)) == MAPS_OK) { drew = save(id, png, n); bytes = (int)n; }
            heap_caps_free(png);
        }
        bool drove = false, once = false;                // once: a talk's place has had its one request, answered or not
        if (s == MAPS_OK && at.ok && s_home.ok && drive) {
            const int32_t had = s_count.n;
            const bool fits = !go || room();             // (the picture's connection is closed by now)
            if (fits && maps_url_drive(url, MAPS_URL_MAX, &s_home, &at, start, k->token) && (s = get(url, text, TEXT_MAX, &n)) == MAPS_OK) {
                drove = true;
                min = maps_drive_read(text);
            }
            once = go && (!fits || s_count.n != had);
        }
        lock();
        if (j->start == start && !strcmp(j->id, id)) {   // (still the one)
            j->at = at;
            j->no = no;
            if (drove || once || (at.ok && !s_home.ok && s == MAPS_OK)) j->drove = now;
            if (drove) j->drive = min;
            if (at.ok || no) { k2 = (maps_known_t){ .no = no, .at = at, .drove = j->drove, .drive = j->drive }; strlcpy(k2.id, id, sizeof(k2.id)); }
            const bool all = drew && s == MAPS_OK;
            if (all || !talking()) {                         // (a talk cut it short: asked again after it, not counted)
                j->tries = all ? 0 : j->tries + 1;
                j->next = all ? 0 : now + AGAIN_S;
            }
        }
        unlock();
        if (k2.id[0]) know(&k2);
        use_log("map: %s, by %s, %s%s, %d ms, %d KB, %d asked today, internal RAM %u KB", j == s_job ? "the event" : j == &s_job[AHEAD] ? "ahead" : "a card", by_name ? "name" : "address", no ? "not surely one place" : map ? "had it" : drew ? "here" : "none",
                drove ? min ? ", drive time" : ", no way there" : once ? ", no drive time" : "", (int)(now_ms() - t0), bytes / 1024, (int)s_count.n,
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));   // never where
    }
    memset(ask, 0, sizeof(ask));
    wipe(k, sizeof(*k));
    wipe(url, MAPS_URL_MAX);
    wipe(text, TEXT_MAX);
}
static void task(void *arg)
{
    if (s_kit_due) kit_ask();
    else look(arg);
    atomic_store(&s_on, false);
    chore_end();
    vTaskDeleteWithCaps(NULL);
}
bool mapbox_on(void) { return atomic_load(&s_on); }

// ---------------------------------------------------------------- the main loop
static bool quiet(void)
{
    return sync_connected() && !talking() && !nav_sheet_busy() && !mycal_on() && app_idle_ms() >= IDLE_MS
        && room() && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= PNG_MAX + 64 * 1024;
}
static void take_event(int64_t now)                      // the one Now shows
{
    static EXT_RAM_BSS_ATTR now_event_t ev[NOW_EVENTS];
    static EXT_RAM_BSS_ATTR char ask[sizeof(s_job[0].ask)];
    const int n = mycal_long(ev, NOW_EVENTS), at = now_event(ev, n, now);
    ask[0] = 0;
    if (at >= 0) mycal_ask(&ev[at], ask, sizeof(ask));
    if (maps_ask(ask) == MAPS_NONE) ask[0] = 0;
    char id[sizeof(s_job[0].id)] = "";
    if (ask[0]) maps_id(id, ev[at].start, ask);
    lock();
    if (strcmp(id, s_job[0].id)) {
        if (id[0]) job_new(&s_job[0], id, ask, ev[at].start, ev[at].end);
        else s_job[0] = (job_t){ 0 };
    }
    unlock();
    memset(ask, 0, sizeof(ask));
}
static bool wanted(const job_t *j, int64_t now)          // s_mu held: is there something to ask for now?
{
    return j->id[0] && !j->no && j->tries < MAPS_TRIES && now >= j->next && j->end > now && s_stop_day != today()
        && (s_early_day != today() || (j < &s_job[AHEAD] && !here(j->id)) || (j > s_job && j < &s_job[AHEAD])) && (j == s_job || j == &s_job[AHEAD] || now_ms() - j->seen < SEEN_MS)
        && (j != &s_job[AHEAD] || app_screen_dark() || !app_on_battery()) && (!here(j->id) || (s_kit.home[0] && drive_due(j, now)));
}
void mapbox_tick(void)
{
    static int64_t next;
    if (!s_mu) return;
    flash_tick();
    kept_load();
    const int64_t ms = now_ms(), now = time(NULL);
    if (ms < next || atomic_load(&s_on) || now < 1735689600) return;
    const int64_t idle = app_idle_ms();
    next = ms + (idle < IDLE_MS ? 1000 : LOOK_MS);
    if (!quiet() || use_log_testing()) return;           // (a remote test's made-up cards never reach the real Mapbox)
    if (!chore_begin_after(IDLE_MS)) { next = ms + 1000; return; }   // (an event's map is on the glass, waited for: after 5 s, not 20)
    int which = 0;
    bool due = s_kit_due = idle >= CHORE_STILL_MS && ms >= s_kit_at && mac_online() && !sync_away();   // the sign-in is for later
    if (due) s_kit_at = ms + (atomic_load(&s_have) ? KIT_MS : KIT_NONE_MS);
    else if (atomic_load(&s_have) && storage_ready()) {
        take_event(now);
        lock();
        while (which <= AHEAD && !wanted(&s_job[which], now)) which++;
        unlock();
        due = which <= AHEAD;
    }
    if (!due) { chore_end(); return; }
    atomic_store(&s_on, true);
    if (xTaskCreateWithCaps(task, "mapbox", 8192, due && !s_kit_due ? &s_job[which] : NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) { atomic_store(&s_on, false); chore_end(); }
}

// ---------------------------------------------------------------- the card
static bool coming(const job_t *j)                       // s_mu held
{
    return j->id[0] && !here(j->id) && !j->no && atomic_load(&s_have) && j->tries < MAPS_TRIES && j->end > time(NULL) && s_stop_day != today();
}
bool mapbox_coming(const char *id)
{
    if (!s_mu || xSemaphoreTake(s_mu, pdMS_TO_TICKS(20)) != pdTRUE) return true;   // (a look is writing it: asked again soon)
    const bool c = !strcmp(id, s_job[0].id) && coming(&s_job[0]);
    unlock();
    return c;
}
static job_t *place_job(const char *id, const char *ask)   // s_mu held. ask: made when there's none
{
    for (int i = 1; i <= PLACES; i++) if (!strcmp(s_job[i].id, id)) return &s_job[i];
    if (!ask) return NULL;
    job_t *j = &s_job[1 + s_places++ % PLACES];
    job_new(j, id, ask, 0, INT64_MAX);
    return j;
}
bool mapbox_place(const char *id, const char *ask)
{
    if (!s_mu || xSemaphoreTake(s_mu, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    const bool h = here(id);
    if (!h && atomic_load(&s_have)) place_job(id, ask)->seen = now_ms();
    unlock();
    return h;
}
void mapbox_talk_place(const char *json)                 // (the call's task; nothing is asked for before the talk is over)
{
    struct { place_t p; char ask[PLACE_NAME_MAX + PLACE_ADDR_MAX], id[12]; } *t = atomic_load(&s_have) ? ps(sizeof(*t)) : NULL;
    if (t && place_parse(json, &t->p) && !t->p.drive[0] && !t->p.map[0] && maps_place(t->p.name, t->p.addr, t->ask, sizeof(t->ask))) {   // (as place_card.c finds it)
        maps_id(t->id, 0, t->ask);
        if (xSemaphoreTake(s_mu, pdMS_TO_TICKS(20)) == pdTRUE) {
            job_t *j = place_job(t->id, t->ask);
            j->go = true;
            if (!j->drive || time(NULL) - j->drove >= MAPS_DRIVE_S) j->drive = j->drove = 0;   // another card of it: what it was a while ago won't do
            unlock();
        }
    }
    wipe(t, sizeof(*t));
}
int mapbox_drive(const char *id)
{
    if (!s_mu || xSemaphoreTake(s_mu, pdMS_TO_TICKS(20)) != pdTRUE) return 0;
    job_t *j = place_job(id, NULL);
    int min = j && j->drive > 0 ? j->drive : -1;
    if (j && min < 0 && j->go && !j->drove && !j->no && j->tries < MAPS_TRIES && atomic_load(&s_have) && s_kit.home[0] && s_stop_day != today()) {
        j->seen = now_ms();
        min = 0;
    }
    unlock();
    return min;
}
int mapbox_ahead(const char *id, const char *ask, int64_t at)
{
    if (!s_mu || xSemaphoreTake(s_mu, pdMS_TO_TICKS(20)) != pdTRUE) return 0;
    job_t *j = &s_job[AHEAD];
    if (strcmp(j->id, id)) {
        job_new(j, id, ask, at, INT64_MAX);
    }
    const int min = j->drive;
    unlock();
    return min;
}
void mapbox_more(const now_event_t *e, event_more_t *out)
{
    if (!s_mu || xSemaphoreTake(s_mu, pdMS_TO_TICKS(50)) != pdTRUE) return;
    const job_t *j = &s_job[0];
    if (j->id[0] && j->start == e->start && j->end == e->end) {
        if (here(j->id) || coming(j)) strlcpy(out->map, j->id, sizeof(out->map));
        out->drive_min = j->drive;
    }
    unlock();
}
bool mapbox_has(const char *id)
{
    if (!s_mu || xSemaphoreTake(s_mu, pdMS_TO_TICKS(50)) != pdTRUE) return false;
    const bool h = here(id);
    unlock();
    return h;
}
uint8_t *mapbox_png(const char *id, size_t *n)
{
    *n = 0;
    if (!s_mu) return NULL;
    lock();
    const int i = maps_kept_at(s_kept, id);
    unlock();
    char path[sizeof(MAP_PATH) + 12], had[ID_N];
    snprintf(path, sizeof(path), MAP_PATH, i);
    FILE *f = i >= 0 ? fopen(path, "rb") : NULL;
    if (!f) return NULL;
    const long at = ID_N + (long)sizeof(uint32_t), end = fread(had, 1, ID_N, f) != ID_N || memcmp(had, id, ID_N) || fseek(f, 0, SEEK_END) ? 0 : ftell(f);   // its own size: the full screen's picture is held meanwhile
    const size_t len = end > at && end - at <= PNG_MAX ? (size_t)(end - at) : 0;
    uint8_t *b = len && !fseek(f, at, SEEK_SET) ? heap_caps_malloc(len, MALLOC_CAP_SPIRAM) : NULL;
    if (b) *n = fread(b, 1, len, f);
    fclose(f);
    if (*n) return b;
    heap_caps_free(b);
    return NULL;
}
const char *mapbox_demo(void)
{
    static const char ID[] = "m0000000000";
    return s_mu && !atomic_load(&s_on) && save(ID, (const char *)MAP_DEMO, sizeof(MAP_DEMO)) ? ID : "";
}
#endif
