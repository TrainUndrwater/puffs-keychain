// Internal RAM's low point, explained (iram_trip.h). Once a boot, when the lowest free internal RAM goes under
// IRAM_TRIP_KB, the use log gets what was running then: the subsystems that take internal RAM, and every task's least
// stack left, internal stacks first (those are internal RAM too). Once an hour the internal stacks alone, to size them
// from measurement. Each line stays under the use log's 112 characters.
#include "iram_trip.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "audio.h"
#include "camplay.h"
#include "draw.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "haptic.h"
#include "iram_logic.h"
#include "jpeg_mem.h"
#include "live.h"
#include "sprites.h"
#include "talk.h"
#include "use_log.h"

#define STACKS_EVERY_MS (60 * 60 * 1000)
#define STACKS_FIRST_MS (10 * 60 * 1000)

static atomic_bool s_fired;
static int64_t s_stacks_at = STACKS_FIRST_MS - STACKS_EVERY_MS;

// the tasks' least stack left, in as many lines as it takes; internal: only the ones whose stack is internal RAM
static void stack_lines(const char *head, bool internal_only)
{
#if CONFIG_FREERTOS_USE_TRACE_FACILITY
    UBaseType_t cap = uxTaskGetNumberOfTasks() + 4;
    TaskStatus_t *ts = heap_caps_malloc(cap * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
    if (!ts) return;
    UBaseType_t n = uxTaskGetSystemState(ts, cap, NULL);
    char line[IRAM_LINE];
    for (int pass = 0; pass < (internal_only ? 1 : 2); pass++) {   // internal stacks, then PSRAM ones
        bool want_in = pass == 0;
        int len = snprintf(line, sizeof(line), "%s %s:", head, want_in ? "internal" : "psram");
        bool any = false;
        for (UBaseType_t i = 0; i < n; i++) {
            if ((bool)esp_ptr_internal(ts[i].pxStackBase) != want_in) continue;
            int k = iram_pack(line, len, ts[i].pcTaskName, (unsigned)ts[i].usStackHighWaterMark);
            if (k < 0) {   // full: this line out, the task starts the next
                use_log("%s", line);
                len = snprintf(line, sizeof(line), "%s %s:", head, want_in ? "internal" : "psram");
                k = iram_pack(line, len, ts[i].pcTaskName, (unsigned)ts[i].usStackHighWaterMark);
            }
            if (k > 0) len = k;
            any = true;
        }
        if (any) use_log("%s", line);
    }
    heap_caps_free(ts);
#endif
}

static void trip(size_t low)
{
    use_log("iram low %u KB (now %u, blk %u): live %d%s draw %d clip %d pal %s talk %d",
            (unsigned)(low / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024), live_busy(), live_solo() ? " solo" : "",
            draw_busy(), camplay_busy(), sprites_frames_released() ? "freed" : "on", talk_busy());
    use_log("iram low: mic %d amp %d note %d, jpeg %u B, pal read buf %u B, rec buf %u B, psram %u KB blk %u",
            audio_mic_on(), audio_amp_on(), audio_note_active(), jpeg_mem_internal(), sprites_bounce_internal(),
            audio_filebuf_internal(), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    stack_lines("iram low stacks", false);
}

// The once-a-boot trip comes at the first poll under 12 KB, long after the dip (low 8, now 37), so
// it can't name what took the RAM. Each new low under 16 KB, 1 KB or more under the last one said, gets a line with
// what was on at that poll: at most ~8 a boot, and the dips line up with what was running.
#define IRAM_NEWLOW_KB 16
static size_t s_low_said = (size_t)-1;
static void new_low(size_t low)
{
    if (low >= IRAM_NEWLOW_KB * 1024 || low + 1024 > s_low_said) return;
    s_low_said = low;
    use_log("iram low+ %u B (now %uK blk %uK): live%d draw%d clip%d pal %s talk%d mic%d amp%d jpeg%u rd%u",
            (unsigned)low, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
            (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024), live_busy(), draw_busy(),
            camplay_busy(), sprites_frames_released() ? "freed" : "on", talk_busy(), audio_mic_on(), audio_amp_on(),
            jpeg_mem_internal(), sprites_bounce_internal());
}

void iram_trip_poll(void)
{
    size_t low = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    new_low(low);
    if (iram_trip_due(low, atomic_load(&s_fired)) && !atomic_exchange(&s_fired, true)) trip(low);
}

void iram_stacks_poll(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    if (now - s_stacks_at < STACKS_EVERY_MS) return;
    s_stacks_at = now;
    stack_lines("stacks left", true);
    // the haptic task's stack moved to PSRAM (28 Dec): still said hourly, with its worst buzz start
    int hl = haptic_stack_left();
    if (hl >= 0) use_log("stacks left psram: haptic %d, start worst %u us", hl, (unsigned)haptic_start_worst_us());
}
