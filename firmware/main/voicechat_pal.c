// Voice chat (beta), v2: the record screen's live pal. See voicechat_pal.h.
#include "voicechat_pal.h"
#include "voicechat_logic.h"
#include "face_pal8.h"   // version 3 faces (27 Dec)
#include "sprites.h"
#include "storage.h"
#include "talk.h"
#include "use_log.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "misc/cache/instance/lv_image_cache.h"   // lv_image_cache_drop
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *TAG = "vchat";

#define S VCPAL_SIDE
#define PACKED_MAX ((size_t)S * 4 + (size_t)S * S * 2)
#define BOUNCE 4096   // internal RAM for card reads while streaming (a quarter of the home player's)

typedef struct __attribute__((packed)) {
    char magic[4];        // "VCPL"
    uint16_t side, frames, loop_ms, pad;
    uint32_t src_size, src_mtime;   // the listening.bin it was made from
} vcpl_hdr_t;

typedef struct __attribute__((packed)) {
    char magic[4];
    uint8_t version, format;
    uint16_t w, h, frames, loop_ms;
} pspr_hdr_t;

static volatile bool s_building, s_streaming, s_stop, s_cancel;
static char s_checked[16];   // the pal whose cache was found or made (or failed: not tried again)

bool vcpal_busy(void) { return s_building || s_streaming; }
bool vcpal_streaming(void) { return s_streaming && !s_stop; }

// A Wi-Fi pal swap is about to rename pal folders (sync.c): the cache maker stops and lets go of its
// files first (it starts again at rest, on the new files).
void vcpal_release(int timeout_ms)
{
    if (!s_building) return;
    s_cancel = true;
    for (int t = 0; s_building && t < timeout_ms; t += 10) vTaskDelay(pdMS_TO_TICKS(10));
    s_cancel = false;
}

static void paths(const char *pal, char *src, char *dst, size_t n)
{
    snprintf(src, n, STORAGE_ROOT "/puffs/sprites/%s/listening.bin", pal);
    struct stat st;
    if (stat(src, &st) != 0) snprintf(src, n, STORAGE_ROOT "/puffs/sprites/%s/idle.bin", pal);   // no listening row
    snprintf(dst, n, STORAGE_ROOT "/puffs/sprites/%s/vc250-listening.bin", pal);
}

static bool cache_ok(const char *src, const char *dst)
{
    struct stat st;
    if (stat(src, &st) != 0) return false;
    FILE *f = fopen(dst, "rb");
    if (!f) return false;
    vcpl_hdr_t h;
    bool ok = fread(&h, sizeof(h), 1, f) == 1 && !memcmp(h.magic, "VCPL", 4) && h.side == S && h.frames > 0 &&
              h.src_size == (uint32_t)st.st_size && h.src_mtime == (uint32_t)st.st_mtime;
    fclose(f);
    return ok;
}

static size_t read_all(int fd, void *dst, size_t n)
{
    size_t got = 0;
    ssize_t k;
    while (got < n && (k = read(fd, (uint8_t *)dst + got, n - got)) > 0) got += k;
    return got;
}

