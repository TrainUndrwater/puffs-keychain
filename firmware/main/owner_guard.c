#include "owner_guard.h"
#include <string.h>
#include <stdio.h>
#include "esp_timer.h"
#include "ui_fps.h"
#include "use_log.h"

static volatile int64_t s_at;   // ms
static char s_what[16];
static int64_t s_said;          // the owner moment last refused for (said once each)
static int64_t ms(void) { return esp_timer_get_time() / 1000; }

bool owner_guard_logic(int64_t now, int64_t last_owner, int64_t last_touch)
{
    int64_t t = last_owner > last_touch ? last_owner : last_touch;
    return t > 0 && now - t < OWNER_GUARD_MS;
}
void owner_mark(const char *what)
{
    s_at = ms();
    snprintf(s_what, sizeof(s_what), "%s", what ? what : "?");
}
int64_t owner_last_ms(const char **what)
{
    int64_t touch = ui_fps_real_press_at() / 1000;   // (us)
    if (what) *what = s_at > touch ? s_what : "touch";
    return s_at > touch ? s_at : touch;
}
bool owner_guard_refuse(const char *step)
{
    int64_t touch = ui_fps_real_press_at() / 1000;   // (us)
    int64_t now = ms();
    if (!owner_guard_logic(now, s_at, touch)) return false;
    int64_t t = s_at > touch ? s_at : touch;
    if (t != s_said) {
        s_said = t;
        use_log("remote: refused \"%.24s\" and the rest for 2 min (the owner: %s %d s ago)", step ? step : "?",
                s_at > touch ? s_what : "touch", (int)((now - t) / 1000));
    }
    return true;
}
