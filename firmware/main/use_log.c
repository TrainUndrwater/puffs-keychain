#include "use_log.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "ui_fps.h"   // ui_fps_real_press_at

// 24, not 8 (22 Dec 11:21 AM: a Mac-off call ended as the camera player opened; eight lines in that second filled it
// and the call's "live mem", "live call" and "live end" were lost). In PSRAM: the lines are only copied, under the lock
#define N 40   // (29 Dec: 24 filled as a call ended into Music, and the slide's own fps line was lost)
// ...and a call's own few lines (use_log_keep) have 16 more that only they may fill: 28 Dec 8:44, a call ended as a clip
// opened over it, and 7 lines of that second were lost
#define KEEP 16
#define ALL (N + KEEP)
#define W 160   // a voice note's line runs to ~125
static EXT_RAM_BSS_ATTR char s_line[ALL][W];
static int s_head, s_count;
static unsigned s_dropped;   // lines lost since the last one taken: said in the log once there's room
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static volatile int64_t s_test_at;   // us
void use_log_test(void) { s_test_at = esp_timer_get_time(); }
int64_t use_log_test_ms(void) { return s_test_at / 1000; }
static bool testing(void)
{
    const int64_t t = s_test_at;
    return t && esp_timer_get_time() - t < USE_LOG_TEST_MS * 1000LL && ui_fps_real_press_at() < t;
}

static void add(const char *fmt, va_list ap, int most)
{
    char b[W];
    vsnprintf(b, sizeof(b), fmt, ap);
    if (testing()) {   // (a full line gives up its last letters)
        size_t n = strlen(b);
        snprintf(b + (n > W - 4 ? W - 4 : n), 4, " #t");
    }
    portENTER_CRITICAL(&s_mux);
    if (s_count < most) {
        memcpy(s_line[(s_head + s_count) % ALL], b, W);
        s_count++;
    } else {
        s_dropped++;
    }
    portEXIT_CRITICAL(&s_mux);
}
void use_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    add(fmt, ap, N);
    va_end(ap);
}
void use_log_keep(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    add(fmt, ap, ALL);
    va_end(ap);
}

bool use_log_take(char *out, size_t n)
{
    char b[W];
    bool got = false;
    unsigned lost = 0;
    portENTER_CRITICAL(&s_mux);
    if (s_count) {
        memcpy(b, s_line[s_head], W);
        s_head = (s_head + 1) % ALL;
        s_count--;
        got = true;
    } else if (s_dropped) {   // all taken: how many didn't fit
        lost = s_dropped;
        s_dropped = 0;
    }
    portEXIT_CRITICAL(&s_mux);
    if (got) snprintf(out, n, "%s", b);
    else if (lost) snprintf(out, n, "use log: %u lines dropped (full)", lost);
    return got || lost;
}