// ---------------------------------------------------------------- made once per pal
static void build_task(void *arg)
{
    char pal[16], src[96], dst[96], tmp[100];
    strlcpy(pal, (const char *)arg, sizeof(pal));
    paths(pal, src, dst, sizeof(src));
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    int64_t t0 = esp_timer_get_time();
    uint16_t *full = NULL, *out = NULL;
    uint8_t *stage = NULL, *packed = NULL;
    uint16_t *p8 = NULL, p8_rows = 0;   // a version 3 face's palettes (27 Dec, face_pal8.h)
    uint8_t p8_bands = 0;
    int fd = -1;
    FILE *fo = NULL;
    bool ok = false;
    pspr_hdr_t h;
    struct stat st;
    if (stat(src, &st) != 0 || (fd = open(src, O_RDONLY)) < 0) goto done;
    if (read_all(fd, &h, sizeof(h)) != sizeof(h) || memcmp(h.magic, "PSPR", 4) || !(((h.version == 1 || h.version == 2) && h.format == 0) || (h.version == 3 && h.format == 1)) || !h.w || !h.h || h.w > 466 || h.h > 466 || !h.frames)
        goto done;
    if (h.version == 3 && (!p8_head(fd, h.h, &p8_rows, &p8_bands) || !(p8 = heap_caps_malloc(P8_TABLE_BYTES(p8_bands), MALLOC_CAP_SPIRAM)) ||
                           !p8_tables(fd, p8_bands, p8)))
        goto done;
    size_t fb = (size_t)h.w * h.h * 2;
    full = heap_caps_malloc(fb, MALLOC_CAP_SPIRAM);
    stage = h.version >= 2 ? heap_caps_malloc(fb + (size_t)h.h * 4, MALLOC_CAP_SPIRAM) : NULL;
    out = heap_caps_malloc((size_t)S * S * 2, MALLOC_CAP_SPIRAM);
    packed = heap_caps_malloc(PACKED_MAX, MALLOC_CAP_SPIRAM);
    if (!full || !out || !packed || (h.version >= 2 && !stage)) {
        ESP_LOGW(TAG, "no PSRAM to make %s's moving pal: the still this time", pal);
        goto done;
    }
    if (!(fo = fopen(tmp, "wb"))) goto done;
    vcpl_hdr_t oh = { .magic = { 'V', 'C', 'P', 'L' }, .side = S, .frames = h.frames, .loop_ms = h.loop_ms,
                      .src_size = (uint32_t)st.st_size, .src_mtime = (uint32_t)st.st_mtime };
    if (fwrite(&oh, sizeof(oh), 1, fo) != 1) goto done;
    int side = h.w < h.h ? h.w : h.h;
    for (int i = 0; i < h.frames; i++) {
        if (talk_busy() || s_cancel) { ESP_LOGI(TAG, "moving pal for %s: %s, later", pal, s_cancel ? "the pals are changing" : "a turn started"); goto done; }
        if (h.version >= 2) {
            uint32_t len = 0;
            if (read_all(fd, &len, 4) != 4 || len > fb + (size_t)h.h * 4 || read_all(fd, stage, len) != len ||
                !(h.version == 3 ? p8_unpack_rows(stage, len, full, h.w, h.h, p8, p8_rows) : vc_unpack_rows(stage, len, full, h.w, h.h)))
                goto done;
        } else if (read_all(fd, full, fb) != fb) {
            goto done;
        }
        // a square from the bottom middle (the pals are busts on the bottom edge), as the still
        vc_downscale565(full + (size_t)(h.h - side) * h.w + (h.w - side) / 2, h.w, side, side, out, S, S);
        uint32_t n = (uint32_t)vc_pack_rows(out, S, S, packed);
        if (fwrite(&n, 4, 1, fo) != 1 || fwrite(packed, 1, n, fo) != n) goto done;
        vTaskDelay(1);   // the home pal and the UI first
    }
    ok = fclose(fo) == 0;
    fo = NULL;
    if (ok) {
        unlink(dst);
        ok = rename(tmp, dst) == 0;
    }
done:
    if (fo) fclose(fo);
    if (fd >= 0) close(fd);
    if (!ok) unlink(tmp);
    heap_caps_free(full);
    heap_caps_free(stage);
    heap_caps_free(p8);
    heap_caps_free(out);
    heap_caps_free(packed);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    if (ok) ESP_LOGI(TAG, "moving pal made for %s: %d frames in %.1f s", pal, h.frames, ms / 1000.0f);
    else if (!talk_busy()) ESP_LOGW(TAG, "moving pal for %s not made: the still", pal);
    if (!ok && (talk_busy() || s_cancel)) s_checked[0] = 0;   // interrupted: try again at rest
    s_building = false;
    vTaskDeleteWithCaps(NULL);
}

void vcpal_check(const char *pal)
{
    if (!pal || !*pal || s_building || s_streaming || !strcmp(pal, s_checked) || !storage_ready()) return;
    strlcpy(s_checked, pal, sizeof(s_checked));
    char src[96], dst[96];
    paths(pal, src, dst, sizeof(src));
    if (cache_ok(src, dst)) return;
    static char arg[16];
    strlcpy(arg, pal, sizeof(arg));
    s_building = true;
    if (xTaskCreateWithCaps(build_task, "vcpal", 4096, arg, 2, NULL, MALLOC_CAP_SPIRAM) != pdPASS) s_building = false;
}

// ---------------------------------------------------------------- streamed while you talk
static uint8_t *s_buf[2];
static lv_image_dsc_t s_dsc[2];
static volatile int s_ready = -1;   // a frame waiting in this buffer
static volatile int s_front = -1;   // the buffer on screen (the tick sets it, the stream reads it)
static uint32_t s_shown;
static int64_t s_t0;

