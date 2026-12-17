// haptic.c: the DA7280 on its own I2C bus (see haptic.h). Patterns are streamed in DRO mode:
// the task writes each step's level to OVERRIDE_VAL and waits its time.
#include "haptic.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "nvs.h"
#include "haptic_lab_logic.h"

static const char *TAG = "haptic";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static QueueHandle_t s_q;
static volatile bool s_busy;
static int s_sda = -1, s_scl = -1, s_strength = 100, s_played, s_faults;

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = { reg, val };
    return i2c_master_transmit(s_dev, b, 2, 20);
}
static uint8_t rd(uint8_t reg)
{
    uint8_t v = 0;
    if (i2c_master_transmit_receive(s_dev, &reg, 1, &v, 1, 20) != ESP_OK) return 0;
    return v;
}

// one bus on these pins with the chip answering at 0x4A, or nothing left behind
static bool try_pins(int sda, int scl)
{
    i2c_master_bus_config_t bc = {
        .i2c_port = -1,                      // any free controller (the BSP holds the other one)
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,   // the SparkFun board has 4.7 k pull-ups too
    };
    if (i2c_new_master_bus(&bc, &s_bus) != ESP_OK) { s_bus = NULL; return false; }
    if (i2c_master_probe(s_bus, DA7280_ADDR, 20) == ESP_OK) return true;
    i2c_del_master_bus(s_bus);
    s_bus = NULL;
    return false;
}

static void drive_off(void)
{
    wr(DA_TOP_CTL2, 0);
    wr(DA_TOP_CTL1, DA_MODE_INACTIVE);
}

// One step list (the firmware's patterns and the Haptics lab's alike). Every level goes through
// the strength setting. A negative step marks a crisp stop (hl_add_brake): the chip's own rapid
// stop does the braking now (owner, 16 Dec 6:35 PM), so the step drives nothing and the pattern
// plays with RAPID_STOP_EN on.
static uint8_t drive_val(int level)
{
    return level <= 0 ? 0 : haptic_scale((uint8_t)(level > 127 ? 127 : level), s_strength);
}
static void play_seq(const hl_seq_t *q, const char *name)
{
    if (!q->n) return;
    bool crisp = false;
    for (int i = 0; i < q->n; i++) crisp |= q->s[i].level < 0;
    if (crisp) wr(DA_TOP_CFG1, DA_TOP_CFG1_VAL | DA_CFG1_RAPID_STOP);   // set while inactive
    wr(DA_IRQ_EVENT1, 0xFF);   // start clean, so a fault seen after belongs to this pattern
    // datasheet 5.6.5.2: OVERRIDE_VAL first, then DRO mode (output starts ~0.75 ms later)
    wr(DA_TOP_CTL2, drive_val(q->s[0].level));
    wr(DA_TOP_CTL1, DA_MODE_DRO);
    for (int i = 0; i < q->n; i++) {
        if (i) wr(DA_TOP_CTL2, drive_val(q->s[i].level));
        vTaskDelay(pdMS_TO_TICKS(q->s[i].ms));
        if (uxQueueMessagesWaiting(s_q)) break;   // a newer pattern cuts this one short
    }
    drive_off();
    if (crisp) wr(DA_TOP_CFG1, DA_TOP_CFG1_VAL);   // at rest the config is always the plain one
    uint8_t ev = rd(DA_IRQ_EVENT1);
    s_played++;
    if (ev & DA_FAULT_MASK) {
        s_faults++;
        ESP_LOGW(TAG, "%s ended with fault bits 0x%02x", name, ev);
        wr(DA_IRQ_EVENT1, 0xFF);
    }
}

static void play(const haptic_pattern_t *p)
{
    hl_seq_t q = { .n = p->n };
    for (int i = 0; i < p->n; i++) q.s[i] = (hl_step_t){ p->steps[i].level, p->steps[i].ms };
    play_seq(&q, p->name);
}

