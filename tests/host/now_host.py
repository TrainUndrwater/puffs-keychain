"""The Now page itself on the Mac (30 Dec): now.c, its scroll, bars, pictures, brightness and the sheet's pull as they are in the
firmware, on real LVGL, with a finger. What isn't its own (music, weather's icon, the calendar) is stubbed; nothing leaves the Mac."""
import re
import subprocess
import tempfile
from pathlib import Path

import lvgl_host as H

FW = H.FW
OWN = "now now_logic now_pic now_scroll now_bars ui_shot ui_drag drag_logic gesture_physics ui_sheet_pull ui_touch_tick ui_grow ui_grow_logic ui_press ui_drain event_logic ui_status_logic".split()
STUBS = {
    "sdkconfig.h": "#pragma once\n", "esp_attr.h": "#pragma once\n#define EXT_RAM_BSS_ATTR\n#define IRAM_ATTR\n",
    "freertos/FreeRTOS.h": "#pragma once\n#include <stdint.h>\n#include <stdbool.h>\ntypedef void *QueueHandle_t, *TaskHandle_t, *SemaphoreHandle_t, *EventGroupHandle_t;\ntypedef unsigned TickType_t, UBaseType_t;\ntypedef int BaseType_t;\n",
    "freertos/queue.h": "", "freertos/task.h": "", "freertos/semphr.h": "", "freertos/event_groups.h": "",
    "esp_http_client.h": "#pragma once\ntypedef void *esp_http_client_handle_t;\ntypedef int esp_http_client_method_t, esp_http_client_config_t;\n",
    "esp_http_server.h": "#pragma once\ntypedef void *httpd_handle_t;\ntypedef struct httpd_req httpd_req_t;\n",
    "esp_err.h": "#pragma once\ntypedef int esp_err_t;\n#define ESP_OK 0\n",
    "esp_log.h": "#pragma once\n#define ESP_LOGI(...)\n#define ESP_LOGW(...)\n#define ESP_LOGE(...)\n",
    "esp_timer.h": "#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
    "esp_heap_caps.h": "#pragma once\n#include <stdlib.h>\n#include <stdint.h>\n#define MALLOC_CAP_SPIRAM 1\n#define MALLOC_CAP_INTERNAL 2\n#define MALLOC_CAP_8BIT 4\n#define MALLOC_CAP_DMA 8\n"
                       "extern size_t FREE;\nstatic inline void *heap_caps_malloc(size_t n, int c) { return malloc(n); }\nstatic inline void *heap_caps_calloc(size_t a, size_t n, int c) { return calloc(a, n); }\n"
                       "static inline void heap_caps_free(void *p) { free(p); }\nstatic inline size_t heap_caps_get_free_size(int c) { return FREE; }\nstatic inline size_t heap_caps_get_largest_free_block(int c) { return FREE; }\n",
    "bsp/esp-bsp.h": "#pragma once\n#include <stdbool.h>\n#include \"lvgl.h\"\nbool bsp_display_lock(int ms);\nvoid bsp_display_unlock(void);\nvoid bsp_display_brightness_set(int v);\n",
}
MAIN = r"""
#include "lvgl.h"
#include <stdio.h>
#include <string.h>
#include "now.h"
#include "now_scroll.h"
#include "nav.h"
#include "ui_drag.h"
#include "ui_sheet_pull.h"
size_t FREE = 4 << 20; int64_t esp_timer_get_time(void) { return (int64_t)lv_tick_get() * 1000 + 100000000; }
int ALLOCS; int CLOSED, PULLED, MUSIC_OPEN, SENT = -1, AGAIN, REFUSE, HAPTIC, KEEP; bool AWAKE = true, PLAYS, PAUSED, LAST; int RES;
bool bsp_display_lock(int ms) { return true; } void bsp_display_unlock(void) {} int LIGHT = -1; void bsp_display_brightness_set(int v) { LIGHT = v; }
bool app_screen_awake(void) { return AWAKE; } bool watch_now_up(void) { return true; }
void ui_haptic_tap(void) { HAPTIC++; }
void nav_open_music_locked(void) { MUSIC_OPEN++; } void watch_close_now(const char *w) {}
bool music_now_line(char *t, size_t tn, char *w, size_t wn, uint32_t *a, bool *p) { *a = 0; *p = PAUSED; if (!PLAYS && !PAUSED) return false; snprintf(t, tn, "A Made-Up Song"); snprintf(w, wn, "Kitchen + 2"); return true; }
bool music_again_line(char *id, size_t in, char *t, size_t tn, char *w, size_t wn, uint32_t *a) { *a = 0; if (!LAST) return false; snprintf(id, in, "x1"); snprintf(t, tn, "A Made-Up Playlist"); snprintf(w, wn, "Kitchen"); return true; }
bool music_now_press(bool pause) { SENT = pause; RES = 0; return !KEEP; } int music_now_result(void) { return RES; }
bool music_again_play(const char *id) { AGAIN++; RES = 0; return !REFUSE; } int music_again_result(void) { return RES; } bool music_again_trying(void) { return false; } void music_again_why(char *o, size_t n) { *o = 0; }
void ui_status_battery_now(int *p, bool *c) { *p = 68; *c = false; }
static bool sheet_drag; bool watch_pull_land(void) { return false; } bool watch_list_moving(void) { return sheet_drag || now_scroll_moving(); }
lv_obj_t *weather_icon_white(lv_obj_t *p, const char *k) { lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o); lv_obj_set_size(o, 50, 50); lv_obj_set_style_radius(o, 25, 0); lv_obj_set_style_bg_color(o, lv_color_white(), 0); lv_obj_set_style_bg_opa(o, 200, 0); lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE); return o; }
lv_obj_t *watch_now_tile(lv_obj_t *p, const now_alert_t *a) { return weather_icon_white(p, ""); }
static uint16_t fb[466 * 466]; static uint32_t buf[466 * 466 / 2]; static int DRAWN;
static void shown(lv_display_t *d, const lv_area_t *a, uint8_t *p) { int w = lv_area_get_width(a); DRAWN += w * lv_area_get_height(a); for (int y = a->y1; y <= a->y2; y++, p += w * 2) memcpy(fb + y * 466 + a->x1, p, w * 2); lv_display_flush_ready(d); }
static lv_point_t P; static bool DOWN; static lv_indev_t *IN; static lv_obj_t *L;
static void rd(lv_indev_t *i, lv_indev_data_t *d) { d->point = P; d->state = DOWN ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; }
static void run(int ms) { for (int k = 0; k < ms; k += 5) { lv_tick_inc(5); lv_timer_handler(); } }
static void at(int x, int y) { P = (lv_point_t){ x, y }; DOWN = true; run(10); }
static void up(void) { DOWN = false; run(10); }
static void drag(int x, int y, int x1, int y1, int ms) { for (int k = 0; k <= ms; k += 10) at(x + (x1 - x) * k / ms, y + (y1 - y) * k / ms); }
static void swipe(int y, int y1) { drag(233, y, 233, y1, 120); up(); run(900); }
static bool can(lv_point_t p) { return !nav_bright_held() && now_scroll_end(); }   /* watch.c now_can */
static void begin(void) { PULLED++; sheet_drag = true; } static void move(int32_t y) {} static void end(bool gone, float v) { sheet_drag = false; CLOSED += gone; }
static const ui_sheet_pull_t PULL = { UI_SHEET_UP, 3, can, begin, move, end, 20 };
static lv_obj_t *page(void) { return lv_obj_get_child(L, 0); }
static void open_(int seed) { now_seed(seed); lv_obj_clean(L); now_page(L); run(120); }
static void again_(void) { if (now_changed()) { lv_obj_clean(L); now_page(L); } run(60); }
static void pic(const char *n) { lv_obj_invalidate(lv_screen_active()); lv_refr_now(NULL); FILE *f = fopen(n, "wb"); fwrite(fb, 1, sizeof fb, f); fclose(f); }
static int pics(void) { int n = 0; for (uint32_t i = 0; i < lv_obj_get_child_count(page()); i++) n += lv_obj_has_flag(lv_obj_get_child(page(), i), LV_OBJ_FLAG_HIDDEN); return n; }
static void start(void)
{
    lv_init(); lv_display_t *d = lv_display_create(466, 466); lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(d, shown);
    IN = lv_indev_create(); lv_indev_set_type(IN, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(IN, rd); lv_timer_set_period(lv_indev_get_read_timer(IN), 10);
    lv_obj_t *s = lv_screen_active(); lv_obj_set_style_bg_color(s, lv_color_black(), 0); lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    L = lv_obj_create(s); lv_obj_remove_style_all(L); lv_obj_set_size(L, 466, 466); lv_obj_remove_flag(L, LV_OBJ_FLAG_SCROLLABLE); ui_sheet_grabber(s, NOW_GRAB_Y); ui_sheet_pull_add(&PULL);
}
"""


