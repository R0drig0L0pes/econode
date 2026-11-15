#include "databus.h"

#include <inttypes.h>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/message_buffer.h"
#include "freertos/task.h"

static const char *TAG = "databus";

/*
 * Each message in a FreeRTOS message buffer takes sizeof(size_t) bytes of length
 * header plus the payload. Capacity is expressed in messages and converted to bytes;
 * the reasoning for 8 is in docs/adr/0002-message-buffer-sizing.md.
 */
#define BUFFER_CAPACITY_MSGS 8
#define BUFFER_BYTES (BUFFER_CAPACITY_MSGS * (sizeof(size_t) + sizeof(sample_t)))

#define MAX_SUBSCRIBERS 6
#define DISPATCHER_STACK 3072
#define DISPATCHER_PRIO 4 /* just below the sensor task */

/* Any date before this means the RTC was never set by SNTP. */
#define EPOCH_2025_S 1735689600LL

static MessageBufferHandle_t s_buffer;

static struct {
    QueueHandle_t queue;
    const char *name;
    TaskHandle_t notify;
    bool latest_only;
    uint32_t dropped;
} s_subs[MAX_SUBSCRIBERS];
static size_t s_num_subs;

/* Written only by the sensor task (single writer); 32-bit reads are atomic on the C6. */
static uint32_t s_published;
static uint32_t s_dropped_full;
static uint16_t s_dropped_pending;

static void dispatcher_task(void *arg)
{
    sample_t s;
    for (;;) {
        size_t n = xMessageBufferReceive(s_buffer, &s, sizeof(s), portMAX_DELAY);
        if (n != sizeof(s)) {
            ESP_LOGE(TAG, "unexpected message size %u", (unsigned)n);
            continue;
        }
        for (size_t i = 0; i < s_num_subs; i++) {
            if (s_subs[i].latest_only) {
                xQueueOverwrite(s_subs[i].queue, &s);
            } else if (xQueueSend(s_subs[i].queue, &s, 0) != pdTRUE) {
                s_subs[i].dropped++;
                ESP_LOGW(TAG, "consumer '%s' queue full, seq %" PRIu32 " not delivered",
                         s_subs[i].name, s.seq);
                continue;
            }
            if (s_subs[i].notify) {
                xTaskNotify(s_subs[i].notify, DATABUS_NOTIFY_BIT, eSetBits);
            }
        }
    }
}

esp_err_t databus_init(void)
{
    s_buffer = xMessageBufferCreate(BUFFER_BYTES);
    if (s_buffer == NULL) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "message buffer: %u bytes = %d samples of %u bytes (+%u header)",
             (unsigned)BUFFER_BYTES, BUFFER_CAPACITY_MSGS, (unsigned)sizeof(sample_t),
             (unsigned)sizeof(size_t));

    if (xTaskCreate(dispatcher_task, "dispatcher", DISPATCHER_STACK, NULL, DISPATCHER_PRIO, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool databus_publish(sample_t *sample)
{
    sample->format_version = SAMPLE_FORMAT_VERSION;
    sample->dropped = s_dropped_pending;

    /* Zero timeout: the acquisition period must never depend on the consumers. */
    if (xMessageBufferSend(s_buffer, sample, sizeof(*sample), 0) == 0) {
        s_dropped_full++;
        if (s_dropped_pending < UINT16_MAX) {
            s_dropped_pending++;
        }
        ESP_LOGW(TAG, "buffer full, sample seq %" PRIu32 " dropped", sample->seq);
        return false;
    }
    s_dropped_pending = 0;
    s_published++;
    return true;
}

static esp_err_t subscribe(QueueHandle_t queue, const char *name, TaskHandle_t notify, bool latest_only)
{
    if (queue == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_num_subs >= MAX_SUBSCRIBERS) {
        return ESP_ERR_NO_MEM;
    }
    s_subs[s_num_subs].queue = queue;
    s_subs[s_num_subs].name = name;
    s_subs[s_num_subs].notify = notify;
    s_subs[s_num_subs].latest_only = latest_only;
    s_subs[s_num_subs].dropped = 0;
    s_num_subs++;
    return ESP_OK;
}

esp_err_t databus_subscribe(QueueHandle_t queue, const char *name, TaskHandle_t notify)
{
    return subscribe(queue, name, notify, false);
}

esp_err_t databus_subscribe_latest(QueueHandle_t queue, const char *name, TaskHandle_t notify)
{
    if (queue == NULL || uxQueueSpacesAvailable(queue) != 1) {
        return ESP_ERR_INVALID_ARG; /* xQueueOverwrite only works on length-1 queues */
    }
    return subscribe(queue, name, notify, true);
}

void databus_get_stats(databus_stats_t *out)
{
    out->published = s_published;
    out->dropped_buffer_full = s_dropped_full;
    uint32_t total = 0;
    for (size_t i = 0; i < s_num_subs; i++) {
        total += s_subs[i].dropped;
    }
    out->dropped_consumers = total;
    out->buffer_free_bytes = s_buffer ? xMessageBufferSpacesAvailable(s_buffer) : 0;
}

int64_t sample_epoch_ms(const sample_t *sample)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    if (now.tv_sec < EPOCH_2025_S) {
        return 0;
    }
    int64_t now_ms = (int64_t)now.tv_sec * 1000 + now.tv_usec / 1000;
    int64_t age_ms = (esp_timer_get_time() - sample->timestamp_us) / 1000;
    return now_ms - age_ms;
}
