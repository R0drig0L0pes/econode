/**
 * @file databus.h
 * @brief Delivery of samples from the acquisition task to the rest of the system.
 *
 * Producer -> FreeRTOS Message Buffer -> dispatcher task -> one queue per consumer.
 *
 * - The Message Buffer is the mechanism assigned to the group (option B). A message
 *   buffer supports exactly one writer and one reader, so the only writer is the
 *   sensor task (via databus_publish()) and the only reader is the dispatcher task.
 * - Each consumer (storage, display, telemetry, BLE, ...) owns its own queue and
 *   registers it with databus_subscribe(). Consumers only depend on this header,
 *   never on each other (RNF7), and a slow consumer cannot delay the others.
 *
 * Sizing and full-buffer behaviour: docs/adr/0002-message-buffer-sizing.md.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

/** Version of the sample_t layout; travels with every sample to the outside world. */
#define SAMPLE_FORMAT_VERSION 1

typedef enum {
    SAMPLE_OK = 0,
    SAMPLE_ERR_SENSOR, /**< I2C error, sensor busy or not initialised */
    SAMPLE_ERR_CRC,    /**< CRC of the DHT20 frame did not match */
} sample_status_t;

/** One acquisition, with its metadata. 24 bytes. */
typedef struct {
    uint8_t format_version; /**< SAMPLE_FORMAT_VERSION */
    uint8_t status;         /**< sample_status_t; values are meaningless unless SAMPLE_OK */
    uint16_t dropped;       /**< samples lost just before this one because the buffer was full */
    uint32_t seq;           /**< increments on every acquisition attempt */
    int64_t timestamp_us;   /**< esp_timer_get_time() at acquisition */
    float temperature_c;
    float humidity_pct;
} sample_t;

typedef struct {
    uint32_t published;            /**< samples accepted into the message buffer */
    uint32_t dropped_buffer_full;  /**< samples rejected because the message buffer was full */
    uint32_t dropped_consumers;    /**< sum over consumers of samples their queue rejected */
    size_t buffer_free_bytes;      /**< current free space in the message buffer */
} databus_stats_t;

/** Create the message buffer and start the dispatcher task. Call before databus_publish(). */
esp_err_t databus_init(void);

/**
 * @brief Hand a sample to the rest of the system. Never blocks.
 *
 * Must only be called from the acquisition task (single writer). Fills in
 * sample->dropped. If the buffer is full the sample is discarded and counted.
 *
 * @return true if the sample was accepted, false if it was dropped.
 */
bool databus_publish(sample_t *sample);

/**
 * Task-notification bit set on a consumer's task after a sample is put in its queue,
 * when the consumer passed its task handle. It lets a task that waits for several kinds
 * of events (samples, config changes, status changes) block on one xTaskNotifyWait()
 * with no timeout, instead of waking up periodically to poll its queue (RF11).
 * Consumers must not use this bit for anything else.
 */
#define DATABUS_NOTIFY_BIT (1u << 31)

/**
 * @brief Register a consumer queue (item size must be sizeof(sample_t)).
 *
 * Call during start-up, before the acquisition task is started.
 * The dispatcher sends with zero timeout: if this queue is full, that consumer misses
 * the sample and the miss is counted; other consumers are unaffected.
 *
 * @param notify Task to signal with DATABUS_NOTIFY_BIT after each delivery, or NULL if the
 *               consumer simply blocks on the queue.
 */
esp_err_t databus_subscribe(QueueHandle_t queue, const char *name, TaskHandle_t notify);

/**
 * @brief Register a consumer that only cares about the most recent sample.
 *
 * @p queue must have length 1: the dispatcher overwrites its content
 * (xQueueOverwrite), so this consumer never misses the latest value and never counts
 * drops. Used by the display and the BLE notifications.
 */
esp_err_t databus_subscribe_latest(QueueHandle_t queue, const char *name, TaskHandle_t notify);

void databus_get_stats(databus_stats_t *out);

/**
 * @brief Wall-clock time of a sample in ms since the Unix epoch.
 * @return 0 while the clock has not been synchronised (SNTP).
 */
int64_t sample_epoch_ms(const sample_t *sample);
