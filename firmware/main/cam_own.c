#include "cam_own.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "app.h"
#include "cam_alert.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "live.h"
#include "mac_status.h"
#include "nav.h"
#include "nvs.h"
#include "storage.h"
#include "sync.h"
#include "talk.h"
#include "use_log.h"
#include "watch.h"

#define FILE_PATH   STORAGE_ROOT "/puffs/cam_today"
#define KEY         "cam_mute"
#define AGAIN_MS    60000           // flash or the card didn't take it
#define TELL_MS     30000           // the Mac didn't answer
#define TELL_SAME   300000          // it answered and still says otherwise
#define LIST_MS     25000           // after an alert of the Mac's: its row is there once the picture was looked at...
#define LIST_LATE   120             // ...at most this much later, s
static const char *const SET_KEY[CO_SETS] = { "fullscreen", "hide_family", "deliveries_only", "quiet" };

static SemaphoreHandle_t s_mu;      // all of these
static EXT_RAM_BSS_ATTR co_list_t s_l;
static EXT_RAM_BSS_ATTR co_mutes_t s_m;
static bool s_loaded, s_dirty;      // the card was read; the list is behind there
static bool s_takes;                // the Mac says its mutes, so it takes ours (not an older bridge)
static uint32_t s_theirs[CO_CAMS + 1];   // an older bridge's own, and its pause: till when, by the uptime
static int64_t s_mac_at, s_newest;  // when the Mac's list last came; the newest of its alerts seen (epoch s)
static int64_t s_list_at, s_tell_at, s_card_at, s_flash_at;   // not before, ms
static int s_lists, s_fails;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static uint32_t up_s(void) { return (uint32_t)(now_ms() / 1000) + 1; }
static bool lock(void)              // and the clock looked at
{
    if (!s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    co_clock(&s_m, time(NULL), up_s());
    return true;
}
static void unlock(void) { xSemaphoreGive(s_mu); }
static void say_mutes(const char *who)   // s_mu held
{
    int n = 0;
    for (int i = 0; i < CO_KEYS; i++) n += *s_m.m[i].key && strcmp(s_m.m[i].key, CO_PAUSE) && co_left(&s_m, s_m.m[i].key, up_s());
    use_log("cameras: %s: all of them %s, %d muted by itself", who, co_left(&s_m, CO_PAUSE, up_s()) ? "paused" : "not paused", n);
}

void cam_own_init(void)
{
    if (s_mu) return;
    SemaphoreHandle_t mu = xSemaphoreCreateMutex();
    if (!mu) return;
    co_mutes_file_t f;
    size_t n = sizeof(f);
    nvs_handle_t h;
    co_clock(&s_m, time(NULL), up_s());
    if (nvs_open("puffs", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, KEY, &f, &n) == ESP_OK) co_mutes_unpack(&s_m, &f, n, up_s());
        nvs_close(h);
    }
    s_mu = mu;
}
bool cam_own_saving(void) { return s_m.dirty && now_ms() >= s_flash_at; }
void cam_own_save(void)
{
    co_mutes_file_t f;
    if (!lock()) return;
    co_mutes_pack(&s_m, &f);
    s_m.dirty = false;
    unlock();
    nvs_handle_t h;
    esp_err_t e = nvs_open("puffs", NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_blob(h, KEY, &f, sizeof(f));
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e == ESP_OK) return;
    use_log("cameras: mutes not kept (%d), tried again", (int)e);
    if (lock()) { s_m.dirty = true; s_flash_at = now_ms() + AGAIN_MS; unlock(); }
}

// ---------------------------------------------------------------- the mutes
bool cam_own_mute(const char *key, int minutes)
{
    if (!lock()) return false;
    const bool ok = co_mute(&s_m, key, minutes, up_s());
    if (ok) { s_tell_at = s_flash_at = 0; say_mutes("set on Puffs"); }
    unlock();
    return ok;
}
bool cam_own_quiet(const char *key)
{
    if (!lock()) return false;
    const bool q = co_quiet(&s_m, key, up_s());
    unlock();
    return q;
}
bool cam_own_full(void)
{
    if (!lock()) return true;
    const bool known = s_l.ncam > 0, on = s_l.set[0], quiet = s_l.set[3];
    unlock();
    return !known || (on && !(quiet && cam_quiet_now()));
}
static void heard(const cJSON *o)   // s_mu held
{
    bool was = s_m.dirty;
    const cJSON *e;
    s_m.dirty = false;
    co_heard_begin(&s_m);
    cJSON_ArrayForEach(e, o) {
        const cJSON *u = cJSON_GetArrayItem(e, 0), *a = cJSON_GetArrayItem(e, 1);
        if (e->string && cJSON_IsNumber(u) && cJSON_IsNumber(a)) co_heard(&s_m, e->string, u->valuedouble, a->valuedouble, up_s());
    }
    if (s_m.dirty) { s_flash_at = 0; say_mutes("changed on the Mac"); }
    s_m.dirty |= was;
    s_takes = true;
}
void cam_own_mac_mutes(const cJSON *o)
{
    if (!cJSON_IsObject(o) || !lock()) return;
    heard(o);
    unlock();
}

