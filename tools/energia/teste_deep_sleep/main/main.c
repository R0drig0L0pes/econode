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
#include "esp_rom_sys.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "led_strip.h"
#include "radio.h"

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
/* Variants to find the extra ~5-6 mA seen from the second cycle on (0 = as measured on 04/12):
 * SD_CS_DRIVEN 1: SD CS driven high from boot, so the card never sees the TFT traffic.
 * LED_HOLD 1:     WS2812 data line (GPIO8) driven low right after the LED is cleared and held low
 *                 during deep-sleep, instead of floating.
 * RED_PROBE 1:    before clearing, show red for 1 s: tells whether the data still reaches the LED
 *                 after a deep-sleep wake (red, then off) or not (the LED keeps its colour). */
#define SD_CS_DRIVEN 0
#define LED_HOLD 0
#define RED_PROBE 0
/* LED_PRELOW 1: drive the data line low for 1 ms before the first frame. After a deep-sleep wake the
 * WS2812 otherwise reads the initial edge as an extra bit, and the frame lands shifted (G = 0x80). */
#define LED_PRELOW 1

/* RADIO_WINDOW 1: instead of staying awake AWAKE_MS without radio, each wake-up connects to Wi-Fi and
 * publishes one MQTT message (radio.c), then sleeps so that a cycle lasts PERIOD_S (RNF8 scenario).
 * The credentials come from config.json on the card, read on the first boot only.
 * FAST_RECONNECT 1: from the second window on, connect to the remembered BSSID and channel (no scan). */
#define RADIO_WINDOW 1
#define FAST_RECONNECT 1
#define PERIOD_S 60
#define BROKER_URI "mqtt://172.20.10.3:1884" /* measurement broker, docs/energia.md */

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
#if LED_PRELOW
    gpio_config_t low = {.pin_bit_mask = 1ULL << PIN_LED, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&low);
    gpio_set_level(PIN_LED, 0);
    esp_rom_delay_us(1000); /* WS2812 reset: >= 280 us low before a frame */
#endif
    esp_err_t err = led_strip_new_rmt_device(&cfg, &rmt, &strip);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "led_off: led_strip_new_rmt_device failed: %s", esp_err_to_name(err));
        return;
    }
#if RED_PROBE
    err = led_strip_set_pixel(strip, 0, 32, 0, 0);
    if (err == ESP_OK) {
        err = led_strip_refresh(strip);
    }
    ESP_LOGW(TAG, "led_off: red sent (%s), clearing in 1 s", esp_err_to_name(err));
    vTaskDelay(pdMS_TO_TICKS(1000));
#endif
    err = led_strip_clear(strip); /* sends black: the WS2812 keeps only its idle current */
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "led_off: led_strip_clear failed: %s", esp_err_to_name(err));
    }
    led_strip_del(strip);
#if LED_HOLD
    /* Deleting the RMT channel only disables the output: the data line would float and the WS2812
     * would clock noise in as a colour. Drive it to its idle level (low) at once. */
    gpio_config_t out = {.pin_bit_mask = 1ULL << PIN_LED, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&out);
    gpio_set_level(PIN_LED, 0);
#endif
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
#if SD_CS_DRIVEN
    /* Drive CS high before releasing its hold: no floating gap while the TFT is addressed. */
    gpio_config_t sd_cs = {.pin_bit_mask = 1ULL << PIN_SD_CS, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&sd_cs);
    gpio_set_level(PIN_SD_CS, 1);
#endif
    const int held[] = {PIN_TFT_LIT, PIN_TFT_CS, PIN_TFT_RST, PIN_SD_CS,
                        PIN_SPI_SCLK, PIN_SPI_MOSI, PIN_TFT_DC, PIN_LED};
    for (size_t i = 0; i < sizeof(held) / sizeof(held[0]); i++) {
        gpio_hold_dis(held[i]);
    }

    /* Backlight off at once, so the awake phase is comparable in both variants. */
    gpio_config_t lit = {.pin_bit_mask = 1ULL << PIN_TFT_LIT, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&lit);
    gpio_set_level(PIN_TFT_LIT, 0);

    led_off();
#if RADIO_WINDOW
    if (!radio_have_credentials()) {
        radio_load_credentials(); /* uses SPI2 and frees it, before the TFT is addressed */
    }
#endif
    tft_sleep();

#if RADIO_WINDOW
    ESP_LOGW(TAG, "cycle %" PRIu32 ": radio window, period %d s, FAST_RECONNECT %d", s_cycle, PERIOD_S,
             FAST_RECONNECT);
    if (radio_have_credentials()) {
        radio_window(s_cycle, BROKER_URI, FAST_RECONNECT);
    }
    int64_t awake_ms = esp_timer_get_time() / 1000;
    int64_t sleep_ms = (int64_t)PERIOD_S * 1000 - awake_ms;
    if (sleep_ms < 1000) {
        sleep_ms = 1000;
    }
#else
    ESP_LOGW(TAG, "cycle %" PRIu32 ": awake %d ms, then deep-sleep %d s, LIT %s, SD_CS_DRIVEN %d, LED_HOLD %d, RED_PROBE %d, LED_PRELOW %d",
             s_cycle, AWAKE_MS, SLEEP_S, hold_lit ? "held low" : "released", SD_CS_DRIVEN, LED_HOLD, RED_PROBE, LED_PRELOW);
    vTaskDelay(pdMS_TO_TICKS(AWAKE_MS));
    int64_t sleep_ms = (int64_t)SLEEP_S * 1000;
#endif

    /* Same state for the other control lines in every cycle: only LIT changes. */
    hold_level(PIN_TFT_CS, 1);  /* display deselected */
    hold_level(PIN_TFT_RST, 1); /* no reset (would wake the controller) */
    hold_level(PIN_SD_CS, 1);   /* card deselected: SD idle */
    /* Bus lines must not float: a floating CMOS input in the TFT or SD draws extra current. */
    hold_level(PIN_SPI_SCLK, 0); /* SPI mode 0 idle level */
    hold_level(PIN_SPI_MOSI, 0);
    hold_level(PIN_TFT_DC, 0);
#if LED_HOLD
    hold_level(PIN_LED, 0); /* WS2812 idle level: no noise clocked into the LED */
#endif
    if (hold_lit) {
        hold_level(PIN_TFT_LIT, 0);
    } else {
        gpio_config_t in = {.pin_bit_mask = 1ULL << PIN_TFT_LIT, .mode = GPIO_MODE_INPUT};
        gpio_config(&in); /* no pulls: the module's own pull-up decides */
    }

    esp_sleep_enable_timer_wakeup((uint64_t)sleep_ms * 1000ULL);
    esp_deep_sleep_start();
}
