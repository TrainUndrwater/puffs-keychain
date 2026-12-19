// selftest.c: Milestone 0: day-one hardware check. Shows a checklist on the screen and
// (the header, selftest.h, describes how it is used)
#include "selftest.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "app.h"
#include "audio.h"
#include "board.h"
#include "power.h"
#include "wallclock.h"
#include "storage.h"

static const char *TAG = "selftest";

enum { T_SCREEN, T_TOUCH, T_MIC1, T_MIC2, T_SD, T_BOOT, T_PWR, T_POWER, T_CHIPS, T_COUNT };
static const char *NAMES[T_COUNT] = {
    "Screen", "Touch (tap me)", "Mic 1 (talk)", "Mic 2 (talk)", "microSD",
    "BOOT button", "PWR button (tap)", "Battery/charger", "Onboard chips",
};
typedef enum { PENDING, PASS, FAIL } result_t;
static result_t s_res[T_COUNT];
static char s_detail[T_COUNT][48];
static lv_obj_t *s_rows[T_COUNT], *s_title, *s_bar[2];

static void set_result(int t, result_t r, const char *detail)
{
    if (s_res[t] == r && (!detail || strcmp(detail, s_detail[t]) == 0)) return;
    bool changed = s_res[t] != r;
    s_res[t] = r;
    if (detail) snprintf(s_detail[t], sizeof(s_detail[t]), "%s", detail);
    if (changed) {
        ESP_LOGI(TAG, "%-18s %s  %s", NAMES[t], r == PASS ? "PASS" : r == FAIL ? "FAIL" : "....", s_detail[t]);
    }
}

// ---------------------------------------------------------------- the tests

static void test_chips(void)
{
    static const struct { uint8_t addr; const char *name; } chips[] = {
        { I2C_ADDR_ES8311, "ES8311" }, { I2C_ADDR_TCA9554, "TCA9554" },
        { I2C_ADDR_AXP2101, "AXP2101" }, { I2C_ADDR_ES7210, "ES7210" },
        { I2C_ADDR_PCF85063, "PCF85063" }, { I2C_ADDR_CST9217, "CST9217" },
        { I2C_ADDR_QMI8658, "QMI8658" },
    };
    char missing[48] = "";
    int found = 0;
    for (int i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) {
        if (board_i2c_probe(chips[i].addr)) {
            found++;
        } else {
            ESP_LOGW(TAG, "I2C 0x%02x (%s) did not answer", chips[i].addr, chips[i].name);
            strlcat(missing, chips[i].name, sizeof(missing));
            strlcat(missing, " ", sizeof(missing));
        }
    }
    char d[48];
    if (found == 7) snprintf(d, sizeof(d), "all 7 found");
    else snprintf(d, sizeof(d), "missing %s", missing);
    set_result(T_CHIPS, found == 7 ? PASS : FAIL, d);
}

static void test_sd(void)
{
    if (!storage_ready()) {
        set_result(T_SD, FAIL, "no card / not FAT32");
        return;
    }
    const char *path = STORAGE_ROOT "/puffs/selftest.bin";
    const size_t chunk = 16 * 1024, total = 1024 * 1024;
    uint8_t *buf = malloc(chunk);
    if (!buf) return;
    for (size_t i = 0; i < chunk; i++) buf[i] = (uint8_t)(i * 7);

    int64_t t0 = esp_timer_get_time();
    FILE *f = fopen(path, "wb");
    bool ok = f != NULL;
    for (size_t n = 0; ok && n < total; n += chunk) ok = fwrite(buf, 1, chunk, f) == chunk;
    if (f) fclose(f);
    int64_t t1 = esp_timer_get_time();
    f = ok ? fopen(path, "rb") : NULL;
    for (size_t n = 0; f && ok && n < total; n += chunk) {
        ok = fread(buf, 1, chunk, f) == chunk && buf[100] == (uint8_t)(100 * 7);
    }
    if (f) fclose(f);
    remove(path);
    free(buf);

    char d[48];
    if (ok) {
        double kbps = total / 1024.0 / ((t1 - t0) / 1e6);
        snprintf(d, sizeof(d), "%llu GB, write %.0f KB/s", storage_total_bytes() >> 30, kbps);
        // recording needs 32 KB/s; anything well above that is fine
        set_result(T_SD, kbps > 100 ? PASS : FAIL, d);
    } else {
        set_result(T_SD, FAIL, "write/read check failed");
    }
}

static void test_power(void)
{
    power_status_t p = power_read();
    char d[48];
    if (!p.ok) {
        set_result(T_POWER, FAIL, "AXP2101 not answering");
    } else if (p.battery) {
        snprintf(d, sizeof(d), "%d%% %.2fV%s", p.percent, p.battery_mv / 1000.0, p.charging ? " charging" : "");
        set_result(T_POWER, PASS, d);
    } else {
        // Battery arrives later; the PMU answering is the day-one check.
        snprintf(d, sizeof(d), "no battery, USB %.2fV", p.usb_mv / 1000.0);
        set_result(T_POWER, PASS, d);
    }
}

