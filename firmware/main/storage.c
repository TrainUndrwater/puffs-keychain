// storage.c: microSD card: mounting, folders, file names.
// (the header, storage.h, describes how it is used)
#include "storage.h"
#include "use_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/message_buffer.h"
#include "esp_heap_caps.h"
#define WQ_BYTES (16 * 1024)   // the card log queue (storage_event, storage_append): see writer_task
static MessageBufferHandle_t s_wq;
static void writer_task(void *arg);
#include "esp_attr.h"
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include "esp_timer.h"
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include "bsp/esp-bsp.h"
#include "esp_vfs_fat.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "wallclock.h"
#include "vnotes.h"

static const char *TAG = "storage";
static bool s_ready;
static uint32_t s_boot_id;
static uint32_t s_seq;

static void mkdir_p(const char *path)
{
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0775);
            *p = '/';
        }
    }
    mkdir(tmp, 0775);
}

static void load_boot_id(void)
{
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u32(h, "boot_id", &s_boot_id);
        s_boot_id++;
        nvs_set_u32(h, "boot_id", s_boot_id);
        nvs_commit(h);
        nvs_close(h);
    }
}

esp_err_t storage_init(void)
{
    load_boot_id();
    esp_err_t err = bsp_sdcard_mount();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "microSD mount failed (%s). Is a FAT32 card inserted?", esp_err_to_name(err));
        s_ready = false;
        return err;
    }
    mkdir_p(STORAGE_INBOX);
    if (!s_wq && (s_wq = xMessageBufferCreateWithCaps(WQ_BYTES, MALLOC_CAP_SPIRAM)) != NULL &&
        xTaskCreatePinnedToCoreWithCaps(writer_task, "sdlog", 4096, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        vMessageBufferDeleteWithCaps(s_wq);
        s_wq = NULL;   // then each line is written by its caller, as before
    }

    // Leftover .part files mean we lost power mid-recording. Keep the audio:
    // the WAV header will have a zero length, but the companion repairs that.
    // FAT keeps a deleted file's place in its folder: empty, but thousands once lay in it (23 Dec: 3,766), so each look through it
    // held the card for up to half a second, the face's frames too (30 Dec, a camera alert at 9.6 fps). Made new, once, while nothing records
    DIR *d = opendir(STORAGE_INBOX);
    int held = 0;
    const int64_t look = esp_timer_get_time();
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            held++;
            size_t n = strlen(e->d_name);
            if (n > 5 && strcmp(e->d_name + n - 5, ".part") == 0) {
                char from[300], to[300];
                snprintf(from, sizeof(from), "%s/%s", STORAGE_INBOX, e->d_name);
                snprintf(to, sizeof(to), "%s/%.*s", STORAGE_INBOX, (int)(n - 5), e->d_name);
                ESP_LOGW(TAG, "recovering %s", e->d_name);
                struct stat st;
                long bytes = stat(from, &st) == 0 ? (long)st.st_size : 0;
                bool kept = rename(from, to) == 0;
                vnotes_recovered(to + sizeof(STORAGE_INBOX), bytes, kept);   // a voice note cut off by a restart gets its line
            }
        }
        closedir(d);
        const int ms = (int)((esp_timer_get_time() - look) / 1000);
        if (!held && ms > 50) {
            const bool gone = rmdir(STORAGE_INBOX) == 0;   // (FAT refuses one that holds anything)
            mkdir_p(STORAGE_INBOX);
            use_log("card: the empty inbox took %d ms to look through: %s", ms, gone ? "made new" : "kept");
        }
    }
    // One time (owner, 9 Dec: "nuke those old files"): the recordings that were
    // waiting for the Mac are deleted, once. Nothing else on the card is touched.
    {
        uint8_t done = 0;
        nvs_handle_t h;
        if (nvs_open("puffs", NVS_READWRITE, &h) == ESP_OK) {
            nvs_get_u8(h, "purge1", &done);
            if (!done) {
                int gone = 0;
                DIR *pd = opendir(STORAGE_INBOX);
                if (pd) {
                    struct dirent *e;
                    char path[300];
                    while ((e = readdir(pd)) != NULL) {
                        size_t n = strlen(e->d_name);
                        bool wav = n > 4 && strcasecmp(e->d_name + n - 4, ".wav") == 0;
                        if (!wav) continue;
                        snprintf(path, sizeof(path), "%s/%s", STORAGE_INBOX, e->d_name);
                        if (unlink(path) == 0) gone++;
                    }
                    closedir(pd);
                }
                ESP_LOGW(TAG, "one-time clear: deleted %d old recordings waiting for the Mac", gone);
                nvs_set_u8(h, "purge1", 1);
                nvs_commit(h);
            }
            nvs_close(h);
        }
    }
    s_ready = true;
    ESP_LOGI(TAG, "microSD ready: %llu MB free of %llu MB",
             storage_free_bytes() >> 20, storage_total_bytes() >> 20);
    return ESP_OK;
}