// ---- the Haptics lab: one slot for a step list it hands over, and a saved tune per preset
#define LAB_SLOT (-1)
static hl_seq_t s_lab;
static char s_lab_name[24];
static portMUX_TYPE s_lab_mux = portMUX_INITIALIZER_UNLOCKED;
static hl_tune_t s_tune[32];

static void tunes_load(void)
{
    int n = hl_preset_count();
    for (int i = 0; i < n && i < 32; i++) s_tune[i] = hl_tune_default(hl_preset(i));
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READONLY, &h) != ESP_OK) return;
    hl_tune_t t[32];
    size_t sz = sizeof(t);
    if (nvs_get_blob(h, "hl_tune", t, &sz) == ESP_OK)
        for (size_t i = 0; i < sz / sizeof(hl_tune_t) && i < (size_t)n; i++) s_tune[i] = hl_tune_clamp(t[i]);
    nvs_close(h);
}

hl_tune_t haptic_lab_tune(int preset)
{
    const hl_preset_t *p = hl_preset(preset);
    return p ? s_tune[preset] : (hl_tune_t){ 100, 100, 0 };
}

void haptic_lab_set_tune(int preset, const hl_tune_t *t)
{
    const hl_preset_t *p = hl_preset(preset);
    if (!p) return;
    s_tune[preset] = t ? hl_tune_clamp(*t) : hl_tune_default(p);   // NULL: Reset
    nvs_handle_t h;
    if (nvs_open("puffs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "hl_tune", s_tune, hl_preset_count() * sizeof(hl_tune_t));
    nvs_commit(h);
    nvs_close(h);
}

void haptic_lab_seq(int preset, hl_seq_t *out)
{
    const hl_preset_t *p = hl_preset(preset);
    if (!p) { out->n = 0; return; }
    hl_tune_apply(p, &s_tune[preset], out);
}

void haptic_play_seq(const hl_seq_t *q, const char *name)
{
    if (!haptic_present() || hl_check(q)) {
        if (q && hl_check(q)) ESP_LOGW(TAG, "%s not played: %s", name ? name : "?", hl_check(q));
        return;
    }
    portENTER_CRITICAL(&s_lab_mux);
    s_lab = *q;
    strlcpy(s_lab_name, name ? name : "lab", sizeof(s_lab_name));
    portEXIT_CRITICAL(&s_lab_mux);
    int v = LAB_SLOT;
    if (xQueueSend(s_q, &v, 0) != pdTRUE) ESP_LOGW(TAG, "queue full, lab dropped");
}

bool haptic_busy(void) { return haptic_present() && (s_busy || uxQueueMessagesWaiting(s_q)); }

static void haptic_task(void *arg)
{
    (void)arg;
    for (;;) {
        int id;
        if (xQueueReceive(s_q, &id, portMAX_DELAY) != pdTRUE) continue;
        s_busy = true;
        if (s_strength > 0) {
            if (id == LAB_SLOT) {
                hl_seq_t q;
                char name[24];
                portENTER_CRITICAL(&s_lab_mux);
                q = s_lab;
                memcpy(name, s_lab_name, sizeof(name));
                portEXIT_CRITICAL(&s_lab_mux);
                play_seq(&q, name);
            } else if (id == HAPTIC_SILENT_ON) {
                hl_seq_t q;   // the Silent switch as tuned in the Haptics app (its default is the pattern, braked)
                haptic_lab_seq(HL_SILENT, &q);
                if (hl_check(&q)) play(haptic_pattern(id));
                else play_seq(&q, "silent_on");
            } else {
                const haptic_pattern_t *p = haptic_pattern(id);
                if (p) play(p);
            }
        }
        s_busy = false;
    }
}

esp_err_t haptic_start(void)
{
    nvs_handle_t n;
    uint8_t st = 100;
    if (nvs_open("puffs", NVS_READONLY, &n) == ESP_OK) { nvs_get_u8(n, "haptic", &st); nvs_close(n); }
    s_strength = st > 100 ? 100 : st;
    tunes_load();

    haptic_pins_t c[8];
    size_t nc = haptic_pin_candidates(c, 8);
    for (size_t i = 0; i < nc && !s_bus; i++)
        if (try_pins(c[i].sda, c[i].scl)) { s_sda = c[i].sda; s_scl = c[i].scl; }
    if (!s_bus) {
        ESP_LOGI(TAG, "no haptic driver on the header (0x%02x): buzzes are off", DA7280_ADDR);
        return ESP_ERR_NOT_FOUND;
    }
    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DA7280_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_bus, &dc, &s_dev), TAG, "add device");
    uint8_t rev = rd(DA_CHIP_REV);
    if (rev != DA7280_CHIP_REV) ESP_LOGW(TAG, "CHIP_REV 0x%02x (expected 0x%02x)", rev, DA7280_CHIP_REV);

    haptic_reg_t regs[16];
    size_t nr = haptic_config_regs(&HAPTIC_G1040003D, regs, 16);
    for (size_t i = 0; i < nr; i++) ESP_RETURN_ON_ERROR(wr(regs[i].reg, regs[i].val), TAG, "config 0x%02x", regs[i].reg);

    s_q = xQueueCreate(4, sizeof(int));
    xTaskCreatePinnedToCore(haptic_task, "haptic", 3584, NULL, 4, NULL, 0);   // 3.5 KB: a lab step list (256 B) on the stack
    ESP_LOGI(TAG, "DA7280 found: SDA GPIO%d, SCL GPIO%d, rev 0x%02x, strength %d %%", s_sda, s_scl, rev, s_strength);
    return ESP_OK;
}

