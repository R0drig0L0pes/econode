#include "st7735.h"

#include "board.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define CMD_SWRESET 0x01
#define CMD_SLPOUT 0x11
#define CMD_NORON 0x13
#define CMD_INVOFF 0x20
#define CMD_INVON 0x21
#define CMD_DISPON 0x29
#define CMD_CASET 0x2A
#define CMD_RASET 0x2B
#define CMD_RAMWR 0x2C
#define CMD_MADCTL 0x36
#define CMD_COLMOD 0x3A

#define MADCTL_MY 0x80
#define MADCTL_MX 0x40
#define MADCTL_MV 0x20
#define MADCTL_BGR 0x08

#define LOCK_TIMEOUT pdMS_TO_TICKS(1000)

/* Kconfig booleans are either defined to 1 or not defined at all. */
#ifdef CONFIG_ECONODE_TFT_ROTATE_180
#define ROTATE_180 1
#else
#define ROTATE_180 0
#endif
#ifdef CONFIG_ECONODE_TFT_BGR
#define USE_BGR 1
#else
#define USE_BGR 0
#endif
#ifdef CONFIG_ECONODE_TFT_INVERT
#define USE_INVERT 1
#else
#define USE_INVERT 0
#endif

static spi_device_handle_t s_dev;

/* Waits at least @p ms (with a 10 ms tick, vTaskDelay(n) can return up to one tick early). */
static void delay_ms(uint32_t ms)
{
    vTaskDelay((ms + portTICK_PERIOD_MS - 1) / portTICK_PERIOD_MS + 1);
}

/* Caller holds the bus lock. Commands are short: polling is cheaper than DMA here. */
static esp_err_t write_cmd(uint8_t cmd, const uint8_t *data, size_t len)
{
    spi_transaction_t t = {.length = 8, .tx_buffer = &cmd};
    gpio_set_level(CONFIG_ECONODE_TFT_DC_GPIO, 0);
    esp_err_t err = spi_device_polling_transmit(s_dev, &t);
    if (err != ESP_OK || len == 0) {
        return err;
    }
    spi_transaction_t d = {.length = len * 8, .tx_buffer = data};
    gpio_set_level(CONFIG_ECONODE_TFT_DC_GPIO, 1);
    return spi_device_polling_transmit(s_dev, &d);
}

static esp_err_t set_window(void)
{
    const uint16_t x0 = CONFIG_ECONODE_TFT_X_OFFSET, x1 = x0 + ST7735_W - 1;
    const uint16_t y0 = CONFIG_ECONODE_TFT_Y_OFFSET, y1 = y0 + ST7735_H - 1;
    const uint8_t cols[] = {x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF};
    const uint8_t rows[] = {y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF};
    esp_err_t err = write_cmd(CMD_CASET, cols, sizeof(cols));
    if (err == ESP_OK) {
        err = write_cmd(CMD_RASET, rows, sizeof(rows));
    }
    return err;
}

esp_err_t st7735_init(void)
{
#if CONFIG_ECONODE_TFT_CS_GPIO < 0
    return ESP_ERR_NOT_SUPPORTED;
#else
    gpio_set_direction(CONFIG_ECONODE_TFT_DC_GPIO, GPIO_MODE_OUTPUT);
#if CONFIG_ECONODE_TFT_RST_GPIO >= 0
    gpio_set_direction(CONFIG_ECONODE_TFT_RST_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(CONFIG_ECONODE_TFT_RST_GPIO, 0);
    delay_ms(10);
    gpio_set_level(CONFIG_ECONODE_TFT_RST_GPIO, 1);
    delay_ms(120);
#endif
    const spi_device_interface_config_t dev_cfg = {
        .clock_speed_hz = CONFIG_ECONODE_TFT_SPI_HZ,
        .mode = 0,
        .spics_io_num = CONFIG_ECONODE_TFT_CS_GPIO,
        .queue_size = 1,
    };
    esp_err_t err = spi_bus_add_device(BOARD_SPI_HOST, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t madctl = MADCTL_MV | (ROTATE_180 ? MADCTL_MY : MADCTL_MX);
    if (USE_BGR) {
        madctl |= MADCTL_BGR;
    }
    const uint8_t colmod = 0x05; /* 16 bits per pixel, RGB565 */

    if (board_spi_lock(LOCK_TIMEOUT) != ESP_OK) {
        return ESP_ERR_TIMEOUT;
    }
    err = write_cmd(CMD_SWRESET, NULL, 0);
    delay_ms(150);
    if (err == ESP_OK) {
        err = write_cmd(CMD_SLPOUT, NULL, 0);
        delay_ms(120);
    }
    if (err == ESP_OK) {
        err = write_cmd(CMD_COLMOD, &colmod, 1);
    }
    if (err == ESP_OK) {
        err = write_cmd(CMD_MADCTL, &madctl, 1);
    }
    if (err == ESP_OK) {
        err = write_cmd(USE_INVERT ? CMD_INVON : CMD_INVOFF, NULL, 0);
    }
    if (err == ESP_OK) {
        err = write_cmd(CMD_NORON, NULL, 0);
        delay_ms(10);
    }
    if (err == ESP_OK) {
        err = write_cmd(CMD_DISPON, NULL, 0);
        delay_ms(20);
    }
    board_spi_unlock();
    return err;
#endif
}

esp_err_t st7735_flush(const uint16_t *frame)
{
    if (s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (board_spi_lock(LOCK_TIMEOUT) != ESP_OK) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t err = set_window();
    if (err == ESP_OK) {
        err = write_cmd(CMD_RAMWR, NULL, 0);
    }
    if (err == ESP_OK) {
        /* One DMA transaction for the whole frame (the bus allows 25.6 kB transfers). */
        spi_transaction_t t = {.length = ST7735_W * ST7735_H * 16, .tx_buffer = frame};
        gpio_set_level(CONFIG_ECONODE_TFT_DC_GPIO, 1);
        err = spi_device_transmit(s_dev, &t);
    }
    board_spi_unlock();
    return err;
}
