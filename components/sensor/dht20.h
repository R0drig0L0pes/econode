/* Private DHT20 driver (I2C address 0x38). Not part of the public sensor interface. */
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

/** Attach the sensor to the bus, wait for power-up and initialise its registers if needed. */
esp_err_t dht20_init(i2c_master_bus_handle_t bus);

/**
 * @brief Trigger a measurement and read it (blocks ~80 ms).
 * @return ESP_OK, ESP_ERR_INVALID_CRC, ESP_ERR_TIMEOUT (still busy) or an I2C error.
 */
esp_err_t dht20_read(float *temperature_c, float *humidity_pct);