bool haptic_present(void) { return s_dev && s_q; }

void haptic_play(haptic_id_t id)
{
    if (!haptic_present() || !haptic_pattern((int)id)) return;
    int v = (int)id;
    if (xQueueSend(s_q, &v, 0) != pdTRUE) ESP_LOGW(TAG, "queue full, %d dropped", v);
}

void haptic_stop(void)
{
    if (!haptic_present()) return;
    xQueueReset(s_q);
    drive_off();
}

void haptic_set_strength(int pct)
{
    s_strength = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    nvs_handle_t n;
    if (nvs_open("puffs", NVS_READWRITE, &n) == ESP_OK) { nvs_set_u8(n, "haptic", (uint8_t)s_strength); nvs_commit(n); nvs_close(n); }
}
int haptic_strength(void) { return s_strength; }

void haptic_info(haptic_info_t *o)
{
    memset(o, 0, sizeof(*o));
    o->present = haptic_present();
    o->sda = s_sda;
    o->scl = s_scl;
    o->played = s_played;
    o->faults = s_faults;
    if (!o->present) return;
    o->chip_rev = rd(DA_CHIP_REV);
    o->irq_event1 = rd(DA_IRQ_EVENT1);
    o->top_cfg1 = rd(DA_TOP_CFG1);
    o->actuator1 = rd(DA_ACTUATOR1);
    o->actuator2 = rd(DA_ACTUATOR2);
    o->actuator3 = rd(DA_ACTUATOR3) & 0x1F;
    o->v2i_h = rd(DA_V2I_H);
    o->v2i_l = rd(DA_V2I_L);
    o->per_h = rd(DA_LRA_PER_H);
    o->per_l = rd(DA_LRA_PER_L) & 0x7F;
}

bool haptic_wait_idle(int timeout_ms)
{
    if (!haptic_present()) return true;
    for (int t = 0; t < timeout_ms; t += 10) {
        vTaskDelay(pdMS_TO_TICKS(10));   // first: lets the task take a just-queued pattern
        if (!s_busy && !uxQueueMessagesWaiting(s_q)) return true;
    }
    return false;
}