// --------------------------------------------------------------------- UI

static void touch_cb(lv_event_t *e) { app_post(EV_TOUCH, 0); }

static void build_ui(void)
{
    bsp_display_lock(-1);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, touch_cb, LV_EVENT_CLICKED, NULL);

    // colour dots: check for dead/stuck colours
    const uint32_t cols[] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *d = lv_obj_create(scr);
        lv_obj_remove_style_all(d);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(d, 22, 22);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(cols[i]), 0);
        lv_obj_align(d, LV_ALIGN_TOP_MID, -45 + i * 30, 34);
    }

    s_title = lv_label_create(scr);
    lv_obj_set_style_text_font(s_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_title, lv_color_white(), 0);
    lv_label_set_text(s_title, "Puffs self-test");
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 66);

    for (int i = 0; i < T_COUNT; i++) {
        s_rows[i] = lv_label_create(scr);
        lv_obj_set_style_text_font(s_rows[i], &lv_font_montserrat_14, 0);
        lv_obj_set_width(s_rows[i], 330);
        lv_label_set_long_mode(s_rows[i], LV_LABEL_LONG_MODE_CLIP);
        lv_obj_align(s_rows[i], LV_ALIGN_TOP_MID, 0, 100 + i * 30);
    }
    // live mic meters, next to the mic rows
    for (int m = 0; m < 2; m++) {
        s_bar[m] = lv_bar_create(scr);
        lv_obj_set_size(s_bar[m], 70, 8);
        lv_bar_set_range(s_bar[m], -70, 0);
        lv_obj_align(s_bar[m], LV_ALIGN_TOP_MID, 120, 100 + (T_MIC1 + m) * 30 + 5);
    }
    bsp_display_unlock();
}

static void refresh_ui(void)
{
    bsp_display_lock(-1);
    int passed = 0;
    for (int i = 0; i < T_COUNT; i++) {
        const char *mark = s_res[i] == PASS ? "#56D67A " LV_SYMBOL_OK "#" :
                           s_res[i] == FAIL ? "#FF4D5E " LV_SYMBOL_CLOSE "#" : "#8A84A0 " LV_SYMBOL_MINUS "#";
        lv_label_set_recolor(s_rows[i], true);
        lv_label_set_text_fmt(s_rows[i], "%s  %s  #8A84A0 %s#", mark, NAMES[i], s_detail[i]);
        if (s_res[i] == PASS) passed++;
    }
    for (int m = 0; m < 2; m++) lv_bar_set_value(s_bar[m], (int)audio_level_ch_dbfs(m), LV_ANIM_OFF);
    lv_label_set_text_fmt(s_title, passed == T_COUNT ? "#56D67A All %d passed!#" : "Self-test %d/%d",
                          passed, T_COUNT);
    lv_label_set_recolor(s_title, true);
    bsp_display_unlock();
}

void selftest_run(void)
{
    audio_mic_hold(AUDIO_MIC_SELFTEST, true);   // the mic bars need the mics open
    ESP_LOGI(TAG, "==== Puffs day-one self-test ====");
    build_ui();
    set_result(T_SCREEN, PASS, "if you can read this");
    test_chips();
    test_sd();
    test_power();

    int64_t last_power = 0;
    for (;;) {
        app_event_t ev;
        while (app_get_event(&ev, 0)) {
            if (ev.type == EV_TOUCH) set_result(T_TOUCH, PASS, "tap seen");
            if (ev.type == EV_BTN_NOTE || ev.type == EV_BTN_NOTE_LONG) {
                set_result(T_BOOT, PASS, "press seen");
                audio_beep(880, 120);   // also tests the speaker, if plugged in
            }
            if (ev.type == EV_BTN_PWR) set_result(T_PWR, PASS, "press seen");
        }
        for (int m = 0; m < 2; m++) {
            float db = audio_level_ch_dbfs(m);
            char d[24];
            snprintf(d, sizeof(d), "%.0f dB", db);
            if (s_res[T_MIC1 + m] != PASS) {
                // a talking voice at arm's length is around -40..-20 dBFS
                set_result(T_MIC1 + m, db > -38 ? PASS : PENDING, d);
                // all-zero or pinned input means a dead mic channel
                if (db <= -89.0f && esp_timer_get_time() > 5000000) set_result(T_MIC1 + m, FAIL, "no signal");
            }
        }
        if (esp_timer_get_time() - last_power > 2000000) {
            test_power();
            last_power = esp_timer_get_time();
        }
        refresh_ui();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
