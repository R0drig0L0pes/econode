/**
 * @file display.h
 * @brief TFT user interface (RF2): boot screen, readings, network and BLE state.
 *
 * Data consumer: it receives the latest sample from the databus and reads everything
 * else from config and status, never from the network or BLE modules (RNF7).
 *
 * Screens:
 *  - boot (a few seconds): node_id, topic base and GATT service UUID (spec 2.1.3);
 *  - main: temperature, humidity, clock, network / BLE / card state;
 *  - provisioning: instructions and, while pairing, the BLE passkey.
 * Credentials are never shown (RNF6): this module does not even read them.
 */
#pragma once

#include "esp_err.h"

/** Initialise the panel, show the boot screen and start the UI task. */
esp_err_t display_start(void);
