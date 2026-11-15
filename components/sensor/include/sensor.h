/**
 * @file sensor.h
 * @brief Periodic temperature/humidity acquisition (DHT20).
 *
 * A dedicated FreeRTOS task reads the sensor every config_get_sample_period_s()
 * seconds and hands each sample to databus_publish(). The period is re-read on every
 * cycle, and a change notified by the config module wakes the task immediately, so a
 * new period (e.g. written over BLE) applies without waiting for the old one to end.
 */
#pragma once

#include "esp_err.h"

/** Initialise the DHT20 and start the acquisition task. Requires board, config and databus. */
esp_err_t sensor_start(void);
