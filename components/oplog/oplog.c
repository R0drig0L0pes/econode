#include "oplog.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "storage.h"

static const char *TAG = "oplog";

#define FILE_NAME "ops.log"
#define HEADER "format_version;epoch_ms;uptime_ms;level;module;message"
#define QUEUE_LEN 16
#define TASK_STACK 4096 /* FAT writes through the VFS need ~2 kB of stack */
#define TASK_PRIO 1
#define MSG_LEN 96
#define EPOCH_2025_S 1735689600LL

typedef struct {
    int64_t epoch_ms;
    int64_t uptime_ms;
    char level;
    char module[12];
    char msg[MSG_LEN];
} entry_t;

static QueueHandle_t s_queue;
static uint32_t s_dropped;

static void writer_task(void *arg)
{
    entry_t e;
    char line[MSG_LEN + 80];
    for (;;) {
        xQueueReceive(s_queue, &e, portMAX_DELAY);
        snprintf(line, sizeof(line), "%d;%" PRId64 ";%" PRId64 ";%c;%s;%s",
                 OPLOG_FORMAT_VERSION, e.epoch_ms, e.uptime_ms, e.level, e.module, e.msg);
        if (storage_append_line(FILE_NAME, line, HEADER) != ESP_OK) {
            s_dropped++; /* no card: the entry only exists in the console log */
        }
    }
}

esp_err_t oplog_init(void)
{
    s_queue = xQueueCreate(QUEUE_LEN, sizeof(entry_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(writer_task, "oplog", TASK_STACK, NULL, TASK_PRIO, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void oplog_write(char level, const char *module, const char *fmt, ...)
{
    if (s_queue == NULL) {
        return;
    }
    entry_t e = {.level = level, .uptime_ms = esp_timer_get_time() / 1000};
    struct timeval now;
    gettimeofday(&now, NULL);
    e.epoch_ms = now.tv_sec >= EPOCH_2025_S ? (int64_t)now.tv_sec * 1000 + now.tv_usec / 1000 : 0;
    snprintf(e.module, sizeof(e.module), "%s", module);

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e.msg, sizeof(e.msg), fmt, ap);
    va_end(ap);
    for (char *p = e.msg; *p; p++) {
        if (*p == ';' || *p == '\n') {
            *p = ','; /* keep one entry per line and the field separator unambiguous */
        }
    }
    if (xQueueSend(s_queue, &e, 0) != pdTRUE) {
        s_dropped++;
        ESP_LOGW(TAG, "queue full, entry dropped (%" PRIu32 " so far)", s_dropped);
    }
}
