/* Private minimal driver for the ST7735S 160x80 panel (landscape). */
#pragma once

#include <stdint.h>
#include "esp_err.h"

#define ST7735_W 160
#define ST7735_H 80

/** Add the panel to the shared SPI bus, reset it and run the init sequence. */
esp_err_t st7735_init(void);

/**
 * @brief Send a full frame. Pixels are RGB565 already byte-swapped (big-endian on the wire)
 *        and the buffer must be DMA-capable. Takes the shared SPI bus lock.
 */
esp_err_t st7735_flush(const uint16_t *frame);
