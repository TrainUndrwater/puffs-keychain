// vnotes.c: see vnotes.h.
#include "vnotes.h"
#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "cJSON.h"
#include "audio.h"
#include "live.h"
#include "storage.h"
#include "talk.h"
#include "use_log.h"
#include "watch.h"

static const char *TAG = "vnotes";
#define NDIR       STORAGE_ROOT "/puffs/notes"
#define FILE_MAX   (24 * 1024)
#define KEEP_FREE  (2ULL << 30)       // under this, the oldest recordings already on the Mac go first
#define PLAY_BYTES 4096

typedef enum { J_LIST, J_REC, J_OPEN, J_TODO, J_MAC, J_KEPT, J_COUNT } job_kind_t;
typedef struct { job_kind_t k; char id[VN_ID_MAX]; int i; bool on; void *p; } job_t;   // p: PSRAM, the task frees it

static QueueHandle_t s_q;
static SemaphoreHandle_t s_mu;                    // s_it, s_n, s_open, s_res
static EXT_RAM_BSS_ATTR vn_item_t s_it[VN_MAX];   // newest first
static int s_n;
static atomic_bool s_listed;
static atomic_uint s_rev;
static atomic_int s_waiting = -1;                 // recordings the Mac hasn't taken; -1: not counted yet
static vn_note_t *s_open;                         // read, waiting for the screen
static EXT_RAM_BSS_ATTR char s_open_id[VN_ID_MAX];
static EXT_RAM_BSS_ATTR vn_rec_t s_res;
static bool s_res_new;

static void lock(void) { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }
static void moved(void) { atomic_fetch_add(&s_rev, 1); }
static void path_of(char *p, size_t n, const char *id, const char *ext) { snprintf(p, n, NDIR "/%s%s", id, ext); }
static char *text_dup(const char *s)
{
    size_t n = strlen(s ? s : "") + 1;
    char *d = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (d) memcpy(d, s ? s : "", n);
    return d;
}
static const char *jstr(const cJSON *j, const char *k) { const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(j, k)); return s ? s : ""; }
static double jnum(const cJSON *j, const char *k) { const cJSON *v = cJSON_GetObjectItem(j, k); return cJSON_IsNumber(v) ? v->valuedouble : 0; }

// ---------------------------------------------------------------- a note's file
void vnotes_free(vn_note_t *n)
{
    if (!n) return;
    heap_caps_free(n->summary);
    heap_caps_free(n->transcript);
    for (int i = 0; i < VN_TODOS; i++) heap_caps_free(n->todo[i]);
    heap_caps_free(n);
}

static void item_from(vn_item_t *it, const cJSON *j)
{
    memset(it, 0, sizeof(*it));
    strlcpy(it->id, jstr(j, "id"), sizeof(it->id));
    strlcpy(it->title, jstr(j, "title"), sizeof(it->title));
    it->at = (int64_t)jnum(j, "at");
    it->secs = (uint32_t)jnum(j, "secs");
    it->state = (uint8_t)jnum(j, "state");
    it->left = (uint8_t)jnum(j, "left");
}

// the first line only (item), or both (note)
static bool file_read(const char *id, vn_item_t *item, vn_note_t **note)
{
    char p[96];
    path_of(p, sizeof(p), id, ".vn");
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    size_t cap = note ? FILE_MAX : 512;
    char *b = heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM);
    size_t n = b ? fread(b, 1, cap, f) : 0;
    fclose(f);
    if (b) b[n] = 0;
    char *nl = b ? strchr(b, '\n') : NULL;
    if (nl) *nl = 0;
    cJSON *a = nl ? cJSON_Parse(b) : NULL;
    bool ok = a != NULL;
    vn_item_t it;
    if (ok) item_from(&it, a);
    ok = ok && !strcmp(it.id, id);
    if (ok && item) *item = it;
    if (ok && note) {
        cJSON *r = cJSON_Parse(nl + 1);
        vn_note_t *v = r ? heap_caps_calloc(1, sizeof(*v), MALLOC_CAP_SPIRAM) : NULL;
        ok = v != NULL;
        if (v) {
            v->it = it;
            v->summary = text_dup(jstr(r, "summary"));
            v->transcript = text_dup(jstr(r, "transcript"));
            cJSON *t = cJSON_GetObjectItem(r, "todos"), *w = cJSON_GetObjectItem(r, "wave");
            for (int i = 0; i < cJSON_GetArraySize(t) && v->todos < VN_TODOS; i++) {
                cJSON *e = cJSON_GetArrayItem(t, i);
                if (!(v->todo[v->todos] = text_dup(jstr(e, "t")))) break;
                v->done[v->todos++] = cJSON_IsTrue(cJSON_GetObjectItem(e, "done"));
            }
            for (int i = 0; i < cJSON_GetArraySize(w) && i < VN_BARS; i++) v->bars[i] = (uint8_t)cJSON_GetArrayItem(w, i)->valueint;
            if (!v->summary || !v->transcript) { vnotes_free(v); v = NULL; ok = false; }
        }
        *note = v;
        cJSON_Delete(r);
    }
    cJSON_Delete(a);
    heap_caps_free(b);
    return ok;
}

