#include "mycal.h"
#if CONFIG_PUFFS_LIVE_VOICE
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "chores.h"
#include "app.h"
#include "live.h"
#include "live_kit.h"
#include "mailcal.h"
#include "mapbox.h"
#include "mycal_logic.h"
#include "nav.h"
#include "storage.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"

#define FILE_PATH  STORAGE_ROOT "/puffs/mycal"
#define IDLE_MS    4000                                          // nothing touched this long
#define RAM_FREE   (40 * 1024)                                   // a sign-in's handshake never comes near the 20 KB floor
#define RAM_BLOCK  (16 * 1024)

typedef struct { uint32_t magic, sum; int64_t at; int32_t n; mcl_event_t ev[MCL_MOST]; } kept_t;
#define MAGIC (0x4C41434Du ^ (uint32_t)sizeof(kept_t))           // another build's layout is not read
static SemaphoreHandle_t s_mu;
static EXT_RAM_BSS_ATTR kept_t s_kept;                           // s_mu
static atomic_bool s_on;
static int64_t s_tried;                                          // epoch s; the main task's
static void *ps(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM); }
static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static uint32_t sum(const kept_t *k)
{
    uint32_t h = 2166136261u;
    for (const uint8_t *p = (const uint8_t *)&k->at; p < (const uint8_t *)(k + 1); p++) h = (h ^ *p) * 16777619u;
    return h;
}

void mycal_init(void)
{
    s_mu = xSemaphoreCreateMutex();
    kept_t *k = s_mu ? ps(sizeof(*k)) : NULL;
    FILE *f = k ? fopen(FILE_PATH, "rb") : NULL;
    if (f) {
        const bool ok = fread(k, 1, sizeof(*k), f) == sizeof(*k) && k->magic == MAGIC && k->sum == sum(k) && k->n >= 0 && k->n <= MCL_MOST;
        fclose(f);
        if (ok) { s_kept = *k; use_log("calendar: %d long ones kept from before", (int)k->n); }
    }
    if (k) { memset(k, 0, sizeof(*k)); heap_caps_free(k); }
}
static void save(const kept_t *k)
{
    FILE *f = storage_ready() ? fopen(FILE_PATH ".part", "wb") : NULL;
    if (!f) return;
    bool ok = fwrite(k, 1, sizeof(*k), f) == sizeof(*k);
    if (fclose(f) != 0) ok = false;
    if (ok) { unlink(FILE_PATH); ok = rename(FILE_PATH ".part", FILE_PATH) == 0; }
    if (!ok) use_log("calendar: not saved to the card");
}

static void look(void)
{
    const int64_t now = time(NULL), t0 = esp_timer_get_time();
    mcl_raw_t *raw = ps(MCL_MOST * sizeof(*raw));
    kept_t *k = ps(sizeof(*k));
    int n = raw && k ? mailcal_longs(2, now, raw, MCL_MOST) : -1;
    const int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (n < 0) use_log("calendar: not read, %d ms", ms);         // what was read last stays
    else {
        wx_place_t home = { 0 };
        live_kit_place(&home);
        for (int i = 0; i < n; i++) mcl_event(&k->ev[i], &raw[i], home.city);
        k->magic = MAGIC;
        k->n = n;
        k->at = now;
        k->sum = sum(k);
        lock();
        const bool same = s_kept.n == n && !memcmp(s_kept.ev, k->ev, sizeof(k->ev));
        const int was = (int)s_kept.n;
        s_kept = *k;
        unlock();
        if (!same) save(k);
        use_log("calendar: %d long ones%s, %d ms, internal RAM %u KB", n, same ? ", as before" : was == n ? ", changed" : "", ms,
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }
    if (raw) { memset(raw, 0, MCL_MOST * sizeof(*raw)); heap_caps_free(raw); }
    if (k) { memset(k, 0, sizeof(*k)); heap_caps_free(k); }
}
static void task(void *arg)
{
    (void)arg;
    look();
    atomic_store(&s_on, false);
    chore_end();
    vTaskDeleteWithCaps(NULL);
}
static bool quiet(void)
{
    return sync_connected() && mailcal_ready() && !live_busy() && !talk_busy() && !nav_sheet_busy() && !mapbox_on()
        && heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= RAM_FREE && heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= RAM_BLOCK;
}
void mycal_tick(void)
{
    static int64_t next;
    const int64_t ms = esp_timer_get_time() / 1000, now = time(NULL);
    if (!s_mu || ms < next || now < 1735689600) return;
    next = ms + 1000;
    if (atomic_load(&s_on) || app_idle_ms() < IDLE_MS) return;   // (the time showing too: awake on battery it is never this long untouched)
    struct tm a, b;
    lock();
    const time_t at = (time_t)s_kept.at, t = (time_t)now;
    unlock();
    localtime_r(&at, &a);
    localtime_r(&t, &b);
    if (!mcl_due(now, at, s_tried, a.tm_yday != b.tm_yday || a.tm_year != b.tm_year) || !quiet() || !chore_begin()) return;
    atomic_store(&s_on, true);
    s_tried = now;
    if (xTaskCreateWithCaps(task, "mycal", 8192, NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) { atomic_store(&s_on, false); chore_end(); }
}
int mycal_long(now_event_t *ev, int most)
{
    const int64_t now = time(NULL);
    int n = 0;
    if (!s_mu) return 0;
    lock();
    for (int i = 0; i < s_kept.n && n < most; i++) {
        const mcl_event_t *k = &s_kept.ev[i];
        if (k->end <= now) continue;
        ev[n].start = k->start;
        ev[n].end = k->end;
        snprintf(ev[n++].title, sizeof(ev[0].title), "%s", k->title);
    }
    unlock();
    return n;
}
static const mcl_event_t *kept(const now_event_t *e)              // s_mu held
{
    for (int i = 0; i < s_kept.n; i++) {
        const mcl_event_t *k = &s_kept.ev[i];
        if (k->start == e->start && k->end == e->end && !strncmp(k->title, e->title, sizeof(e->title) - 1)) return k;
    }
    return NULL;
}
bool mycal_more(const now_event_t *e, event_more_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!s_mu) return false;
    lock();
    const mcl_event_t *k = kept(e);
    if (k) {
        snprintf(out->title, sizeof(out->title), "%s", k->title);
        snprintf(out->place, sizeof(out->place), "%s", k->place);
        snprintf(out->street, sizeof(out->street), "%s", k->street);
        snprintf(out->notes, sizeof(out->notes), "%s", k->notes);
    }
    unlock();
    return k != NULL;
}
bool mycal_ask(const now_event_t *e, char *out, size_t n)
{
    out[0] = 0;
    if (!s_mu) return false;
    lock();
    const mcl_event_t *k = kept(e);
    if (k) snprintf(out, n, "%s", k->ask);
    unlock();
    return out[0] != 0;
}
bool mycal_on(void) { return atomic_load(&s_on); }
#endif
