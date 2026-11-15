/**
 * @file board.h
 * @brief Board support: pin map (from Kconfig) and the buses shared by several modules.
 *
 * The I2C and SPI buses are created once here so that no functional module has to know
 * which other modules share the same bus (see docs/adr/0005-board-owns-shared-buses.md).
 * Pin numbers are available to every module as CONFIG_ECONODE_* symbols.
 */
#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "driver/spi_common.h"
#include "freertos/FreeRTOS.h"

/** SPI host shared by the microSD card and the TFT. */
#define BOARD_SPI_HOST SPI2_HOST

/**
 * @brief Initialise the shared I2C and SPI buses and park the TFT chip select high.
 *
 * Must be called once, before any module that uses a bus.
 */
esp_err_t board_init(void);

/** @return Handle of the I2C master bus (valid after board_init()). */
i2c_master_bus_handle_t board_i2c_bus(void);

/** @return GPIO of the microSD chip select. */
int board_sd_cs_gpio(void);

/**
 * @brief Take exclusive use of the shared SPI bus for a composite operation
 *        (a whole file operation on the card, a whole frame on the TFT).
 *
 * Individual SPI transactions are already serialised by the driver; this lock keeps
 * multi-transaction operations from interleaving (docs/adr/0006-mutex-barramento-spi.md).
 * Never call it while already holding it.
 *
 * @return ESP_OK, or ESP_ERR_TIMEOUT if the bus was not obtained in time.
 */
esp_err_t board_spi_lock(TickType_t timeout);
void board_spi_unlock(void);

/**
 * @brief Keep the configuration of the TFT, card and backlight pins during light-sleep.
 *
 * By default ESP-IDF isolates every GPIO in light-sleep; that would switch off the
 * backlight and leave the chip selects floating each time the chip naps.
 */
void board_keep_pins_in_sleep(void);