def bright():
    n = (FW / "nav.c").read_text()
    return n[n.index("#define BRIGHT_W   200"):n.index("\n#if CONFIG_PUFFS_SPEAKER\n// Speaker volume: same pill")]


def build(body, args=()):
    a, inc = H.lib()
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        for n, s in STUBS.items():
            (t / n).parent.mkdir(parents=True, exist_ok=True)
            (t / n).write_text(s)
        import test_now_bright as B
        head = B.HEAD.replace("static int HOLD; static void now_scroll_hold(bool on) { HOLD = on; }", "").replace("static bool MOVING; static bool watch_list_moving(void) { return MOVING; }", "")
        head = re.sub(r"static void bsp_display_brightness_set\(int v\) \{[^}]*\}", "", head).replace("static void ui_grow_spring(void *o, gp_apply_cb a, gp_done_cb d, float f, float t) { OB = o; AP = a; TO = t; }", "")
        (t / "bright.c").write_text(head.split("typedef void (*gp_apply_cb)")[0] + '#include "now_scroll.h"\n#include "ui_grow.h"\n#include "gesture_physics.h"\nbool watch_list_moving(void); void bsp_display_brightness_set(int v);\n'
                                    + "static lv_obj_t *box(" + head.split("static lv_obj_t *box(")[1] + bright())
        (t / "t.c").write_text(MAIN + body)
        fonts = sorted({m for f in ("now.c",) for m in re.findall(r"LV_FONT_DECLARE\((\w+)\)", (FW / f).read_text())})
        cmd = ["cc", f"-I{t}", *inc, f"-I{FW}", "-Wno-everything", str(t / "t.c"), str(t / "bright.c"), *[str(FW / f"{s}.c") for s in OWN], *[str(FW / f"{f}.c") for f in fonts]]
        r = subprocess.run([*cmd, str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
        miss = sorted(set(re.findall(r'"_(\w+)", referenced from', r.stderr)) | set(re.findall(r"undefined reference to `(\w+)'", r.stderr)))
        if r.returncode and miss:                      # not Now's own: does nothing, says no
            (t / "rest.c").write_text("".join(f"long {m}(void) {{ return 0; }}\n" for m in miss))
            r = subprocess.run([*cmd, str(t / "rest.c"), str(a), "-lm", "-o", str(t / "t")], capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(r.stderr[-6000:])
        r = subprocess.run([str(t / "t"), *map(str, args)], capture_output=True, text=True, timeout=60)
        if r.returncode:
            raise RuntimeError(f"{r.returncode}: {r.stdout[-3000:]}{r.stderr[-3000:]}")
        return r.stdout, miss
