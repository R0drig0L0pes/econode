/**
 * @file status.h
 * @brief Global system state and the RGB status LED.
 *
 * Producers of state (sensor, storage, telemetry, ble, backlight) write it here;
 * readers (display, ble status characteristic) read it here. This lets the display show
 * the network state without including the network module (RNF7).
 *
 * LED colour, by priority (docs/adr/0010-estado-global-e-led.md):
 *   red = error > blue = provisioning > yellow = transmitting > green = normal.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    NET_DISABLED = 0, /**< no network configuration or telemetry disabled */
    NET_CONNECTING,   /**< Wi-Fi not associated yet */
    NET_WIFI_UP,      /**< IP obtained, broker not connected */
    NET_ONLINE,       /**< connected to the broker */
} status_net_t;

typedef enum {
    BLE_OFF = 0,
    BLE_ADVERTISING,
    BLE_CONNECTED,
    BLE_SECURED, /**< connection encrypted and authenticated */
} status_ble_t;

/** Snapshot of the whole state. */
typedef struct {
    bool sensor_ok;
    bool sd_ok;
    status_net_t net;
    bool net_fault;      /**< broker unreachable after repeated attempts */
    status_ble_t ble;
    bool provisioning;
    uint32_t passkey;    /**< pairing code to display, 0 if none */
    uint8_t brightness;  /**< backlight, 0-100 % */
    bool time_synced;
    uint32_t backlog;    /**< telemetry readings not yet confirmed by the server */
    uint8_t battery;     /**< supply level reported over BLE and telemetry (RF19), 0-100 % */
} status_t;

typedef void (*status_listener_t)(void *ctx);

/** Create the state and start the LED task. Call early: everything else may report into it. */
esp_err_t status_init(void);

void status_get(status_t *out);

void status_set_sensor_ok(bool ok);
void status_set_sd_ok(bool ok);
void status_set_net(status_net_t net);
void status_set_net_fault(bool fault);
void status_set_ble(status_ble_t ble);
void status_set_provisioning(bool on);
void status_set_passkey(uint32_t passkey);
void status_set_brightness(uint8_t percent);
void status_set_time_synced(bool synced);
void status_set_backlog(uint32_t count);
void status_set_battery(uint8_t percent);

/** Show yellow on the LED for a short moment (one publication). */
void status_pulse_tx(void);

/**
 * @brief Register a callback run after any change (in the context of the caller of the
 *        setter). Keep it short: typically notify a task. Register during start-up only.
 */
esp_err_t status_add_listener(status_listener_t cb, void *ctx);