// ---------------------------------------------------------------- the list
void cam_own_seen(const char *id, const char *where, const char *line, int64_t at, bool own)
{
    co_ev_t e = { .at = at, .from = own ? CO_OWN : CO_SEEN };
    if (*id != 'c' || !co_key_ok(id)) return;          // (an event's id is made as a camera's key; "csignin" is no event)
    snprintf(e.id, sizeof(e.id), "%s", id);
    snprintf(e.where, sizeof(e.where), "%s", where);
    snprintf(e.line, sizeof(e.line), "%s", line);
    if (!lock()) return;
    bool put = false;
    if (own || at >= s_mac_at - LIST_LATE) put = co_put(&s_l, &e);   // (older, and not in the Mac's list since: taken back there, or over)
    s_dirty |= put;
    if (!own && (put || at > s_newest)) {
        if (at > s_newest) s_newest = at;
        s_list_at = now_ms() + LIST_MS;
        s_lists = 2;
    }
    unlock();
}
void cam_own_drop(const char *id)
{
    if (!lock()) return;
    s_dirty |= co_drop(&s_l, id);
    unlock();
}
static void str(char *dst, size_t n, const cJSON *j) { snprintf(dst, n, "%s", cJSON_IsString(j) ? j->valuestring : ""); }
static int num(const cJSON *j) { return cJSON_IsNumber(j) ? j->valueint : 0; }

bool cam_own_mac(const char *json)
{
    cJSON *j = cJSON_Parse(json);
    const cJSON *cams = cJSON_GetObjectItem(j, "cameras"), *today = cJSON_GetObjectItem(j, "today"), *set = cJSON_GetObjectItem(j, "settings"), *it;
    co_list_t *was = heap_caps_malloc(sizeof(*was), MALLOC_CAP_SPIRAM);
    if (!cJSON_IsArray(cams) || !cJSON_IsArray(today) || !was || !lock()) { heap_caps_free(was); cJSON_Delete(j); return false; }
    memcpy(was, &s_l, sizeof(s_l));
    co_mac_begin(&s_l);
    cJSON_ArrayForEach(it, today) {
        co_ev_t e = { .from = CO_MAC, .pic = cJSON_IsTrue(cJSON_GetObjectItem(it, "pic")) };
        const cJSON *at = cJSON_GetObjectItem(it, "at");
        str(e.id, sizeof(e.id), cJSON_GetObjectItem(it, "id"));
        str(e.where, sizeof(e.where), cJSON_GetObjectItem(it, "where"));
        str(e.line, sizeof(e.line), cJSON_GetObjectItem(it, "line"));
        e.at = cJSON_IsNumber(at) ? (int64_t)at->valuedouble : 0;
        co_put(&s_l, &e);
    }
    if (cJSON_GetArraySize(cams)) {      // none: Google hasn't told the Mac yet
        memset(s_l.cam, 0, sizeof(s_l.cam));
        s_l.ncam = 0;
        cJSON_ArrayForEach(it, cams) {
            if (s_l.ncam >= CO_CAMS) break;
            co_cam_t *c = &s_l.cam[s_l.ncam++];
            str(c->name, sizeof(c->name), cJSON_GetObjectItem(it, "name"));
            str(c->key, sizeof(c->key), cJSON_GetObjectItem(it, "key"));
            const int min = *c->key ? 0 : num(cJSON_GetObjectItem(it, "muted_min"));
            s_theirs[s_l.ncam - 1] = min > 0 ? up_s() + min * 60 + 59 : 0;
        }
    }
    const int fam = num(cJSON_GetObjectItem(j, "family_hidden"));
    const int64_t now = time(NULL);
    if (fam != s_l.family || (fam && !co_same_day(s_l.family_at, now))) { s_l.family = fam; s_l.family_at = now; }
    for (int i = 0; i < CO_SETS; i++) {
        const cJSON *v = cJSON_GetObjectItem(set, SET_KEY[i]);
        if (cJSON_IsBool(v)) s_l.set[i] = cJSON_IsTrue(v);
    }
    s_dirty |= memcmp(was, &s_l, sizeof(s_l)) != 0;
    s_mac_at = now;
    const cJSON *m = cJSON_GetObjectItem(j, "mutes");
    const int min = num(cJSON_GetObjectItem(j, "paused_min"));
    s_theirs[CO_CAMS] = !cJSON_IsObject(m) && min > 0 ? up_s() + min * 60 + 59 : 0;
    if (cJSON_IsObject(m)) heard(m);
    unlock();
    heap_caps_free(was);
    cJSON_Delete(j);
    return true;
}

