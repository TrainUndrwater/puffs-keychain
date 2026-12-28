// ui_touch_tick.c: see ui_touch_tick.h
#include "ui_touch_tick.h"

#define TT_MAX 8
static lv_timer_t *s_t[TT_MAX];
static bool s_off[TT_MAX];   // paused by ui_touch_tick_idle
static int s_n;
static bool s_hooked;   // the pointer's press resumes them; until it's there they never pause

static lv_indev_read_cb_t s_real_read;
// the pointer's own read, wrapped (as ui_fps.c and test.c do): a finger down resumes them, whatever it lands on. LVGL's
// PRESSED event isn't enough: it is sent only for an enabled object, so a press on a disabled one or none would leave
// the pull down asleep
void ui_touch_tick_wake(void)
{
    for (int i = 0; i < s_n; i++) if (s_t[i] && s_off[i]) { s_off[i] = false; lv_timer_resume(s_t[i]); lv_timer_ready(s_t[i]); }
}
static void read_cb(lv_indev_t *in, lv_indev_data_t *d)
{
    if (s_real_read) s_real_read(in, d);
    if (d->state == LV_INDEV_STATE_PRESSED) ui_touch_tick_wake();
}
static void hook(void)
{
    if (s_hooked) return;
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) {
            s_real_read = lv_indev_get_read_cb(in);
            lv_indev_set_read_cb(in, read_cb);
            s_hooked = true;
            return;
        }
}
lv_timer_t *ui_touch_tick_create(lv_timer_cb_t cb, void *user_data)
{
    lv_timer_t *t = lv_timer_create(cb, 10, user_data);
    if (t && s_n < TT_MAX) s_t[s_n++] = t;
    else return t;   // past TT_MAX: an ordinary timer, never paused
    hook();
    return t;
}
void ui_touch_tick_idle(lv_timer_t *t)
{
    hook();
    if (!s_hooked) return;
    for (int i = 0; i < s_n; i++)
        if (s_t[i] == t) {
            // a finger down now with the press already past (it landed between ticks): stay on
            lv_indev_t *in = lv_indev_get_next(NULL);
            while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
            if (in && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return;
            lv_timer_pause(t);
            s_off[i] = true;
            return;
        }
}
unsigned ui_touch_tick_running(void)
{
    unsigned n = 0;
    for (int i = 0; i < s_n; i++) if (s_t[i] && !s_off[i]) n++;
    return n;
}
