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
#define CONFIG_PSK_ID_MAX_LEN   64  /* DTLS PSK identity (RF15), excluding '\0' */
#define CONFIG_PSK_MAX_LEN      64  /* DTLS PSK key bytes (RF15) */

/** Identifies which group of parameters changed, for listeners. */
typedef enum {
    CONFIG_KEY_SAMPLE_PERIOD,
    CONFIG_KEY_WIFI,
    CONFIG_KEY_TELEMETRY_URI,
    CONFIG_KEY_RESULT, /**< a change was applied, rejected, confirmed or reverted (for the echo) */
} config_key_t;

/** Where a change came from (RF7'). The public setters are the GATT source. */
typedef enum {
    CONFIG_SRC_GATT,
    CONFIG_SRC_MQTT,
    CONFIG_SRC_COAP,
} config_source_t;

/** Outcome of the last change, reported in the echo (RF7'). */
typedef enum {
    CONFIG_RESULT_NONE,      /**< no change since start-up */
    CONFIG_RESULT_APPLIED,   /**< applied and saved */
    CONFIG_RESULT_REJECTED,  /**< failed validation, nothing applied */
    CONFIG_RESULT_TRIAL,     /**< new network settings on trial, waiting for the server */
    CONFIG_RESULT_CONFIRMED, /**< the server was reached with the new network settings */
    CONFIG_RESULT_REVERTED,  /**< not reached in time: the previous network settings are back */
} config_result_t;

/** A change of network settings must reach the server within this time, or it is reverted. */
#define CONFIG_TRIAL_S 60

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
esp_err_t config_get_telemetry_uri(char *buf, size_t len); /**< SECRET: may hold user:password */
/** The telemetry URI with any userinfo replaced by "***", safe to show or send (RNF6'). */
esp_err_t config_get_telemetry_uri_public(char *buf, size_t len);
esp_err_t config_get_topic_base(char *buf, size_t len);

/**
 * @brief DTLS PSK for coaps:// (RF15). SECRET: never log, display or send (RNF6').
 * @return ESP_ERR_NOT_FOUND if no PSK is configured.
 */
esp_err_t config_get_psk(char *identity, size_t id_len, uint8_t *key, size_t key_size, size_t *key_len);

/** @return true if an SSID is configured. Used to decide whether to enter provisioning. */
bool config_has_network(void);

/* ---- Setters (validate, apply in memory, notify listeners) ------------------------ */

esp_err_t config_set_sample_period_s(uint32_t period_s);
esp_err_t config_set_wifi_credentials(const char *ssid, const char *password);
esp_err_t config_set_telemetry_uri(const char *uri);
/** Set the DTLS PSK (GATT only). On trial when coaps:// is in use, like the other network settings. */
esp_err_t config_set_psk(const char *identity, const uint8_t *key, size_t key_len);

/**
 * @brief Apply a change received over the telemetry channel (RF7').
 *
 * @p json is an object with "period_s" and/or "uri". Every field is validated before any is
 * applied: one invalid or unknown field (including Wi-Fi credentials, which are only accepted
 * over the authenticated GATT link) rejects the whole message. The caller saves the result
 * with config_persist().
 *
 * @return ESP_OK if applied, ESP_ERR_INVALID_ARG if rejected (the reason goes in the echo).
 */
esp_err_t config_apply_json(const char *json, size_t len, config_source_t src);

/*
 * Trial of new network settings (RF7'). Changing the Wi-Fi credentials or the telemetry URI
 * while both are set starts a trial: the previous values are kept, and config_persist() keeps
 * writing them, so a reboot during the trial returns to the settings known to work. The
 * telemetry module ends the trial: commit when the server is reached, revert after
 * CONFIG_TRIAL_S. Further changes during a trial keep the same previous values.
 */
bool config_trial_active(void);
void config_trial_commit(void); /**< keep the new settings and save them */
void config_trial_revert(void); /**< restore the previous settings and notify the listeners */

/**
 * @brief Current configuration as JSON for the echo over the telemetry channel (RF7').
 *
 * Only non-sensitive fields: no SSID, password or full URI (RNF6'); the URI is reduced to its
 * scheme and the credentials to whether they are configured.
 */
esp_err_t config_echo_json(char *buf, size_t len);

/** @brief Persist the current configuration to the file passed to config_init(). */
esp_err_t config_persist(void); /* not config_save: that name is taken by the Bluetooth stack */

/**
 * @brief Register a callback invoked after a setter changes a value.
 *
 * Called in the context of the task that called the setter; keep it short
 * (e.g. notify a task) and do not call config setters from it.
 */
esp_err_t config_add_listener(config_listener_t cb, void *ctx);
