#include "status.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "sdkconfig.h"

static const char *TAG = "status";

#define MAX_LISTENERS 6
#define LED_TASK_STACK 2560
#define LED_TASK_PRIO 1
#define TX_PULSE_MS 200     /* long enough to be seen, see RF3 */
#define LED_LEVEL 24        /* 0-255: the on-board LED is bright, keep it low to save power */

/* USB-powered: the supply reads 100 % unless a simulation is active (RF19, power.h). */
static status_t s_state = {.sensor_ok = true, .sd_ok = true, .battery = 100};
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_led_task;
static led_strip_handle_t s_strip;
static volatile TickType_t s_tx_until;

static struct {
    status_listener_t cb;
    void *ctx;
} s_listeners[MAX_LISTENERS];
static size_t s_num_listeners;

/* ---- LED ----------------------------------------------------------------------------- */

typedef enum { LED_GREEN, LED_YELLOW, LED_BLUE, LED_RED } led_colour_t;

static led_colour_t pick_colour(const status_t *st, bool tx)
{
    /* Provisioning outranks a network fault: the fault is the consequence of the missing or
     * wrong credentials, and blue is what tells the operator to connect over BLE (RF3, RF10). */
    if (!st->sensor_ok || !st->sd_ok) {
        return LED_RED;
    }
    if (st->provisioning) {
        return LED_BLUE;
    }
    if (st->net_fault) {
        return LED_RED;
    }
    return tx ? LED_YELLOW : LED_GREEN;
}

static void led_show(led_colour_t c)
{
    if (s_strip == NULL) {
        return;
    }
    static const uint8_t rgb[][3] = {
        [LED_GREEN] = {0, LED_LEVEL, 0},
        [LED_YELLOW] = {LED_LEVEL, LED_LEVEL * 3 / 4, 0},
        [LED_BLUE] = {0, 0, LED_LEVEL},
        [LED_RED] = {LED_LEVEL, 0, 0},
    };
    led_strip_set_pixel(s_strip, 0, rgb[c][0], rgb[c][1], rgb[c][2]);
    led_strip_refresh(s_strip);
}

static void led_task(void *arg)
{
    int shown = -1;
    for (;;) {
        status_t st;
        status_get(&st);
        TickType_t now = xTaskGetTickCount();
        bool tx = (int32_t)(s_tx_until - now) > 0;
        led_colour_t c = pick_colour(&st, tx);
        if ((int)c != shown) {
            led_show(c);
            shown = (int)c;
        }
        /* Sleep until something changes, or until the yellow pulse must end. */
        ulTaskNotifyTake(pdTRUE, tx ? (s_tx_until - now) : portMAX_DELAY);
    }
}

static esp_err_t led_init(void)
{
    const led_strip_config_t strip_cfg = {
        .strip_gpio_num = CONFIG_ECONODE_LED_GPIO,
        .max_leds = 1,
        .led_model = LED_MODEL_WS2812,
        .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
    };
    const led_strip_rmt_config_t rmt_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
    };
    return led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &s_strip);
}

/* ---- state ------------------------------------------------------------------------- */

static void changed(void)
{
    if (s_led_task) {
        xTaskNotifyGive(s_led_task);
    }
    for (size_t i = 0; i < s_num_listeners; i++) {
        s_listeners[i].cb(s_listeners[i].ctx);
    }
}

/* Generates a setter that only notifies when the value really changes. */
#define DEFINE_SETTER(fn, type, field)              \
    void fn(type v)                                 \
    {                                               \
        if (s_lock == NULL) {                       \
            return;                                 \
        }                                           \
        xSemaphoreTake(s_lock, portMAX_DELAY);      \
        bool diff = s_state.field != v;             \
        s_state.field = v;                          \
        xSemaphoreGive(s_lock);                     \
        if (diff) {                                 \
            changed();                              \
        }                                           \
    }

DEFINE_SETTER(status_set_sensor_ok, bool, sensor_ok)
DEFINE_SETTER(status_set_sd_ok, bool, sd_ok)
DEFINE_SETTER(status_set_net, status_net_t, net)
DEFINE_SETTER(status_set_net_fault, bool, net_fault)
DEFINE_SETTER(status_set_ble, status_ble_t, ble)
DEFINE_SETTER(status_set_provisioning, bool, provisioning)
DEFINE_SETTER(status_set_passkey, uint32_t, passkey)
DEFINE_SETTER(status_set_brightness, uint8_t, brightness)
DEFINE_SETTER(status_set_time_synced, bool, time_synced)
DEFINE_SETTER(status_set_backlog, uint32_t, backlog)
DEFINE_SETTER(status_set_battery, uint8_t, battery)

void status_get(status_t *out)
{
    if (s_lock == NULL) {
        *out = s_state;
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_state;
    xSemaphoreGive(s_lock);
}

void status_pulse_tx(void)
{
    s_tx_until = xTaskGetTickCount() + pdMS_TO_TICKS(TX_PULSE_MS);
    if (s_led_task) {
        xTaskNotifyGive(s_led_task);
    }
}

esp_err_t status_add_listener(status_listener_t cb, void *ctx)
{
    if (cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_num_listeners >= MAX_LISTENERS) {
        return ESP_ERR_NO_MEM;
    }
    s_listeners[s_num_listeners].cb = cb;
    s_listeners[s_num_listeners].ctx = ctx;
    s_num_listeners++;
    return ESP_OK;
}

esp_err_t status_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = led_init();
    if (err != ESP_OK) {
        /* Not fatal: the rest of the system keeps working without the LED. */
        ESP_LOGE(TAG, "LED init failed: %s", esp_err_to_name(err));
    }
    if (xTaskCreate(led_task, "led", LED_TASK_STACK, NULL, LED_TASK_PRIO, &s_led_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
