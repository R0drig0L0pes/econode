#include "board.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

static const char *TAG = "board";

/* Large enough for a full 160x80 RGB565 frame (25.6 kB) sent in one transaction. */
#define SPI_MAX_TRANSFER_BYTES (160 * 80 * 2)

static i2c_master_bus_handle_t s_i2c_bus;
static SemaphoreHandle_t s_spi_lock;

static esp_err_t init_i2c(void)
{
    const i2c_master_bus_config_t cfg = {
        .i2c_port = -1, /* auto-select */
        .sda_io_num = CONFIG_ECONODE_I2C_SDA_GPIO,
        .scl_io_num = CONFIG_ECONODE_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false, /* external 4.7 kOhm pull-ups */
    };
    return i2c_new_master_bus(&cfg, &s_i2c_bus);
}

static esp_err_t init_spi(void)
{
#if CONFIG_ECONODE_TFT_CS_GPIO >= 0
    /* Keep the TFT deselected while the card goes through its SPI-mode init sequence. */
    gpio_set_direction(CONFIG_ECONODE_TFT_CS_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(CONFIG_ECONODE_TFT_CS_GPIO, 1);
#endif
    const spi_bus_config_t cfg = {
        .mosi_io_num = CONFIG_ECONODE_SPI_MOSI_GPIO,
        .miso_io_num = CONFIG_ECONODE_SPI_MISO_GPIO,
        .sclk_io_num = CONFIG_ECONODE_SPI_SCLK_GPIO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = SPI_MAX_TRANSFER_BYTES,
    };
    return spi_bus_initialize(BOARD_SPI_HOST, &cfg, SPI_DMA_CH_AUTO);
}

esp_err_t board_init(void)
{
    s_spi_lock = xSemaphoreCreateMutex();
    if (s_spi_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = init_i2c();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = init_spi();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus init failed: %s", esp_err_to_name(err));
        return err;
    }
    return ESP_OK;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_i2c_bus;
}

int board_sd_cs_gpio(void)
{
    return CONFIG_ECONODE_SD_CS_GPIO;
}

esp_err_t board_spi_lock(TickType_t timeout)
{
    return xSemaphoreTake(s_spi_lock, timeout) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

void board_spi_unlock(void)
{
    xSemaphoreGive(s_spi_lock);
}

void board_keep_pins_in_sleep(void)
{
    gpio_sleep_sel_dis(CONFIG_ECONODE_SD_CS_GPIO);
    gpio_sleep_sel_dis(CONFIG_ECONODE_TFT_BL_GPIO);
    /* A floating WS2812 data line could be read as a new colour. */
    gpio_sleep_sel_dis(CONFIG_ECONODE_LED_GPIO);
#if CONFIG_ECONODE_TFT_CS_GPIO >= 0
    gpio_sleep_sel_dis(CONFIG_ECONODE_TFT_CS_GPIO);
    gpio_sleep_sel_dis(CONFIG_ECONODE_TFT_DC_GPIO);
    gpio_sleep_sel_dis(CONFIG_ECONODE_TFT_RST_GPIO); /* a floating RST would reset the panel */
#endif
}
