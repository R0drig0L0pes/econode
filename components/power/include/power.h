/**
 * @file power.h
 * @brief Energy-saving strategy (RF11), see docs/adr/0011-estrategia-energia.md.
 *
 * Dynamic frequency scaling plus automatic light-sleep: whenever every task is blocked
 * (which is almost always, since all of them are event-driven), FreeRTOS tickless idle
 * lets the chip nap until the next timer or radio event. Deep-sleep is not used because
 * the BLE interface must stay available and a deep-sleep wake-up costs a full boot.
 *
 * Other contributions live in their modules: Wi-Fi modem sleep (telemetry), slow BLE
 * advertising outside provisioning (ble), backlight off at the bottom of the potentiometer
 * (backlight), dim status LED (status).
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"

/** Apply the power-management configuration. Call last, after every driver is up. */
esp_err_t power_init(void);

/*
 * Supply level (RF19). The node has no battery and is powered by USB, so the real level is
 * 100 %. To demonstrate the Battery Service, a level can be simulated; the value goes to the
 * status module, which BLE (0x180F) and telemetry read.
 */
#define POWER_BATTERY_REAL 0xFF      /**< USB supply: report 100 % */
#define POWER_BATTERY_DISCHARGE 0xFE /**< simulated discharge: -1 % every 10 s, recharged to 100 % at 10 % */

/**
 * @brief Choose the reported level: 0-100 for a fixed simulated value, or one of the modes above.
 * @return ESP_ERR_INVALID_ARG for any other value.
 */
esp_err_t power_battery_simulate(uint8_t value);
