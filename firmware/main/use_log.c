#include "use_log.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"

#define N 8   // a live call ends with three lines at once
#define W 112
static char s_line[N][W];
static int s_head, s_count;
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
    }
    portEXIT_CRITICAL(&s_mux);
}

bool use_log_take(char *out, size_t n)
{
    char b[W];
    bool got = false;
    portENTER_CRITICAL(&s_mux);
    if (s_count) {
        memcpy(b, s_line[s_head], W);
        s_head = (s_head + 1) % N;
        s_count--;
        got = true;
    }
    portEXIT_CRITICAL(&s_mux);
    if (got) snprintf(out, n, "%s", b);
    return got;
}
