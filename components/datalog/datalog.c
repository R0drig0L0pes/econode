#include "datalog.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include "databus.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "storage.h"

static const char *TAG = "datalog";

#define FILE_NAME "readings.csv"
#define HEADER "format_version,seq,epoch_ms,uptime_ms,temp_c,hum_pct,status,dropped"
/* A card write takes up to a few hundred ms; 8 samples absorb a stall of 8 s at 1 s period. */
#define QUEUE_LEN 8
#define TASK_STACK 4096
#define TASK_PRIO 2
#define CSV_LINE_LEN 96
#define FLUSH_TICKS pdMS_TO_TICKS(CONFIG_ECONODE_DATALOG_FLUSH_S * 1000)

static QueueHandle_t s_queue;

/* Lines waiting to be written, separated by '\n' (only used by the datalog task). */
static char s_buf[CONFIG_ECONODE_DATALOG_MAX_LINES * CSV_LINE_LEN];
static size_t s_used;
static int s_lines;
static TickType_t s_first;
static uint32_t s_lost;

static void flush(void)
{
    if (s_lines == 0) {
        return;
    }
    /* One open/append/close for the whole batch: storage adds the final newline. */
    if (storage_append_line(FILE_NAME, s_buf, HEADER) != ESP_OK) {
        /* The storage service already flags the card error and retries the mount. */
        s_lost += (uint32_t)s_lines;
        ESP_LOGW(TAG, "%d lines not recorded (no card), %" PRIu32 " in total", s_lines, s_lost);
    }
    s_used = 0;
    s_lines = 0;
}

static void add_line(const sample_t *s)
{
    char line[CSV_LINE_LEN];
    int n = snprintf(line, sizeof(line), "%d,%" PRIu32 ",%" PRId64 ",%" PRId64 ",",
                     DATALOG_FORMAT_VERSION, s->seq, sample_epoch_ms(s), s->timestamp_us / 1000);
    if (s->status == SAMPLE_OK) {
        snprintf(line + n, sizeof(line) - n, "%.2f,%.2f,%u,%u",
                 (double)s->temperature_c, (double)s->humidity_pct, s->status, s->dropped);
    } else {
        snprintf(line + n, sizeof(line) - n, ",,%u,%u", s->status, s->dropped);
    }
    s_used += (size_t)snprintf(s_buf + s_used, sizeof(s_buf) - s_used, "%s%s", s_lines ? "\n" : "", line);
    if (s_lines++ == 0) {
        s_first = xTaskGetTickCount();
    }
}

static void datalog_task(void *arg)
{
    sample_t s;
    for (;;) {
        /* Sleep until a sample arrives or the oldest buffered line is due. */
        TickType_t wait = portMAX_DELAY;
#if CONFIG_ECONODE_DATALOG_FLUSH_S > 0
        if (s_lines > 0) {
            TickType_t age = xTaskGetTickCount() - s_first;
            wait = age >= FLUSH_TICKS ? 0 : FLUSH_TICKS - age;
        }
#endif
        if (xQueueReceive(s_queue, &s, wait) == pdTRUE) {
            add_line(&s);
        }
#if CONFIG_ECONODE_DATALOG_FLUSH_S > 0
        bool due = s_lines > 0 && xTaskGetTickCount() - s_first >= FLUSH_TICKS;
#else
        bool due = s_lines > 0; /* one card write per sample */
#endif
        if (due || s_lines >= CONFIG_ECONODE_DATALOG_MAX_LINES) {
            flush();
        }
    }
}

esp_err_t datalog_start(void)
{
    s_queue = xQueueCreate(QUEUE_LEN, sizeof(sample_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = databus_subscribe(s_queue, "datalog", NULL);
    if (err != ESP_OK) {
        return err;
    }
    if (xTaskCreate(datalog_task, "datalog", TASK_STACK, NULL, TASK_PRIO, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
