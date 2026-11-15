/**
 * @file config.h
 * @brief System configuration, backed by a JSON file on the microSD card.
 *
 * Rules (see docs/adr/0004-config-access-model.md):
 *  - Modules never cache configuration values at start-up; they call the getters
 *    every time they need a value, so a change made at run time (e.g. over BLE)
 *    takes effect without a reboot.
 *  - All accessors are thread-safe.
 *  - Secrets (Wi-Fi password) are never logged by this module and must never be
 *    logged or displayed by callers.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/** Version of the config file layout this firmware understands. */
#define CONFIG_FILE_VERSION 1

#define CONFIG_SAMPLE_PERIOD_MIN_S 1
#define CONFIG_SAMPLE_PERIOD_MAX_S 3600

#define CONFIG_SSID_MAX_LEN     32  /* 802.11 limit, excluding '\0' */
#define CONFIG_PASSWORD_MAX_LEN 64  /* WPA2 limit, excluding '\0' */
#define CONFIG_URI_MAX_LEN      128
#define CONFIG_TOPIC_MAX_LEN    64
#define CONFIG_UUID_STR_LEN     36
#define CONFIG_NAME_MAX_LEN     29  /* fits a BLE advertising packet */

/** Identifies which group of parameters changed, for listeners. */
typedef enum {
    CONFIG_KEY_SAMPLE_PERIOD,
    CONFIG_KEY_WIFI,
    CONFIG_KEY_TELEMETRY_URI,
} config_key_t;

typedef void (*config_listener_t)(config_key_t key, void *ctx);

/**
 * @brief Load the configuration from a JSON file.
 *
 * If the file is missing or invalid, built-in defaults are used and an error is
 * returned; the getters are always usable afterwards. Invalid individual fields are
 * rejected (default kept) and reported in the log.
 *
 * @param name File name on the card, e.g. "config.json" (read through the storage service).
 */
esp_err_t config_init(const char *name);

/* ---- Getters --------------------------------------------------------------------- */

int      config_get_config_version(void);
uint16_t config_get_node_id(void);
uint32_t config_get_sample_period_s(void);

/** String getters copy into a caller buffer; return ESP_ERR_INVALID_SIZE if it is too small. */
esp_err_t config_get_gatt_uuid(char *buf, size_t len);
esp_err_t config_get_ble_name(char *buf, size_t len);
esp_err_t config_get_wifi_ssid(char *buf, size_t len);
esp_err_t config_get_wifi_password(char *buf, size_t len); /**< SECRET: never log or display */
esp_err_t config_get_telemetry_uri(char *buf, size_t len);
esp_err_t config_get_topic_base(char *buf, size_t len);

/** @return true if an SSID is configured. Used to decide whether to enter provisioning. */
bool config_has_network(void);

/* ---- Setters (validate, apply in memory, notify listeners) ------------------------ */

esp_err_t config_set_sample_period_s(uint32_t period_s);
esp_err_t config_set_wifi_credentials(const char *ssid, const char *password);
esp_err_t config_set_telemetry_uri(const char *uri);

/** @brief Persist the current configuration to the file passed to config_init(). */
esp_err_t config_persist(void); /* not config_save: that name is taken by the Bluetooth stack */

/**
 * @brief Register a callback invoked after a setter changes a value.
 *
 * Called in the context of the task that called the setter; keep it short
 * (e.g. notify a task) and do not call config setters from it.
 */
esp_err_t config_add_listener(config_listener_t cb, void *ctx);
