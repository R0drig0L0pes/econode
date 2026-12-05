/*
 * Deep-sleep floor test for the EcoNode board (RNF8 groundwork).
 *
 * Each cycle: boot, put the peripherals in their lowest state, stay awake 3 s (reference level),
 * then deep-sleep 20 s on the timer. With LIT_ALTERNATE 1, cycles alternate the backlight
 * (LIT, GPIO2) handling (with 0, LIT is held low in every cycle):
 *   odd cycles  -> LIT driven low and held during deep-sleep
 *   even cycles -> LIT released (input, no pulls): shows what the TFT module does on its own
 * SCLK, MOSI and DC are held low in every cycle, so no TFT/SD input floats during deep-sleep.
 * The cycle counter lives in RTC memory, so the PPK2 trace can be matched to the log.
 *
 * Not part of the EcoNode firmware: a measurement tool only.
 */
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

#define PIN_SPI_SCLK 21
#define PIN_SPI_MOSI 19
#define PIN_TFT_CS 22
#define PIN_TFT_DC 23
#define PIN_TFT_RST 3
#define PIN_TFT_LIT 2
#define PIN_SD_CS 18
#define PIN_LED 8

#define AWAKE_MS 3000
#define SLEEP_S 20
/* 1: odd cycles hold LIT low, even cycles release it. 0: LIT held low in every cycle. */
#define LIT_ALTERNATE 0

/* ST7735 commands */
#define ST7735_DISPOFF 0x28
#define ST7735_SLPIN 0x10

static const char *TAG = "ds_test";
static RTC_DATA_ATTR uint32_t s_cycle;

static void led_off(void)
{
    led_strip_handle_t strip;
    led_strip_config_t cfg = {.strip_gpio_num = PIN_LED, .max_leds = 1};
    led_strip_rmt_config_t rmt = {.resolution_hz = 10 * 1000 * 1000};
    if (led_strip_new_rmt_device(&cfg, &rmt, &strip) == ESP_OK) {
        led_strip_clear(strip); /* sends black: the WS2812 keeps only its idle current */
        led_strip_del(strip);
    }
}

static void tft_cmd(spi_device_handle_t dev, uint8_t cmd)
{
    gpio_set_level(PIN_TFT_DC, 0); /* command byte */
    spi_transaction_t t = {.length = 8, .tx_buffer = &cmd};
    spi_device_polling_transmit(dev, &t);
}

/* Hardware reset, then display off and sleep in: the controller's lowest-power state. */
static void tft_sleep(void)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_TFT_DC) | (1ULL << PIN_TFT_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&out);
    gpio_set_level(PIN_TFT_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TFT_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    spi_bus_config_t bus = {
        .sclk_io_num = PIN_SPI_SCLK,
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 1 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = PIN_TFT_CS,
        .queue_size = 1,
    };
    spi_device_handle_t dev;
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED) != ESP_OK ||
        spi_bus_add_device(SPI2_HOST, &devcfg, &dev) != ESP_OK) {
        ESP_LOGE(TAG, "SPI init failed: display not put to sleep");
        return;
    }
    tft_cmd(dev, ST7735_DISPOFF);
    tft_cmd(dev, ST7735_SLPIN);
    vTaskDelay(pdMS_TO_TICKS(120)); /* SLPIN needs 120 ms before the next command */
    spi_bus_remove_device(dev);
    spi_bus_free(SPI2_HOST);
}

/* Drive a pin to a level and keep it there through deep-sleep. */
static void hold_level(int pin, int level)
{
    gpio_config_t out = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&out);
    gpio_set_level(pin, level);
    gpio_hold_en(pin);
}

void app_main(void)
{
    s_cycle++;
    bool hold_lit = LIT_ALTERNATE ? (s_cycle % 2) == 1 : true;

    /* Holds from the previous cycle would block reconfiguring the pins. */
    const int held[] = {PIN_TFT_LIT, PIN_TFT_CS, PIN_TFT_RST, PIN_SD_CS,
                        PIN_SPI_SCLK, PIN_SPI_MOSI, PIN_TFT_DC};
    for (size_t i = 0; i < sizeof(held) / sizeof(held[0]); i++) {
        gpio_hold_dis(held[i]);
    }

    /* Backlight off at once, so the awake phase is comparable in both variants. */
    gpio_config_t lit = {.pin_bit_mask = 1ULL << PIN_TFT_LIT, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&lit);
    gpio_set_level(PIN_TFT_LIT, 0);

    led_off();
    tft_sleep();

    ESP_LOGW(TAG, "cycle %" PRIu32 ": awake %d ms, then deep-sleep %d s, LIT %s", s_cycle, AWAKE_MS,
             SLEEP_S, hold_lit ? "held low" : "released");
    vTaskDelay(pdMS_TO_TICKS(AWAKE_MS));

    /* Same state for the other control lines in every cycle: only LIT changes. */
    hold_level(PIN_TFT_CS, 1);  /* display deselected */
    hold_level(PIN_TFT_RST, 1); /* no reset (would wake the controller) */
    hold_level(PIN_SD_CS, 1);   /* card deselected: SD idle */
    /* Bus lines must not float: a floating CMOS input in the TFT or SD draws extra current. */
    hold_level(PIN_SPI_SCLK, 0); /* SPI mode 0 idle level */
    hold_level(PIN_SPI_MOSI, 0);
    hold_level(PIN_TFT_DC, 0);
    if (hold_lit) {
        hold_level(PIN_TFT_LIT, 0);
    } else {
        gpio_config_t in = {.pin_bit_mask = 1ULL << PIN_TFT_LIT, .mode = GPIO_MODE_INPUT};
        gpio_config(&in); /* no pulls: the module's own pull-up decides */
    }

    esp_sleep_enable_timer_wakeup((uint64_t)SLEEP_S * 1000000ULL);
    esp_deep_sleep_start();
}
