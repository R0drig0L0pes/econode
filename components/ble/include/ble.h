/**
 * @file ble.h
 * @brief Bluetooth LE interface (RF8, RF9, RF10): NimBLE GATT server.
 *
 * Environmental Sensing Service (0x181A), no pairing needed:
 *   Temperature 0x2A6E  sint16, 0.01 degC, read + notify (0x8000 = unknown)
 *   Humidity    0x2A6F  uint16, 0.01 %,    read + notify (0xFFFF = unknown)
 *
 * Configuration service, UUID from config (E0C0DE00-0000-4000-8000-00000000XXXX).
 * Every value starts with a format-version byte (BLE_CFG_FORMAT_VERSION):
 *   E0C0DE01 sampling period   [v][u16 LE seconds]     read+write (encrypted, write authenticated)
 *   E0C0DE02 Wi-Fi SSID        [v][UTF-8, 1-32]        write only (authenticated)
 *   E0C0DE03 Wi-Fi password    [v][UTF-8, 0-64]        write only (authenticated)
 *   E0C0DE04 telemetry URI     [v][UTF-8]              read+write (encrypted, write authenticated)
 *   E0C0DE05 command           [v][op] 1=apply Wi-Fi+save, 2=restart   write (authenticated)
 *   E0C0DE06 node status       [v][net][prov][sd][sensor][time][backlog u16 LE]  read + notify
 *
 * Pairing: LE Secure Connections, Passkey Entry; the node displays the code on the TFT
 * (through status) and the bond is stored in NVS. Credentials are never readable,
 * logged or displayed (RNF6).
 */
#pragma once

#include "esp_err.h"

#define BLE_CFG_FORMAT_VERSION 1

/** Requires NVS, config and status. Subscribes to the databus for the ESS values. */
esp_err_t ble_start(void);
