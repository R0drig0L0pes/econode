#include "dht20.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DHT20_ADDR 0x38
#define DHT20_SCL_HZ 100000
#define I2C_TIMEOUT_MS 50
#define STATUS_BUSY 0x80
#define STATUS_CALIBRATED 0x18

static i2c_master_dev_handle_t s_dev;

/* Waits at least @p ms. With a 10 ms tick, vTaskDelay(pdMS_TO_TICKS(5)) would not wait at
 * all, and vTaskDelay(n) can return up to one tick early: round up and add one tick. */
static void delay_ms(uint32_t ms)
{
    vTaskDelay((ms + portTICK_PERIOD_MS - 1) / portTICK_PERIOD_MS + 1);
}

static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFF; /* polynomial x^8 + x^5 + x^4 + 1 (0x31) */
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static esp_err_t read_status(uint8_t *status)
{
    return i2c_master_receive(s_dev, status, 1, I2C_TIMEOUT_MS);
}

/* Register initialisation routine from the manufacturer's sample code. */
static esp_err_t reset_register(uint8_t reg)
{
    uint8_t cmd[3] = {reg, 0x00, 0x00};
    uint8_t val[3];
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    delay_ms(5);
    err = i2c_master_receive(s_dev, val, sizeof(val), I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    delay_ms(10);
    uint8_t wr[3] = {(uint8_t)(0xB0 | reg), val[1], val[2]};
    return i2c_master_transmit(s_dev, wr, sizeof(wr), I2C_TIMEOUT_MS);
}

esp_err_t dht20_init(i2c_master_bus_handle_t bus)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = DHT20_ADDR,
        .scl_speed_hz = DHT20_SCL_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_dev);
    if (err != ESP_OK) {
        return err;
    }

    delay_ms(100); /* datasheet: >= 100 ms after power-up */

    uint8_t status;
    err = read_status(&status);
    if (err != ESP_OK) {
        return err;
    }
    if ((status & STATUS_CALIBRATED) != STATUS_CALIBRATED) {
        const uint8_t regs[] = {0x1B, 0x1C, 0x1E};
        for (size_t i = 0; i < sizeof(regs); i++) {
            err = reset_register(regs[i]);
            if (err != ESP_OK) {
                return err;
            }
        }
    }
    delay_ms(10);
    return ESP_OK;
}

esp_err_t dht20_read(float *temperature_c, float *humidity_pct)
{
    if (s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const uint8_t trigger[3] = {0xAC, 0x33, 0x00};
    esp_err_t err = i2c_master_transmit(s_dev, trigger, sizeof(trigger), I2C_TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    delay_ms(80);

    uint8_t d[7];
    for (int attempt = 0;; attempt++) {
        err = i2c_master_receive(s_dev, d, sizeof(d), I2C_TIMEOUT_MS);
        if (err != ESP_OK) {
            return err;
        }
        if (!(d[0] & STATUS_BUSY)) {
            break;
        }
        if (attempt == 3) {
            return ESP_ERR_TIMEOUT;
        }
        delay_ms(10);
    }
    if (crc8(d, 6) != d[6]) {
        return ESP_ERR_INVALID_CRC;
    }

    uint32_t srh = ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 4) | (d[3] >> 4);
    uint32_t st = ((uint32_t)(d[3] & 0x0F) << 16) | ((uint32_t)d[4] << 8) | d[5];
    *humidity_pct = (float)srh / 1048576.0f * 100.0f;
    *temperature_c = (float)st / 1048576.0f * 200.0f - 50.0f;
    return ESP_OK;
}
