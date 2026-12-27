#include "use_log.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"

// 24, not 8 (22 Dec 11:21 AM: a Mac-off call ended as the camera player opened; eight lines in that second filled it
// and the call's "live mem", "live call" and "live end" were lost). In PSRAM: the lines are only copied, under the lock
#define N 24
#define W 160   // a voice note's line runs to ~125
static EXT_RAM_BSS_ATTR char s_line[N][W];
static int s_head, s_count;
static unsigned s_dropped;   // lines lost since the last one taken: said in the log once there's room
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void use_log(const char *fmt, ...)
{
    char b[W];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    portENTER_CRITICAL(&s_mux);
    if (s_count < N) {
        memcpy(s_line[(s_head + s_count) % N], b, W);
        s_count++;
    } else {
        s_dropped++;
    }
    portEXIT_CRITICAL(&s_mux);
}

bool use_log_take(char *out, size_t n)
{
    char b[W];
    bool got = false;
    unsigned lost = 0;
    portENTER_CRITICAL(&s_mux);
    if (s_count) {
        memcpy(b, s_line[s_head], W);
        s_head = (s_head + 1) % N;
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
