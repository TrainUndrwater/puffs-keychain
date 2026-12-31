#include "touch_note.h"
#include "touch_note_logic.h"
#include "esp_lcd_panel_io.h"
#include "esp_timer.h"
#include "motion.h"
#include "use_log.h"

static uint8_t s_size, s_points;
static tn_t s_t;
static volatile bool s_woke;

// the touch driver's own read, looked at on its way (CMakeLists: --wrap). Everything else passes untouched
esp_err_t __real_esp_lcd_panel_io_rx_param(esp_lcd_panel_io_handle_t io, int cmd, void *param, size_t n);
esp_err_t __wrap_esp_lcd_panel_io_rx_param(esp_lcd_panel_io_handle_t io, int cmd, void *param, size_t n)
{
    esp_err_t e = __real_esp_lcd_panel_io_rx_param(io, cmd, param, n);
    if (e == ESP_OK && cmd == -1) tn_report(param, n, &s_size, &s_points);
    return e;
}

void touch_note_woke(void) { s_woke = true; }
int touch_note_case(void) { return s_t.down && !s_t.made_up ? s_t.mg : -1; }
void touch_note_home(int what) { tn_home(&s_t, what); }
void touch_note_read(bool down, int x, int y, bool made_up)
{
    int64_t now = esp_timer_get_time();
    if (s_woke) { s_woke = false; s_t.woke = now; }
    bool was = s_t.down;
    if (!down && !was) return;
    tn_read(&s_t, down, x, y, made_up ? 0 : s_size, made_up ? 0 : s_points, made_up, now);
    int16_t mg[3];
    if (tn_look(&s_t, now) && motion_accel_mg(mg)) tn_moved(&s_t, mg);
    char l[240];
    int what = s_t.what;
    if (!down && tn_line(&s_t, now, l, sizeof(l)) > 0) {   // (a hold's stays when the log overflows: 29 Dec 5:14 PM's was lost)
        if (what >= TN_ALMOST) use_log_keep("%s", l);
        else use_log("%s", l);
    }
}
