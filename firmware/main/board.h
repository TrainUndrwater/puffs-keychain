// Board bring-up helpers on top of Waveshare's BSP.
#pragma once
#include "esp_err.h"
#include "esp_io_expander.h"
#include "driver/i2c_master.h"

// GPIOs from Waveshare's HARDWARE_REFERENCE.md (checked against the schematic).
#define PIN_BOOT_BUTTON     0     // BOOT button, low while pressed
// PWR button is not a GPIO: its state is on TCA9554 pin P4 (EXIO4),
// high while pressed.
#define EXIO_PWR_BUTTON     IO_EXPANDER_PIN_NUM_4

// 7-bit I2C addresses on the shared bus (SCL 14, SDA 15)
#define I2C_ADDR_ES8311     0x18
#define I2C_ADDR_TCA9554    0x20
#define I2C_ADDR_AXP2101    0x34
#define I2C_ADDR_ES7210     0x40
#define I2C_ADDR_PCF85063   0x51
#define I2C_ADDR_CST9217    0x5A
#define I2C_ADDR_QMI8658    0x6B

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t board_init(void);              // I2C, IO expander
i2c_master_bus_handle_t board_i2c(void);
esp_io_expander_handle_t board_expander(void);
bool board_i2c_probe(uint8_t addr);
// CO5300 Idle mode (8 colors, much lower panel power), for the dozing critter.
esp_err_t board_display_idle(bool on);
// Before deep sleep, and overnight on battery: display off and panel sleep-in. Undone by board_display_unsleep.
void board_display_level(int level);   // the panel, 0..255 (LVGL's task, or the display lock held)
void board_display_sleep(void);
void board_display_unsleep(void);
// Paint the controller memory LVGL never draws black (display lock held).
void board_clear_margins(void);
void board_margin_probe(bool on);   // the margin rows in probe colours (display lock held)
// Turn the picture a number of quarter turns (LVGL's display rotation, 0-3); the panel stays
// upright. Takes the display lock; does nothing if already so turned.
void board_set_rotation(int quarters);

#ifdef __cplusplus
}
#endif

// The SD card's driver takes a buffer of its own from internal RAM for as long as a read into PSRAM (or a write from it)
// lasts, 8 KB. small: 4 KB. Each read or write looks at it as it starts (any task)
void board_card_small(bool small);

// the LVGL draw buffers fell back to PSRAM (no internal RAM for them at start)
bool board_draw_in_psram(void);
// The TE hold for home-face frames (CONFIG_PUFFS_LCD_TE_WAIT, 27 Dec): counts since the last take (display
// lock held; false when the hold is built out), and this refresh's hold in microseconds (0 when none)
#include <stdint.h>
typedef struct { uint32_t held, hold_us, at_once, too_slow, small, no_pulse, finger, us_row, period_us; } board_te_counts_t;
bool board_te_take(board_te_counts_t *c);
// the same for one kind (te_pace_logic.h TE_K_*: 1 the Pals sheet's preview, 2 the sheet's moves; 27 Dec)
bool board_te_take_kind(int kind, board_te_counts_t *c);
uint32_t board_te_refr_hold_us(void);
uint32_t board_te_msg_skips(void);   // refreshes the TE hold left alone because Messages was up (27 Dec evening)
// the margin probe colours for a minute, from now (call as the screen first lights, display lock held)
void board_margin_probe_show(void);
