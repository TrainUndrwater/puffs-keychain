#include "music_log.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "use_log.h"

#define AGAIN_MS (10 * 60 * 1000)
#define MOST 20      // in AGAIN_MS, whatever they say
#define KEYS 24      // more than MOST: one still inside its 10 minutes is never pushed out
typedef struct { uint32_t key; int64_t at; unsigned held; } said_t;
static EXT_RAM_BSS_ATTR said_t s_said[KEYS];
static int64_t s_since;
static int s_n;
static unsigned s_over;   // held by MOST
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

void music_log(const char *fmt, ...)
{
    char b[112];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    ESP_LOGW("music", "%s", b);
    uint32_t key = 2166136261u;
    for (const char *p = b; *p && *p != ','; p++) key = (key ^ (uint8_t)*p) * 16777619u;
    int64_t now = esp_timer_get_time() / 1000 + 1;   // never 0: that's a free place
    bool say = false;
    unsigned held = 0, over = 0;
    portENTER_CRITICAL(&s_mux);
    if (!s_since || now - s_since >= AGAIN_MS) { s_since = now; s_n = 0; }
    said_t *e = NULL, *old = &s_said[0];
    for (int i = 0; i < KEYS; i++) {
        if (s_said[i].at && s_said[i].key == key) e = &s_said[i];
        if (s_said[i].at < old->at) old = &s_said[i];
    }
    if (e && now - e->at < AGAIN_MS) e->held++;
    else if (s_n >= MOST) s_over++;
    else {
        if (!e) { e = old; e->key = key; e->held = 0; }
        held = e->held;
        over = s_over;
        e->held = s_over = 0;
        e->at = now;
        s_n++;
        say = true;
    }
    portEXIT_CRITICAL(&s_mux);
    if (!say) return;
    char more[40] = "";
    int k = held ? snprintf(more, sizeof(more), " (+%u alike)", held) : 0;
    if (over) snprintf(more + k, sizeof(more) - (size_t)k, " (+%u others)", over);
    use_log("music: %s%s", b, more);
}