bool storage_ready(void) { return s_ready; }

uint64_t storage_free_bytes(void)
{
    uint64_t total = 0, free_b = 0;
    if (!s_ready || esp_vfs_fat_info(STORAGE_ROOT, &total, &free_b) != ESP_OK) return 0;
    return free_b;
}

uint64_t storage_total_bytes(void)
{
    uint64_t total = 0, free_b = 0;
    if (!s_ready || esp_vfs_fat_info(STORAGE_ROOT, &total, &free_b) != ESP_OK) return 0;
    return total;
}

void storage_new_name(char *out, size_t len, const char *kind)
{
    s_seq++;
    if (wallclock_valid()) {
        time_t now = time(NULL);
        struct tm t;
        gmtime_r(&now, &t);
        snprintf(out, len, "%s/%04d%02d%02dT%02d%02d%02dZ_%s.wav", STORAGE_INBOX,
                 t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                 t.tm_hour, t.tm_min, t.tm_sec, kind);
    } else {
        // No clock yet: boot number + sequence. The companion falls back to
        // the time it collected the file.
        snprintf(out, len, "%s/boot%05lu-%04lu_%s.wav", STORAGE_INBOX,
                 (unsigned long)s_boot_id, (unsigned long)s_seq, kind);
    }
}

int storage_count_inbox(void)
{
    if (!s_ready) return 0;
    int count = 0;
    DIR *d = opendir(STORAGE_INBOX);
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t n = strlen(e->d_name);
        if (n > 4 && strcasecmp(e->d_name + n - 4, ".wav") == 0 && ++count >= STORAGE_INBOX_COUNT_MAX) break;
    }
    closedir(d);
    return count;
}

