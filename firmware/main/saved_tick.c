#include "saved_tick.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "avatar.h"
#include "cam_alert.h"
#include "haptic.h"
#include "live.h"
#include "pwrsleep.h"
#include "saved_tick_logic.h"
#include "talk.h"
#include "use_log.h"

LV_FONT_DECLARE(inter_semibold_22);

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static char s_line[44];
static int64_t s_at;   // ms the save was confirmed; 0: none waiting
static lv_obj_t *s_root;
static lv_timer_t *s_done;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

void saved_tick_request(const char *line)
{
    taskENTER_CRITICAL(&s_lock);
    snprintf(s_line, sizeof(s_line), "%s", line && *line ? line : "Saved");
    s_at = now_ms();
    taskEXIT_CRITICAL(&s_lock);
}

static void close_tick(void)
{
    if (s_done) { lv_timer_delete(s_done); s_done = NULL; }
    if (s_root) { lv_obj_delete_async(s_root); s_root = NULL; }
}
static void done_cb(lv_timer_t *t) { (void)t; s_done = NULL; close_tick(); }
static void tap_cb(lv_event_t *e) { (void)e; close_tick(); }

// Lucide's check (24 grid: 20,6 9,17 4,12), white, 3 px round, on the circle
static void check_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    const int32_t k = 84 * 256 / 24, ox = (a.x1 + a.x2) / 2 - 12 * k / 256, oy = (a.y1 + a.y2) / 2 - 12 * k / 256;
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_white();
    l.width = 10;
    l.round_start = l.round_end = 1;
    const int32_t pts[][4] = { { 20, 6, 9, 17 }, { 9, 17, 4, 12 } };
    for (int i = 0; i < 2; i++) {
        l.p1.x = ox + pts[i][0] * k / 256; l.p1.y = oy + pts[i][1] * k / 256;
        l.p2.x = ox + pts[i][2] * k / 256; l.p2.y = oy + pts[i][3] * k / 256;
        lv_draw_line(layer, &l);
    }
}

static void show(const char *line)
{
    s_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, 466, 466);
    lv_obj_set_style_bg_color(s_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_root, tap_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_t *c = lv_obj_create(s_root);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 150, 150);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x34C759), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(c, LV_ALIGN_CENTER, 0, -22);
    lv_obj_add_event_cb(c, check_cb, LV_EVENT_DRAW_POST, NULL);
    lv_obj_t *t = lv_label_create(s_root);
    lv_obj_set_style_text_font(t, &inter_semibold_22, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_label_set_text(t, line);
    lv_obj_align_to(t, c, LV_ALIGN_OUT_BOTTOM_MID, 0, 18);
    s_done = lv_timer_create(done_cb, TICK_SHOW_MS, NULL);
    lv_timer_set_repeat_count(s_done, 1);
    haptic_play_named("success");
}

void saved_tick_poll(void)
{
    taskENTER_CRITICAL(&s_lock);
    int64_t at = s_at;
    char line[sizeof(s_line)];
    memcpy(line, s_line, sizeof(line));
    taskEXIT_CRITICAL(&s_lock);
    if (!at) return;
    tick_when_t w = { .age_ms = (int)(now_ms() - at), .awake = avatar_rest_stage() == 0 && !pwrsleep_light_on(),
                      .quiet = cam_quiet_now(), .talking = talk_busy(), .call = live_busy() };
    tick_act_t a = saved_tick_when(&w);
    if (a == TICK_WAIT) return;
    taskENTER_CRITICAL(&s_lock);
    if (s_at == at) s_at = 0;
    taskEXIT_CRITICAL(&s_lock);
    if (a == TICK_SHOW && !s_root) show(line);
    use_log("saved tick: %s after %d ms", a == TICK_SHOW ? "shown" : w.quiet ? "not shown (quiet hours)" : !w.awake ? "not shown (screen resting)" : "not shown (waited too long)", w.age_ms);
}