static bool file_write(const vn_note_t *v)
{
    cJSON *a = cJSON_CreateObject(), *r = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", v->it.id);
    cJSON_AddStringToObject(a, "title", v->it.title);
    cJSON_AddNumberToObject(a, "at", (double)v->it.at);
    cJSON_AddNumberToObject(a, "secs", v->it.secs);
    cJSON_AddNumberToObject(a, "state", v->it.state);
    cJSON_AddNumberToObject(a, "left", v->it.left);
    cJSON_AddStringToObject(r, "summary", v->summary ? v->summary : "");
    cJSON *t = cJSON_AddArrayToObject(r, "todos"), *w = cJSON_AddArrayToObject(r, "wave");
    for (int i = 0; i < v->todos; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "t", v->todo[i]);
        cJSON_AddBoolToObject(e, "done", v->done[i]);
        cJSON_AddItemToArray(t, e);
    }
    for (int i = 0; i < VN_BARS; i++) cJSON_AddItemToArray(w, cJSON_CreateNumber(v->bars[i]));
    cJSON_AddStringToObject(r, "transcript", v->transcript ? v->transcript : "");
    char *as = cJSON_PrintUnformatted(a), *rs = cJSON_PrintUnformatted(r);
    char p[96], tmp[104];
    path_of(p, sizeof(p), v->it.id, ".vn");
    snprintf(tmp, sizeof(tmp), "%s.part", p);
    FILE *f = as && rs ? fopen(tmp, "wb") : NULL;
    bool ok = f && fprintf(f, "%s\n", as) > 0 && fputs(rs, f) >= 0;
    if (f) ok = fclose(f) == 0 && ok;
    if (ok) { unlink(p); ok = rename(tmp, p) == 0; }   // whole or not at all
    if (!ok) { unlink(tmp); storage_event("voice note: %s's page didn't save", v->it.id); }
    cJSON_free(as);
    cJSON_free(rs);
    cJSON_Delete(a);
    cJSON_Delete(r);
    return ok;
}

// ---------------------------------------------------------------- the list
static void list_put(const vn_item_t *it)   // its place by time, or its new words in the place it has
{
    lock();
    int i = 0;
    while (i < s_n && strcmp(s_it[i].id, it->id)) i++;
    if (i < s_n) s_it[i] = *it;
    else {
        int k = 0;
        while (k < s_n && s_it[k].at >= it->at && it->at) k++;   // no clock: newest
        if (k < VN_MAX) {
            if (s_n == VN_MAX) s_n--;
            memmove(&s_it[k + 1], &s_it[k], (s_n - k) * sizeof(s_it[0]));
            s_it[k] = *it;
            s_n++;
        }
    }
    unlock();
    moved();
}

