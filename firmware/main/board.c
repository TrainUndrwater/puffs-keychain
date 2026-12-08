#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "board";
static esp_io_expander_handle_t s_expander;

esp_err_t board_init(void)
{
    ESP_RETURN_ON_ERROR(bsp_i2c_init(), TAG, "I2C init failed");
    if (!board_i2c_probe(I2C_ADDR_TCA9554)) {
        ESP_LOGE(TAG, "TCA9554 IO expander not responding at 0x%02x", I2C_ADDR_TCA9554);
        return ESP_ERR_NOT_FOUND;
    }
    s_expander = bsp_io_expander_init();
    ESP_RETURN_ON_FALSE(s_expander, ESP_FAIL, TAG, "IO expander init failed");
    // P4 carries the PWR button state. Make sure it's an input.
    esp_io_expander_set_dir(s_expander, EXIO_PWR_BUTTON, IO_EXPANDER_INPUT);
    return ESP_OK;
}

i2c_master_bus_handle_t board_i2c(void) { return bsp_i2c_get_handle(); }
esp_io_expander_handle_t board_expander(void) { return s_expander; }

bool board_i2c_probe(uint8_t addr)
{
    return i2c_master_probe(bsp_i2c_get_handle(), addr, 50) == ESP_OK;
}

// ----------------------------------------------------------- display idle

// The BSP keeps its panel IO handle private, so catch it as the BSP creates
// it (the linker wraps esp_lcd_new_panel_io_spi; see CMakeLists.txt). The
// display is the only SPI panel IO on this board.
#include "esp_lcd_panel_io.h"
static esp_lcd_panel_io_handle_t s_lcd_io;

esp_err_t __real_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus, const esp_lcd_panel_io_spi_config_t *cfg,
                                          esp_lcd_panel_io_handle_t *ret_io);
esp_err_t __wrap_esp_lcd_new_panel_io_spi(esp_lcd_spi_bus_handle_t bus, const esp_lcd_panel_io_spi_config_t *cfg,
                                          esp_lcd_panel_io_handle_t *ret_io)
{
    esp_err_t e = __real_esp_lcd_new_panel_io_spi(bus, cfg, ret_io);
    if (e == ESP_OK && ret_io) s_lcd_io = *ret_io;
    return e;
}

esp_err_t board_display_idle(bool on)
{
    if (!s_lcd_io) return ESP_ERR_INVALID_STATE;
    // QSPI command framing, as the BSP sends 0x51 (brightness)
    uint32_t cmd = (0x02u << 24) | ((on ? 0x39u : 0x38u) << 8);   // IDMON / IDMOFF
    return esp_lcd_panel_io_tx_param(s_lcd_io, cmd, NULL, 0);
}

void board_display_sleep(void)
{
    bsp_display_brightness_set(0);
    if (!s_lcd_io) return;
    esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x28u << 8), NULL, 0);   // display off
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_lcd_panel_io_tx_param(s_lcd_io, (0x02u << 24) | (0x10u << 8), NULL, 0);   // sleep in
}
