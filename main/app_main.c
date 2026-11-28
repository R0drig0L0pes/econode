/**
 * EcoNode - autonomous environmental monitoring node (ESP32-C6).
 *
 * app_main only wires the modules together and defines the start-up order;
 * all functionality lives in components/. Failures of optional parts (card, display,
 * network) are logged and the node keeps running with what it has (RNF2).
 */
#include <inttypes.h>
#include "backlight.h"
#include "ble.h"
#include "board.h"
#include "config.h"
#include "databus.h"
#include "datalog.h"
#include "display.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "oplog.h"
#include "power.h"
#include "sensor.h"
#include "status.h"
#include "storage.h"
#include "telemetry.h"

static const char *TAG = "main";

#define CONFIG_FILE "config.json"

static void init_nvs(void)
{
    /* NVS holds the radio calibration and the BLE bonds (never the Wi-Fi credentials). */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

/* Report a failed optional module without stopping the boot. */
static void check(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: %s", what, esp_err_to_name(err));
        oplog_write('E', "main", "%s failed: %s", what, esp_err_to_name(err));
    }
}

void app_main(void)
{
    init_nvs();
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(board_init());
    ESP_ERROR_CHECK(status_init());

    if (storage_init() != ESP_OK) {
        ESP_LOGE(TAG, "no microSD card: running on built-in defaults");
    }
    ESP_ERROR_CHECK(oplog_init());
    oplog_write('I', "main", "boot, reset reason %d", (int)esp_reset_reason());

    if (config_init(CONFIG_FILE) != ESP_OK) {
        oplog_write('E', "main", "config.json missing or invalid: using defaults");
    } else {
        oplog_write('I', "main", "config v%d loaded, node_id %u, period %" PRIu32 " s",
                    config_get_config_version(), config_get_node_id(), config_get_sample_period_s());
    }

    ESP_ERROR_CHECK(databus_init());

    /* Consumers subscribe before the producer starts, so no sample is missed. */
    check("display", display_start()); /* shows node_id, topics and UUID at boot */
    check("datalog", datalog_start());
    /* BLE first: its radio init must not overlap the Wi-Fi start of the telemetry task. */
    check("ble", ble_start());
    check("telemetry", telemetry_start());

    ESP_ERROR_CHECK(sensor_start());
    check("backlight", backlight_start());
    check("power", power_init());

    ESP_LOGI(TAG, "EcoNode %u running", config_get_node_id());
}
