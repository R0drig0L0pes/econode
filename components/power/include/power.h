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

#include "esp_err.h"

/** Apply the power-management configuration. Call last, after every driver is up. */
esp_err_t power_init(void);