// The log lines go to the card from a writer task of its own, never from the caller (23 Dec 12:05 PM: the main loop
// waited on the card behind the face player and the freeze check restarted Puffs). Each message: the file's name,
// a 0, the text. Full queue: the line is dropped and counted, the caller never waits.
static volatile uint32_t s_wq_dropped;
static volatile bool s_wq_busy;
static void append_now(const char *name, const char *text, size_t cap);
static void writer_task(void *arg)
{
    char *m = heap_caps_malloc(WQ_BYTES, MALLOC_CAP_SPIRAM);
    for (;;) {
        size_t n = xMessageBufferReceive(s_wq, m, WQ_BYTES - 1, portMAX_DELAY);
        if (!n) continue;
        s_wq_busy = true;
        m[n] = 0;
        size_t k = strlen(m);
        if (k < n) append_now(m, m + k + 1, !strcmp(m, "events.log") ? 256 * 1024 : 512 * 1024);
        s_wq_busy = false;
    }
}
static bool queue_append(const char *name, const char *text)
{
    if (!s_wq) return false;
    size_t a = strlen(name), b = strlen(text);
    if (a + 1 + b > WQ_BYTES - 64) return false;
    char *m = heap_caps_malloc(a + 1 + b, MALLOC_CAP_SPIRAM);
    if (!m) return false;
    memcpy(m, name, a + 1);
    memcpy(m + a + 1, text, b);
    if (xMessageBufferSend(s_wq, m, a + 1 + b, 0) == 0) s_wq_dropped++;
    free(m);
    return true;
}
bool storage_drain(int ms)
{
    for (int t = 0; s_wq && (!xMessageBufferIsEmpty(s_wq) || s_wq_busy); t += 20) {
        if (t >= ms) return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}
uint32_t storage_dropped(void) { return s_wq_dropped; }

void storage_event(const char *fmt, ...)
{
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    ESP_LOGI("event", "%s", line);
    if (!s_ready) return;
    char out[240];
    int k = 0;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year > 120) k = snprintf(out, sizeof(out), "%04d-%02d-%02d %02d:%02d:%02d ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    snprintf(out + k, sizeof(out) - k, "+%llds %s\n", (long long)(esp_timer_get_time() / 1000000), line);
    if (!queue_append("events.log", out)) append_now("events.log", out, 256 * 1024);
}

void storage_append(const char *name, const char *text)
{
    if (!s_ready || !text || !*text) return;
    if (!queue_append(name, text)) append_now(name, text, 512 * 1024);
}

static void append_now(const char *name, const char *text, size_t cap)
{
    char path[96], old[100];
    snprintf(path, sizeof(path), STORAGE_ROOT "/puffs/%s", name);
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > (off_t)cap) {   // one old copy: events.log -> events.old (as before), others .old
        if (!strcmp(name, "events.log")) snprintf(old, sizeof(old), STORAGE_ROOT "/puffs/events.old");
        else snprintf(old, sizeof(old), "%s.old", path);
        unlink(old);
        rename(path, old);
    }
    FILE *f = fopen(path, "a");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

// The last n lines of events.log onto the serial log (at boot: why the last run ended, with no
// Wi-Fi needed to read it; crashes on battery, 13 Dec)
void storage_events_tail(int n)
{
    if (!s_ready || n <= 0) return;
    FILE *f = fopen(STORAGE_ROOT "/puffs/events.log", "r");
    if (!f) return;
    enum { W = 160, MAXN = 32 };
    if (n > MAXN) n = MAXN;
    // PSRAM (internal RAM is for Wi-Fi), only while it's read (27 Dec memory batch: 5 KB of BSS kept for a boot read)
    char (*ring)[W] = heap_caps_malloc((size_t)n * W, MALLOC_CAP_SPIRAM);
    if (!ring) { fclose(f); return; }
    int count = 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, size > 16384 ? size - 16384 : 0, SEEK_SET);   // the tail only: the file runs to 256 KB
    if (size > 16384) { int c; while ((c = fgetc(f)) != EOF && c != '\n') {} }   // skip a cut line
    while (fgets(ring[count % n], W, f)) {
        size_t l = strlen(ring[count % n]);
        if (l && ring[count % n][l - 1] == '\n') ring[count % n][l - 1] = 0;
        else { int c; while ((c = fgetc(f)) != EOF && c != '\n') {} }   // a long line: the rest is dropped
        count++;
    }
    fclose(f);
    int first = count > n ? count - n : 0;
    for (int i = first; i < count; i++) ESP_LOGI("event", "earlier: %s", ring[i % n]);
    heap_caps_free(ring);
}

// Every line of events.old and events.log holding `what` onto the serial log (at boot: every
// freeze restart on record, to see when they began; 13 Dec). At most `max`, the latest kept.
void storage_events_grep(const char *what, int max)
{
    if (!s_ready || !what || max <= 0) return;
    enum { W = 160, MAXN = 48 };
    if (max > MAXN) max = MAXN;
    // PSRAM (internal RAM is for Wi-Fi), only while it's read (27 Dec memory batch: 8 KB of BSS kept for a boot read)
    char (*ring)[W] = heap_caps_malloc((size_t)(max + 1) * W, MALLOC_CAP_SPIRAM);
    if (!ring) return;
    char *line = ring[max];
    int count = 0;
    const char *paths[] = { STORAGE_ROOT "/puffs/events.old", STORAGE_ROOT "/puffs/events.log" };
    for (int p = 0; p < 2; p++) {
        FILE *f = fopen(paths[p], "r");
        if (!f) continue;
        while (fgets(line, W, f)) {
            size_t l = strlen(line);
            if (l && line[l - 1] == '\n') line[l - 1] = 0;
            else { int c; while ((c = fgetc(f)) != EOF && c != '\n') {} }
            if (strstr(line, what)) strlcpy(ring[count++ % max], line, W);
        }
        fclose(f);
    }
    ESP_LOGI("event", "on record: %d lines with \"%s\"%s", count, what, count > max ? " (the latest shown)" : "");
    int first = count > max ? count - max : 0;
    for (int i = first; i < count; i++) ESP_LOGI("event", "on record: %s", ring[i % max]);
    heap_caps_free(ring);
}
