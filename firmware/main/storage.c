// storage.c: microSD card: mounting, folders, file names.
// (the header, storage.h, describes how it is used)
#include "storage.h"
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

    // Leftover .part files mean we lost power mid-recording. Keep the audio:
    // the WAV header will have a zero length, but the companion repairs that.
    DIR *d = opendir(STORAGE_INBOX);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            size_t n = strlen(e->d_name);
            if (n > 5 && strcmp(e->d_name + n - 5, ".part") == 0) {
                char from[300], to[300];
                snprintf(from, sizeof(from), "%s/%s", STORAGE_INBOX, e->d_name);
                snprintf(to, sizeof(to), "%s/%.*s", STORAGE_INBOX, (int)(n - 5), e->d_name);
                ESP_LOGW(TAG, "recovering %s", e->d_name);
                rename(from, to);
            }
        }
        closedir(d);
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
        if (n > 4 && strcasecmp(e->d_name + n - 4, ".wav") == 0) count++;
    }
    closedir(d);
    return count;
}

void storage_event(const char *fmt, ...)
{
    char line[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    ESP_LOGI("event", "%s", line);
    if (!s_ready) return;
    const char *path = STORAGE_ROOT "/puffs/events.log";
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > 256 * 1024) {   // keep it small: one old copy
        unlink(STORAGE_ROOT "/puffs/events.old");
        rename(path, STORAGE_ROOT "/puffs/events.old");
    }
    FILE *f = fopen(path, "a");
    if (!f) return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year > 120) fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    fprintf(f, "+%llds %s\n", (long long)(esp_timer_get_time() / 1000000), line);
    fclose(f);
}

void storage_append(const char *name, const char *text)
{
    if (!s_ready || !text || !*text) return;
    char path[96], old[100];
    snprintf(path, sizeof(path), STORAGE_ROOT "/puffs/%s", name);
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > 512 * 1024) {
        snprintf(old, sizeof(old), "%s.old", path);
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
    EXT_RAM_BSS_ATTR static char ring[MAXN][W];   // PSRAM: internal RAM is for Wi-Fi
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
}

// Every line of events.old and events.log holding `what` onto the serial log (at boot: every
// freeze restart on record, to see when they began; 13 Dec). At most `max`, the latest kept.
void storage_events_grep(const char *what, int max)
{
    if (!s_ready || !what || max <= 0) return;
    enum { W = 160, MAXN = 48 };
    if (max > MAXN) max = MAXN;
    EXT_RAM_BSS_ATTR static char ring[MAXN][W];   // PSRAM: internal RAM is for Wi-Fi
    EXT_RAM_BSS_ATTR static char line[W];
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
}