void cam_own_view(cam_own_view_t *v)
{
    memset(v, 0, sizeof(*v));
    if (!lock()) return;
    co_today(&v->l, &s_l, time(NULL));
    for (int i = 0; i <= CO_CAMS; i++) {
        const uint32_t up = up_s(), a = co_left(&s_m, i < CO_CAMS ? v->l.cam[i].key : CO_PAUSE, up), b = s_theirs[i] > up ? s_theirs[i] - up : 0;
        *(i < CO_CAMS ? &v->muted[i] : &v->paused) = (int)((a > b ? a : b) / 60);
    }
    v->old = !s_l.ncam || !*s_l.cam[0].key;
    v->any = s_l.ncam || s_l.nev;
    unlock();
}

// ---------------------------------------------------------------- the worker's part
static bool calm(void)                   // the card: never as a talk starts, nor while anything moves
{
    return !talk_busy() && live_state() != LIVE_CONNECTING && (!app_screen_awake() || nav_still());
}
static void card_read(co_list_file_t *f)
{
    static const char *const P[] = { FILE_PATH, FILE_PATH ".part" };   // the second: the power went between its two names
    co_list_t *l = heap_caps_malloc(sizeof(*l), MALLOC_CAP_SPIRAM);
    bool got = false;
    for (int i = 0; i < 2 && l && !got; i++) {
        FILE *in = fopen(P[i], "rb");
        if (!in) continue;
        const size_t n = fread(f, 1, sizeof(*f), in);
        fclose(in);
        got = co_list_unpack(l, f, n);
    }
    if (l && lock()) {
        if (got) co_merge(&s_l, l);
        s_loaded = true;
        unlock();
    }
    if (got) use_log("cameras: the list on the card: %d kept", (int)l->nev);
    heap_caps_free(l);
}
static void card_write(co_list_file_t *f)
{
    if (!lock()) return;
    co_list_pack(f, &s_l);
    s_dirty = false;
    unlock();
    mkdir(STORAGE_ROOT "/puffs", 0775);
    FILE *o = fopen(FILE_PATH ".part", "wb");
    bool ok = o && fwrite(f, 1, sizeof(*f), o) == sizeof(*f);
    if (o && fclose(o) != 0) ok = false;
    if (ok) { unlink(FILE_PATH); ok = rename(FILE_PATH ".part", FILE_PATH) == 0; }   // whole or not at all
    else unlink(FILE_PATH ".part");
    static bool told;
    if (!ok && !told) use_log("cameras: the list isn't on the card, tried again");
    told = !ok;
    if (!ok && lock()) { s_dirty = true; s_card_at = now_ms() + AGAIN_MS; unlock(); }
}
static void tell(char *buf, int cap)
{
    char body[CO_KEYS * 40];
    if (!lock()) return;
    const bool due = s_takes && co_to_tell(&s_m) && now_ms() >= s_tell_at && co_say(&s_m, body, sizeof(body));
    if (due) s_tell_at = now_ms() + TELL_MS;
    unlock();
    if (!due) return;
    cJSON *j = watch_post("/camera/mutes", body, buf, cap, 5000) > 0 ? cJSON_Parse(buf) : NULL;
    const bool ok = cJSON_IsObject(j);
    bool left = true;
    if (lock()) {
        if (ok) heard(j);
        left = co_to_tell(&s_m);
        if (ok && left && s_tell_at) s_tell_at = now_ms() + TELL_SAME;   // (0: changed again meanwhile, at once)
        s_fails = ok ? 0 : s_fails + 1;
        if (s_fails > 2) { s_takes = false; s_fails = 0; }               // (an older bridge again?) till a check-in has its mutes in it
        unlock();
    }
    use_log("cameras: mutes told to the Mac: %s", !ok ? "no answer" : left ? "not all taken" : "taken");
    cJSON_Delete(j);
}
void cam_own_tick(char *buf, int cap, bool quiet)
{
    if (!s_mu || !buf) return;
    if (storage_ready() && (!s_loaded || (s_dirty && now_ms() >= s_card_at)) && calm()) {
        co_list_file_t *f = heap_caps_malloc(sizeof(*f), MALLOC_CAP_SPIRAM);
        if (f && !s_loaded) card_read(f);
        else if (f) card_write(f);
        heap_caps_free(f);
    }
    if (!sync_connected() || !mac_online() || talk_busy() || live_busy() || live_state() == LIVE_CONNECTING) return;
    tell(buf, cap);
    if (!quiet && s_lists && now_ms() >= s_list_at) {
        s_list_at = now_ms() + 2 * LIST_MS;
        s_lists--;
        if (watch_request("/camera/app", false, buf, cap, 6000) > 0) cam_own_mac(buf);
    }
}