static void prune(void)   // the list's end, and room on the card. Never one the Mac doesn't have
{
    static EXT_RAM_BSS_ATTR char id[VN_ID_MAX];
    char p[96];
    DIR *d = opendir(NDIR);
    if (!d) return;
    struct dirent *e;
    int gone = 0;
    while ((e = readdir(d)) && gone < 8) {
        size_t n = strlen(e->d_name);
        if (n < 4 || n - 3 >= sizeof(id) || strcmp(e->d_name + n - 3, ".vn")) continue;
        memcpy(id, e->d_name, n - 3);
        id[n - 3] = 0;
        bool listed = false;
        lock();
        for (int i = 0; i < s_n; i++) listed |= !strcmp(s_it[i].id, id);
        unlock();
        vn_item_t it;
        if (listed || !file_read(id, &it, NULL) || it.state == VN_SAVED) continue;
        path_of(p, sizeof(p), id, ".vn");
        unlink(p);
        path_of(p, sizeof(p), id, ".wav");
        unlink(p);
        gone++;
    }
    closedir(d);
    for (int i = VN_MAX - 1; i > 2 && storage_free_bytes() < KEEP_FREE; i--) {
        lock();
        bool have = i < s_n;
        if (have) strlcpy(id, s_it[i].id, sizeof(id));
        unlock();
        if (!have) continue;
        path_of(p, sizeof(p), id, ".wav");   // already on the Mac: only what's in notes/ goes, never the inbox
        if (unlink(p) == 0) storage_event("voice note: %s's sound removed for room (the Mac has it)", id);
    }
}

static void list_read(void)
{
    if (atomic_load(&s_listed)) return;
    DIR *d = opendir(NDIR);
    struct dirent *e;
    static EXT_RAM_BSS_ATTR char id[VN_ID_MAX];
    while (d && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n < 4 || n - 3 >= sizeof(id) || strcmp(e->d_name + n - 3, ".vn")) continue;
        memcpy(id, e->d_name, n - 3);
        id[n - 3] = 0;
        vn_item_t it;
        if (vn_id_ok(id) && file_read(id, &it, NULL)) list_put(&it);
    }
    if (d) closedir(d);
    atomic_store(&s_listed, true);
    moved();
}

static void saved(const vn_note_t *v)   // to the card, the list and the open page
{
    file_write(v);
    list_put(&v->it);
    lock();
    bool open = !strcmp(s_open_id, v->it.id);
    unlock();
    if (open) vnotes_open(v->it.id);   // read again: the page fills in while it's looked at
}

// ---------------------------------------------------------------- the task
static void nudge(const char *id)   // the Mac fetches it now; asleep or away, every check-in says one waits (vnotes_waiting)
{
    char path[80], out[32];
    snprintf(path, sizeof(path), "/vnote/new?id=%s", id);
    if (watch_request(path, true, out, sizeof(out), 4000) >= 0) ESP_LOGI(TAG, "the Mac was told about %s", id);
}

static void count_waiting(void)
{
    char id[VN_ID_MAX];
    int n = 0;
    DIR *d = opendir(STORAGE_INBOX);
    for (struct dirent *e; d && (e = readdir(d));) {
        size_t k = strlen(e->d_name);
        if (k < 5 || k - 4 >= sizeof(id) || strcmp(e->d_name + k - 4, ".wav")) continue;
        memcpy(id, e->d_name, k - 4);
        id[k - 4] = 0;
        n += vn_id_ok(id);
    }
    if (d) closedir(d);
    atomic_store(&s_waiting, n);
}

static int left_of(const vn_note_t *v) { int n = 0; for (int i = 0; i < v->todos; i++) n += !v->done[i]; return n; }

