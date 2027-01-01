// voice_clip.c: see voice_clip.h
#include "voice_clip.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "chores.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "live.h"
#include "storage.h"
#include "talk.h"
#include "use_log.h"

#define DIR_PATH  STORAGE_ROOT "/puffs/voice"
#define PART_PATH DIR_PATH "/part"        // the one being written; one cut off is written over by the next
#define HOLD_FREE (400 * 1024)            // PSRAM left beside a clip that waits for the card, or it isn't kept this time
#define SHORT     (200 * 1024)            // under this in a talk it goes (live.c, CALL_PSRAM_MAP_KB)
#define PIECE     8192
#define MIN_N     1600                    // 0.1 s
typedef struct { uint32_t magic, sum; int32_t num, n; char voice[16], words[VC_WORDS]; int16_t pcm[]; } clip_t;
#define MAGIC (0x31504C43u ^ (uint32_t)sizeof(clip_t))
static _Atomic(clip_t *) s_held;          // waits for the card; whoever swaps it out owns it
static atomic_uint s_bad;                 // files of s_bad_voice that didn't check out: removed with the next write
static char s_bad_voice[16];

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    for (const uint8_t *b = p; n--; b++) h = (h ^ *b) * 16777619u;
    return h;
}
static uint32_t sum_of(const clip_t *c, const int16_t *pcm)
{
    return fnv(fnv(2166136261u, &c->num, sizeof(*c) - offsetof(clip_t, num)), pcm, (size_t)c->n * 2);
}
static void path_of(char *out, size_t n, const char *voice, int num) { snprintf(out, n, DIR_PATH "/%s_%d", voice, num); }

uint32_t voice_clip_mask(const char *voice)
{
    uint32_t have = 0;
    char p[64];
    struct stat st;
    if (!storage_ready() || stat(DIR_PATH, &st) != 0) return 0;
    for (int i = 0; i < VC_LINES; i++) {
        path_of(p, sizeof(p), voice, i);
        if (stat(p, &st) == 0) have |= 1u << i;
    }
    return !strcmp(voice, s_bad_voice) ? have & ~atomic_load(&s_bad) : have;
}

int voice_clip_choose(uint32_t have, int last, int before, uint32_t rnd)
{
    uint32_t left = have;
    if (last >= 0 && last < 32) left &= ~(1u << last);
    if (before >= 0 && before < 32) left &= ~(1u << before);
    if (!left) left = have;
    if (!left) return -1;
    int k = rnd % __builtin_popcount(left), i = 0;
    for (;; i++) if ((left >> i & 1) && !k--) return i;
}

int voice_clip_load(const char *voice, int num, char *words, int wcap, int16_t **pcm)
{
    clip_t h;
    char p[64];
    struct stat st;
    int16_t *a = NULL;
    words[0] = 0;
    path_of(p, sizeof(p), voice, num);
    FILE *f = storage_ready() ? fopen(p, "rb") : NULL;
    if (!f) return 0;
    bool ok = fread(&h, 1, sizeof(h), f) == sizeof(h) && h.magic == MAGIC && h.num == num && h.n >= MIN_N && h.n <= VC_MAX_BYTES / 2 &&
              memchr(h.voice, 0, sizeof(h.voice)) && !strcmp(h.voice, voice) && memchr(h.words, 0, sizeof(h.words)) &&
              fstat(fileno(f), &st) == 0 && st.st_size == (off_t)(sizeof(h) + (size_t)h.n * 2);
    bool room = true;
    if (ok && pcm) {
        a = heap_caps_malloc((size_t)h.n * 2, MALLOC_CAP_SPIRAM);
        room = a != NULL;
        ok = room && fread(a, 2, h.n, f) == (size_t)h.n && h.sum == sum_of(&h, a);
    }
    const bool unread = ferror(f);        // the card, not the file
    fclose(f);
    if (ok) {
        snprintf(words, wcap, "%s", h.words);
        if (pcm) *pcm = a;
        return h.n;
    }
    heap_caps_free(a);
    if (room && !unread && (!atomic_load(&s_bad) || !strcmp(s_bad_voice, voice))) {
        snprintf(s_bad_voice, sizeof(s_bad_voice), "%s", voice);
        atomic_fetch_or(&s_bad, 1u << num);
    }
    use_log("voice clip %d: %s", num, !room ? "no memory for it" : unread ? "not read" : "broken, to be removed");
    return 0;
}

void voice_clip_keep(const char *voice, int num, const char *words, const int16_t *pcm, int n)
{
    const size_t bytes = sizeof(clip_t) + (size_t)(n > 0 ? n : 0) * 2;
    if (!pcm || num < 0 || num > VC_HELLO || n < MIN_N || n > VC_MAX_BYTES / 2 || strlen(voice) >= sizeof(((clip_t *)0)->voice) ||
        strlen(words) >= VC_WORDS || atomic_load(&s_held) || !storage_ready() || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < bytes + HOLD_FREE) return;
    clip_t *c = heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM), *none = NULL;
    if (!c) return;
    c->magic = MAGIC;
    c->num = num;
    c->n = n;
    strcpy(c->voice, voice);
    strcpy(c->words, words);
    memcpy(c->pcm, pcm, (size_t)n * 2);
    c->sum = sum_of(c, c->pcm);
    if (!atomic_compare_exchange_strong(&s_held, &none, c)) heap_caps_free(c);
}

static bool save(const clip_t *c)          // whole or not at all; a talk that begins ends it
{
    char p[64];
    const size_t all = sizeof(*c) + (size_t)c->n * 2;
    mkdir(DIR_PATH, 0777);
    FILE *f = fopen(PART_PATH, "wb");
    if (!f) return false;
    bool ok = true;
    for (size_t at = 0; ok && at < all; at += PIECE) {
        const size_t k = all - at < PIECE ? all - at : PIECE;
        ok = !talk_busy() && !live_busy() && fwrite((const char *)c + at, 1, k, f) == k;
    }
    if (fclose(f) != 0) ok = false;
    path_of(p, sizeof(p), c->voice, (int)c->num);
    if (ok) { unlink(p); ok = rename(PART_PATH, p) == 0; }
    return ok;
}

static void task(void *arg)
{
    (void)arg;
    char p[64];
    const unsigned bad = atomic_load(&s_bad);
    for (int i = 0; i <= VC_HELLO; i++) if (bad >> i & 1) { path_of(p, sizeof(p), s_bad_voice, i); unlink(p); }
    atomic_fetch_and(&s_bad, ~bad);
    clip_t *c = atomic_exchange(&s_held, NULL);
    if (c) {
        const bool ok = save(c);
        use_log("voice clip %d: %s, %u KB", (int)c->num, ok ? "kept on the card" : "not kept", (unsigned)((sizeof(*c) + (size_t)c->n * 2) / 1024));
        heap_caps_free(c);
    }
    chore_end();
    vTaskDeleteWithCaps(NULL);
}

void voice_clip_tick(void)
{
    static int64_t next;
    static bool was;
    const bool talk = live_busy(), began = talk && !was;
    was = talk;
    const int64_t ms = esp_timer_get_time() / 1000;
    if (ms < next && !began) return;
    next = ms + 1000;
    if (!atomic_load(&s_held) && !atomic_load(&s_bad)) return;
    if (talk) {                            // from before this talk, or memory is short: it comes another time
        if (began || heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < SHORT) heap_caps_free(atomic_exchange(&s_held, NULL));
        return;
    }
    if (!storage_ready() || !chore_begin()) return;
    if (xTaskCreateWithCaps(task, "voiceclip", 6144, NULL, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) chore_end();
}
