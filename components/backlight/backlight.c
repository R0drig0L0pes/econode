#include "backlight.h"

#include <stdlib.h>
#include "driver/ledc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "status.h"

static const char *TAG = "backlight";

#define FAST_PERIOD_MS 100   /* while the knob is being turned: smooth response */
#define SLOW_PERIOD_MS 1000  /* knob still: ten times fewer wake-ups (RF11) */
#define FAST_FOR_MS 3000     /* stay fast for a while after the last change */
#define TASK_STACK 2560
#define TASK_PRIO 1
#define PWM_FREQ_HZ 5000
#define PWM_BITS LEDC_TIMER_10_BIT
#define PWM_MAX ((1 << 10) - 1)
#define ADC_MAX 4095
#define HYSTERESIS_PCT 2
#define OFF_BELOW_PCT 3

static adc_oneshot_unit_handle_t s_adc;
static adc_channel_t s_channel;

/* Prefer the RC_FAST clock so the PWM keeps running while the chip is in light-sleep. */
static esp_err_t pwm_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = PWM_BITS,
        .freq_hz = PWM_FREQ_HZ,
        .clk_cfg = LEDC_USE_RC_FAST_CLK,
    };
    ledc_channel_config_t ch = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .gpio_num = CONFIG_ECONODE_TFT_BL_GPIO,
        .duty = PWM_MAX, /* full brightness until the first reading */
        .sleep_mode = LEDC_SLEEP_MODE_KEEP_ALIVE,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err == ESP_OK) {
        err = ledc_channel_config(&ch);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RC_FAST PWM unavailable (%s), backlight may blink in light-sleep",
                 esp_err_to_name(err));
        timer.clk_cfg = LEDC_AUTO_CLK;
        ch.sleep_mode = LEDC_SLEEP_MODE_NO_ALIVE_NO_PD;
        err = ledc_timer_config(&timer);
        if (err == ESP_OK) {
            err = ledc_channel_config(&ch);
        }
    }
    return err;
}

static esp_err_t adc_init(void)
{
    adc_unit_t unit;
    esp_err_t err = adc_oneshot_io_to_channel(CONFIG_ECONODE_POT_GPIO, &unit, &s_channel);
    if (err != ESP_OK) {
        return err;
    }
    const adc_oneshot_unit_init_cfg_t unit_cfg = {.unit_id = unit};
    err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) {
        return err;
    }
    const adc_oneshot_chan_cfg_t ch_cfg = {
        .atten = ADC_ATTEN_DB_12, /* full 0-3.3 V range of the potentiometer */
        .bitwidth = ADC_BITWIDTH_12,
    };
    return adc_oneshot_config_channel(s_adc, s_channel, &ch_cfg);
}

static void backlight_task(void *arg)
{
    int applied = -100; /* forces the first update */
    TickType_t last_change = xTaskGetTickCount();
    for (;;) {
        int raw = 0;
        if (adc_oneshot_read(s_adc, s_channel, &raw) == ESP_OK) {
            int pct = raw * 100 / ADC_MAX;
            if (pct < OFF_BELOW_PCT) {
                pct = 0;
            }
            if (abs(pct - applied) >= HYSTERESIS_PCT || (pct == 0 && applied != 0)) {
                ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)pct * PWM_MAX / 100);
                ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
                applied = pct;
                last_change = xTaskGetTickCount();
                status_set_brightness((uint8_t)pct);
            }
        }
        bool turning = xTaskGetTickCount() - last_change < pdMS_TO_TICKS(FAST_FOR_MS);
        vTaskDelay(pdMS_TO_TICKS(turning ? FAST_PERIOD_MS : SLOW_PERIOD_MS));
    }
}

esp_err_t backlight_start(void)
{
    esp_err_t err = pwm_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "PWM init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = adc_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC init failed: %s", esp_err_to_name(err));
        return err;
    }
    if (xTaskCreate(backlight_task, "backlight", TASK_STACK, NULL, TASK_PRIO, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