static void from_mac(const cJSON *j)
{
    const char *id = jstr(j, "id"), *st = jstr(j, "state");
    vn_note_t *v = NULL;
    if (!file_read(id, NULL, &v)) {   // one saved after a crash: its page never was made here
        v = heap_caps_calloc(1, sizeof(*v), MALLOC_CAP_SPIRAM);
        if (!v) return;
        strlcpy(v->it.id, id, sizeof(v->it.id));
        v->it.at = (int64_t)jnum(j, "at");
        v->it.secs = (uint32_t)jnum(j, "secs");
    }
    if (!strcmp(st, "writing")) {
        if (v->it.state == VN_SAVED) v->it.state = VN_WRITING;
    } else {
        v->it.state = !strcmp(st, "empty") ? VN_EMPTY : VN_DONE;
        strlcpy(v->it.title, jstr(j, "title"), sizeof(v->it.title));
        for (size_t n = strlen(v->it.title); n == sizeof(v->it.title) - 1 && n && (v->it.title[n - 1] & 0x80); n--) v->it.title[n - 1] = 0;
        heap_caps_free(v->summary);
        heap_caps_free(v->transcript);
        for (int i = 0; i < VN_TODOS; i++) { heap_caps_free(v->todo[i]); v->todo[i] = NULL; }
        v->summary = text_dup(jstr(j, "summary"));
        v->transcript = text_dup(jstr(j, "transcript"));
        v->todos = 0;
        cJSON *t = cJSON_GetObjectItem(j, "todos");
        for (int i = 0; i < cJSON_GetArraySize(t) && v->todos < VN_TODOS; i++) {
            cJSON *e = cJSON_GetArrayItem(t, i);
            if (!(v->todo[v->todos] = text_dup(jstr(e, "t")))) break;
            v->done[v->todos++] = cJSON_IsTrue(cJSON_GetObjectItem(e, "done"));
        }
        v->it.left = (uint8_t)left_of(v);
    }
    saved(v);
    vnotes_free(v);
}

static void worker(void *arg)
{
    (void)arg;
    static EXT_RAM_BSS_ATTR job_t j;
    char p[96];
    for (;;) {
        if (xQueueReceive(s_q, &j, portMAX_DELAY) != pdTRUE) continue;
        if (!storage_ready()) { atomic_store(&s_listed, true); moved(); cJSON_Delete(j.k == J_MAC ? j.p : NULL); if (j.k == J_REC) heap_caps_free(j.p); continue; }
        if (j.k == J_COUNT) { count_waiting(); continue; }
        mkdir(NDIR, 0775);
        list_read();
        vn_note_t *v = NULL;
        switch (j.k) {
        case J_LIST: break;
        case J_REC: {
            const vn_rec_t *r = j.p;
            v = heap_caps_calloc(1, sizeof(*v), MALLOC_CAP_SPIRAM);
            if (v) {
                strlcpy(v->it.id, r->id, sizeof(v->it.id));
                v->it.at = r->at;
                v->it.secs = (r->rec_ms + 500) / 1000;
                v->it.state = VN_SAVED;
                memcpy(v->bars, r->bars, sizeof(v->bars));
                saved(v);
            }
            prune();
            count_waiting();
            nudge(r->id);
            heap_caps_free(j.p);
            break;
        }
        case J_OPEN:
            if (file_read(j.id, NULL, &v)) {
                struct stat st;
                path_of(p, sizeof(p), j.id, ".wav");
                v->audio = stat(p, &st) == 0;
                if (!v->audio) {
                    snprintf(p, sizeof(p), STORAGE_INBOX "/%s.wav", j.id);
                    v->audio = stat(p, &st) == 0;
                }
                lock();
                vn_note_t *old = s_open;
                bool still = !strcmp(s_open_id, j.id);
                if (still) { s_open = v; v = old; }
                unlock();
                if (still) moved();
            }
            break;
        case J_TODO:
            if (file_read(j.id, NULL, &v) && j.i >= 0 && j.i < v->todos && v->done[j.i] != j.on) {
                v->done[j.i] = j.on;
                v->it.left = (uint8_t)left_of(v);
                file_write(v);
                list_put(&v->it);
                char path[112], out[32];
                snprintf(path, sizeof(path), "/vnote/todo?id=%s&i=%d&done=%d", j.id, j.i, j.on);
                if (watch_request(path, true, out, sizeof(out), 4000) < 0) use_log("vnote todo: the Mac didn't hear it");
            }
            break;
        case J_MAC:
            from_mac(j.p);
            cJSON_Delete(j.p);
            break;
        case J_KEPT:
            if (file_read(j.id, NULL, &v) && v->it.state == VN_SAVED) { v->it.state = VN_WRITING; saved(v); }
            break;
        case J_COUNT:   // handled before the switch; here only so -Werror=switch sees every kind
            break;
        }
        vnotes_free(v);
    }
}

