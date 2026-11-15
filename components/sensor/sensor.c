#include "sensor.h"

#include "board.h"
#include "config.h"
#include "databus.h"
#include "dht20.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "status.h"

static const char *TAG = "sensor";

#define SENSOR_STACK 3072
#define SENSOR_PRIO 5 /* highest of the application tasks: the period must be kept */

static TaskHandle_t s_task;
static esp_timer_handle_t s_timer;

#define EVT_SAMPLE (1u << 0) /* the period timer fired */
#define EVT_PERIOD (1u << 1) /* the sampling period was changed */

/*
 * The period is kept by an esp_timer, not by FreeRTOS ticks. With automatic light-sleep and
 * tickless idle, the tick count was measured running ~13 % slower than real time (2.27 s
 * between samples for a 2 s period); esp_timer follows the real clock and wakes the chip.
 */
static void on_timer(void *arg)
{
    xTaskNotify(s_task, EVT_SAMPLE, eSetBits);
}

/* Runs in the context of whoever changed the config (e.g. the BLE task). */
static void on_config_change(config_key_t key, void *ctx)
{
    if (key == CONFIG_KEY_SAMPLE_PERIOD && s_task != NULL) {
        xTaskNotify(s_task, EVT_PERIOD, eSetBits);
    }
}

static void start_timer(void)
{
    esp_timer_stop(s_timer); /* not running is fine */
    esp_timer_start_periodic(s_timer, (uint64_t)config_get_sample_period_s() * 1000000ULL);
}

static void sensor_task(void *arg)
{
    uint32_t seq = 0;
    start_timer();

    for (;;) {
        sample_t s = {
            .seq = seq++,
            .timestamp_us = esp_timer_get_time(),
        };
        esp_err_t err = dht20_read(&s.temperature_c, &s.humidity_pct);
        if (err == ESP_OK) {
            s.status = SAMPLE_OK;
        } else {
            /* Failed reads are still published so consumers can show/log the error. */
            s.status = (err == ESP_ERR_INVALID_CRC) ? SAMPLE_ERR_CRC : SAMPLE_ERR_SENSOR;
            ESP_LOGW(TAG, "read failed: %s", esp_err_to_name(err));
        }
        status_set_sensor_ok(err == ESP_OK);
        databus_publish(&s);

        /* A new period applies at once: going from 3600 s to 1 s does not wait an hour. */
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, portMAX_DELAY);
        if (bits & EVT_PERIOD) {
            start_timer();
        }
    }
}

esp_err_t sensor_start(void)
{
    esp_err_t err = dht20_init(board_i2c_bus());
    if (err != ESP_OK) {
        /* Keep going: the task will publish samples flagged as errors. */
        ESP_LOGE(TAG, "DHT20 init failed: %s", esp_err_to_name(err));
    }

    const esp_timer_create_args_t timer_args = {.callback = on_timer, .name = "sample"};
    err = esp_timer_create(&timer_args, &s_timer);
    if (err != ESP_OK) {
        return err;
    }
    if (xTaskCreate(sensor_task, "sensor", SENSOR_STACK, NULL, SENSOR_PRIO, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return config_add_listener(on_config_change, NULL);
}