static void play_task(void *arg)
{
    (void)arg;
    char src[96], dst[96];
    paths(sprites_pal(), src, dst, sizeof(src));
    uint8_t *stage = heap_caps_malloc(PACKED_MAX, MALLOC_CAP_SPIRAM);
    uint8_t *bounce = heap_caps_malloc(BOUNCE, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);   // optional
    int fd = open(dst, O_RDONLY);
    vcpl_hdr_t h;
    bool ok = stage && fd >= 0 && read_all(fd, &h, sizeof(h)) == sizeof(h) && !memcmp(h.magic, "VCPL", 4) && h.side == S &&
              h.frames > 0;
    int frame_ms = ok && h.loop_ms ? h.loop_ms / h.frames : 55;
    if (frame_ms < 16) frame_ms = 16;
    int i = 0;
    int64_t next = esp_timer_get_time() / 1000;
    while (ok && !s_stop) {
        if (i == h.frames) { lseek(fd, sizeof(h), SEEK_SET); i = 0; }
        uint32_t len = 0;
        if (read_all(fd, &len, 4) != 4 || len > PACKED_MAX) break;
        size_t got = 0;
        if (bounce) {   // through internal RAM: whole blocks per card read, not one sector at a time
            ssize_t k;
            while (got < len && (k = read(fd, bounce, len - got < BOUNCE ? len - got : BOUNCE)) > 0) {
                memcpy(stage + got, bounce, k);
                got += k;
            }
        } else {
            got = read_all(fd, stage, len);
        }
        if (got != len) break;
        i++;
        while (s_ready >= 0 && !s_stop) vTaskDelay(pdMS_TO_TICKS(4));   // the last one isn't shown yet
        int back = s_front == 0 ? 1 : 0;
        if (s_stop || !vc_unpack_rows(stage, len, (uint16_t *)s_buf[back], S, S)) break;
        int64_t now = esp_timer_get_time() / 1000;
        if (next > now) vTaskDelay(pdMS_TO_TICKS(next - now));
        next = (now > next + frame_ms ? now : next) + frame_ms;   // late: no catching up in a burst
        s_ready = back;
    }
    if (fd >= 0) close(fd);
    heap_caps_free(stage);
    heap_caps_free(bounce);
    heap_caps_free(s_buf[0]);
    heap_caps_free(s_buf[1]);
    s_buf[0] = s_buf[1] = NULL;
    s_streaming = false;
    vTaskDeleteWithCaps(NULL);
}

bool vcpal_start(void)
{
    if (s_streaming || s_building || !sprites_active() || strcmp(sprites_pal(), s_checked)) return false;
    char src[96], dst[96];
    paths(sprites_pal(), src, dst, sizeof(src));
    if (!cache_ok(src, dst)) return false;
    for (int b = 0; b < 2; b++) {
        s_buf[b] = heap_caps_calloc(1, (size_t)S * S * 2, MALLOC_CAP_SPIRAM);
        s_dsc[b] = (lv_image_dsc_t){
            .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = S, .h = S, .stride = S * 2 },
            .data_size = S * S * 2,
            .data = s_buf[b],
        };
    }
    if (!s_buf[0] || !s_buf[1]) {
        heap_caps_free(s_buf[0]);
        heap_caps_free(s_buf[1]);
        s_buf[0] = s_buf[1] = NULL;
        return false;
    }
    s_ready = -1;
    s_front = -1;
    s_stop = false;
    s_shown = 0;
    s_t0 = esp_timer_get_time() / 1000;
    s_streaming = true;
    if (xTaskCreateWithCaps(play_task, "vcplay", 4096, NULL, 4, NULL, MALLOC_CAP_SPIRAM) != pdPASS) {
        heap_caps_free(s_buf[0]);
        heap_caps_free(s_buf[1]);
        s_buf[0] = s_buf[1] = NULL;
        s_streaming = false;
        return false;
    }
    return true;
}

const lv_image_dsc_t *vcpal_frame(void)
{
    int r = s_ready;
    if (!s_streaming || s_stop || r < 0) return NULL;
    lv_image_cache_drop(&s_dsc[r]);
    s_front = r;
    s_ready = -1;
    s_shown++;
    return &s_dsc[r];
}

void vcpal_stop(void)
{
    if (!s_streaming || s_stop) return;
    s_stop = true;   // the task frees the buffers (the caller has the still on screen again)
    int ms = (int)(esp_timer_get_time() / 1000 - s_t0);
    if (ms >= 200) {
        float fps = s_shown * 1000.0f / ms;
        ESP_LOGI(TAG, "vpal: %.0f fps (%u pal frames in %.1f s)", fps, (unsigned)s_shown, ms / 1000.0f);
        use_log("vpal: %.0f fps (%u pal frames in %.1f s)", fps, (unsigned)s_shown, ms / 1000.0f);   // battery.log
    }
}
