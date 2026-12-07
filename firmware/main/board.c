#include "board.h"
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