static bool post(job_t *j)
{
    static atomic_bool up;
    if (!s_q) return false;
    if (!atomic_exchange(&up, true) &&
        xTaskCreatePinnedToCoreWithCaps(worker, "vnotes", 6144, NULL, 3, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        atomic_store(&up, false);
        return false;
    }
    return xQueueSend(s_q, j, 0) == pdTRUE;
}

static void recorded(const vn_rec_t *r)   // audio.c's writer: the file is closed (or never was)
{
    char line[176];
    vn_log_line(line, sizeof(line), r);
    use_log("%s", line);
    lock();
    s_res = *r;
    s_res_new = true;
    unlock();
    if (!r->saved) return;
    job_t j = { .k = J_REC, .p = heap_caps_malloc(sizeof(*r), MALLOC_CAP_SPIRAM) };
    if (!j.p) return;
    memcpy(j.p, r, sizeof(*r));
    if (!post(&j)) heap_caps_free(j.p);
}

void vnotes_recovered(const char *file, long bytes, bool kept)   // before vnotes_start: only a log line
{
    size_t n = strlen(file);
    vn_rec_t r = { .end = VN_END_RESTART, .peak_db = -90, .saved = kept && bytes > 44 };   // (how loud, and from where: not known now)
    if (n < 5 || n - 4 >= sizeof(r.id) || strcmp(file + n - 4, ".wav")) return;
    memcpy(r.id, file, n - 4);
    if (!vn_id_ok(r.id)) return;
    r.rec_ms = bytes > 44 ? (uint32_t)((uint64_t)(bytes - 44) * 1000 / (2 * CONFIG_PUFFS_SAMPLE_RATE)) : 0;
    char line[176];
    vn_log_line(line, sizeof(line), &r);
    use_log("%s", line);
}

void vnotes_start(void)
{
    s_mu = xSemaphoreCreateMutex();
    s_q = xQueueCreateWithCaps(12, sizeof(job_t), MALLOC_CAP_SPIRAM);
    audio_note_on_done(recorded);
}

void vnotes_want_list(void) { if (!atomic_load(&s_listed)) post(&(job_t){ .k = J_LIST }); }
void vnotes_recount(void) { post(&(job_t){ .k = J_COUNT }); }
int vnotes_waiting(void)
{
    int n = atomic_load(&s_waiting);
    if (n < 0) vnotes_recount();   // the first time since the start: known by the next check-in
    return n > 0 ? n : 0;
}
bool vnotes_listed(void) { return atomic_load(&s_listed); }
uint32_t vnotes_rev(void) { return atomic_load(&s_rev); }
int vnotes_list(vn_item_t *out, int cap)
{
    lock();
    int n = s_n < cap ? s_n : cap;
    memcpy(out, s_it, n * sizeof(*out));
    unlock();
    return n;
}
void vnotes_open(const char *id)
{
    lock();
    vn_note_t *old = s_open;
    s_open = NULL;
    if (id != s_open_id) strlcpy(s_open_id, id, sizeof(s_open_id));
    unlock();
    vnotes_free(old);
    if (!*id) return;
    job_t j = { .k = J_OPEN };
    strlcpy(j.id, id, sizeof(j.id));
    post(&j);
}
vn_note_t *vnotes_opened(void)
{
    lock();
    vn_note_t *v = s_open;
    s_open = NULL;
    unlock();
    return v;
}
void vnotes_tick_todo(const char *id, int i, bool done)
{
    job_t j = { .k = J_TODO, .i = i, .on = done };
    strlcpy(j.id, id, sizeof(j.id));
    post(&j);
}
bool vnotes_result(vn_rec_t *out)
{
    lock();
    bool is = s_res_new;
    if (is) *out = s_res;
    s_res_new = false;
    unlock();
    return is;
}
bool vnotes_from_mac(const char *json)
{
    cJSON *j = cJSON_Parse(json);
    job_t job = { .k = J_MAC, .p = j };
    if (j && vn_id_ok(jstr(j, "id")) && post(&job)) return true;
    cJSON_Delete(j);
    return false;
}
bool vnotes_keep_audio(const char *file)
{
    job_t j = { .k = J_KEPT };
    size_t n = strlen(file);
    if (n < 5 || n - 4 >= sizeof(j.id) || strcmp(file + n - 4, ".wav")) return false;
    memcpy(j.id, file, n - 4);
    if (!vn_id_ok(j.id)) return false;
    char from[96], to[96];
    snprintf(from, sizeof(from), STORAGE_INBOX "/%s", file);
    path_of(to, sizeof(to), j.id, ".wav");
    mkdir(NDIR, 0775);
    if (rename(from, to) != 0) return false;   // the caller removes it, as it always did
    post(&j);
    return true;
}

// ---------------------------------------------------------------- playing
static atomic_uint s_gen, s_pos;      // s_gen: each play or stop is a new one
static atomic_bool s_playing, s_ended;
static uint32_t s_from;
static EXT_RAM_BSS_ATTR char s_pid[VN_ID_MAX];
static TaskHandle_t s_player;

static bool speaker_wanted(void) { return talk_busy() || live_busy() || audio_note_active() || audio_incognito(); }

static void player(void *arg)
{
    (void)arg;
    int16_t *b = heap_caps_malloc(PLAY_BYTES, MALLOC_CAP_SPIRAM);
    unsigned seen = 0;
    for (;;) {
        while (seen == atomic_load(&s_gen)) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        char p[96];
        lock();
        unsigned gen = seen = atomic_load(&s_gen);
        bool on = atomic_load(&s_playing) && b;
        uint32_t from = s_from;
        path_of(p, sizeof(p), s_pid, ".wav");
        unlock();
        if (!on) continue;
        FILE *f = fopen(p, "rb");
        if (!f) {
            snprintf(p, sizeof(p), STORAGE_INBOX "/%s.wav", s_pid);
            f = fopen(p, "rb");
        }
        size_t n = 0;
        if (f && fseek(f, 44 + (long)from * (CONFIG_PUFFS_SAMPLE_RATE / 1000) * 2, SEEK_SET) == 0) {
            uint64_t at = (uint64_t)from * (CONFIG_PUFFS_SAMPLE_RATE / 1000);
            audio_speaker_sample(true);   // no echo canceller: there's nothing to talk over
            while (gen == atomic_load(&s_gen) && !speaker_wanted() && (n = fread(b, 1, PLAY_BYTES, f)) >= 2) {
                audio_play(b, n / 2);     // waits for the speaker, which keeps the pace
                at += n / 2;
                if (gen == atomic_load(&s_gen)) atomic_store(&s_pos, (unsigned)(at / (CONFIG_PUFFS_SAMPLE_RATE / 1000)));
            }
            if (!talk_busy() && !live_busy()) audio_speaker_sample(false);   // else it's the voice's now
        }
        if (f) fclose(f);
        else ESP_LOGW(TAG, "%s has no sound here", s_pid);
        lock();
        if (gen == atomic_load(&s_gen)) {
            atomic_store(&s_ended, n < 2 && !speaker_wanted());
            atomic_store(&s_playing, false);
        }
        unlock();
    }
}

bool vnotes_play(const char *id, uint32_t from_ms)
{
    if (!vn_id_ok(id) || speaker_wanted()) return false;
    if (!s_player && xTaskCreatePinnedToCoreWithCaps(player, "vnplay", 4096, NULL, 5, &s_player, 0, MALLOC_CAP_SPIRAM) != pdPASS) return false;
    lock();
    strlcpy(s_pid, id, sizeof(s_pid));
    s_from = from_ms;
    atomic_store(&s_pos, from_ms);
    atomic_store(&s_ended, false);
    atomic_store(&s_playing, true);
    atomic_fetch_add(&s_gen, 1);
    unlock();
    xTaskNotifyGive(s_player);
    return true;
}
void vnotes_play_stop(void)
{
    if (!atomic_load(&s_playing)) return;
    lock();
    atomic_store(&s_playing, false);
    atomic_fetch_add(&s_gen, 1);
    unlock();
    xTaskNotifyGive(s_player);
}
bool vnotes_playing(void) { return atomic_load(&s_playing); }
uint32_t vnotes_play_ms(void) { return atomic_load(&s_pos); }
bool vnotes_play_ended(void) { return atomic_load(&s_ended); }
