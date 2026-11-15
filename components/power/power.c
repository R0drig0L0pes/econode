#include "power.h"

#include "board.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "oplog.h"
#include "sdkconfig.h"

static const char *TAG = "power";

#ifdef CONFIG_ECONODE_LIGHT_SLEEP
#define LIGHT_SLEEP true
#else
#define LIGHT_SLEEP false
#endif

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
