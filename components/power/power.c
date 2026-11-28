#include "power.h"

#include "board.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "oplog.h"
#include "sdkconfig.h"
#include "status.h"

static const char *TAG = "power";

#ifdef CONFIG_ECONODE_LIGHT_SLEEP
#define LIGHT_SLEEP true
#else
#define LIGHT_SLEEP false
#endif

/* ---- supply level (RF19) ----------------------------------------------------------- */

#define DISCHARGE_STEP_US (10 * 1000 * 1000)
#define DISCHARGE_LOW_PCT 10

static esp_timer_handle_t s_batt_timer;
static uint8_t s_level = 100;

static void discharge_step(void *arg)
{
    s_level = s_level > DISCHARGE_LOW_PCT ? (uint8_t)(s_level - 1) : 100; /* "recharged" at the bottom */
    status_set_battery(s_level);
}

esp_err_t power_battery_simulate(uint8_t value)
{
    if (value > 100 && value != POWER_BATTERY_REAL && value != POWER_BATTERY_DISCHARGE) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_batt_timer == NULL) {
        const esp_timer_create_args_t args = {.callback = discharge_step, .name = "battery_sim"};
        esp_err_t err = esp_timer_create(&args, &s_batt_timer);
        if (err != ESP_OK) {
            return err;
        }
    }
    esp_timer_stop(s_batt_timer); /* not running is fine */
    if (value == POWER_BATTERY_DISCHARGE) {
        s_level = 100;
        esp_timer_start_periodic(s_batt_timer, DISCHARGE_STEP_US);
    } else {
        s_level = value == POWER_BATTERY_REAL ? 100 : value;
    }
    status_set_battery(s_level);
    ESP_LOGI(TAG, "battery level: %s (%u %%)",
             value == POWER_BATTERY_REAL ? "real" : value == POWER_BATTERY_DISCHARGE ? "simulated discharge"
                                                                                     : "simulated",
             s_level);
    return ESP_OK;
}

esp_err_t power_init(void)
{
#ifndef CONFIG_PM_ENABLE
    ESP_LOGW(TAG, "CONFIG_PM_ENABLE is off: no power management");
    return ESP_ERR_NOT_SUPPORTED;
#else
    board_keep_pins_in_sleep();
    const esp_pm_config_t cfg = {
        .max_freq_mhz = CONFIG_ECONODE_PM_MAX_MHZ,
        .min_freq_mhz = CONFIG_ECONODE_PM_MIN_MHZ,
        .light_sleep_enable = LIGHT_SLEEP,
    };
    esp_err_t err = esp_pm_configure(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_pm_configure failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "DFS %d-%d MHz, automatic light-sleep %s", CONFIG_ECONODE_PM_MIN_MHZ,
             CONFIG_ECONODE_PM_MAX_MHZ, LIGHT_SLEEP ? "on" : "off");
    oplog_write('I', "power", "pm: %d-%d MHz, light-sleep %s", CONFIG_ECONODE_PM_MIN_MHZ,
                CONFIG_ECONODE_PM_MAX_MHZ, LIGHT_SLEEP ? "on" : "off");
    return ESP_OK;
#endif
}
