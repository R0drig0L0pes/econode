#include "display.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "config.h"
#include "databus.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "font5x7.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "st7735.h"
#include "status.h"

static const char *TAG = "display";

#define TASK_STACK 4096
#define TASK_PRIO 2
#define BOOT_SCREEN_MS 4000
#define EVT_STATUS (1u << 0) /* status changed; DATABUS_NOTIFY_BIT = new sample */

/* RGB565 colours */
#define C_BLACK 0x0000
#define C_WHITE 0xFFFF
#define C_GREY 0x8410
#define C_GREEN 0x07E0
#define C_RED 0xF800
#define C_YELLOW 0xFFE0
#define C_CYAN 0x07FF
#define C_BLUE 0x3A7F

static uint16_t *s_fb; /* 160x80, byte-swapped RGB565, DMA-capable */
static QueueHandle_t s_queue;
static TaskHandle_t s_task;

/* ---- drawing ------------------------------------------------------------------------ */

static inline uint16_t swap(uint16_t c)
{
    return (uint16_t)((c << 8) | (c >> 8)); /* the panel expects MSB first */
}

static void fill_rect(int x, int y, int w, int h, uint16_t colour)
{
    /* Clip once, then fill rows without per-pixel checks. */
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > ST7735_W ? ST7735_W : x + w, y1 = y + h > ST7735_H ? ST7735_H : y + h;
    uint16_t c = swap(colour);
    for (int j = y0; j < y1; j++) {
        uint16_t *row = &s_fb[j * ST7735_W];
        for (int i = x0; i < x1; i++) {
            row[i] = c;
        }
    }
}

static void clear(void)
{
    memset(s_fb, 0, ST7735_W * ST7735_H * sizeof(uint16_t)); /* black is 0x0000 */
}

/* Draws text with the 5x7 font; each character takes 6*scale pixels. Returns the end x. */
static int text(int x, int y, const char *s, uint16_t colour, int scale)
{
    for (; *s; s++) {
        uint8_t ch = (uint8_t)*s;
        if (ch < FONT_FIRST || ch > FONT_LAST) {
            ch = '?';
        }
        const uint8_t *g = FONT5X7[ch - FONT_FIRST];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (1 << row)) {
                    fill_rect(x + col * scale, y + row * scale, scale, scale, colour);
                }
            }
        }
        x += 6 * scale;
    }
    return x;
}

static int text_width(const char *s, int scale)
{
    return (int)strlen(s) * 6 * scale;
}

static bool flush(void)
{
    esp_err_t err = st7735_flush(s_fb);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "flush failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

/* ---- screens ------------------------------------------------------------------------ */

static void draw_boot(void)
{
    char buf[40];
    char uuid[CONFIG_UUID_STR_LEN + 1] = "";
    char topic[CONFIG_TOPIC_MAX_LEN + 1] = "";
    config_get_gatt_uuid(uuid, sizeof(uuid));
    config_get_topic_base(topic, sizeof(topic));

    clear();
    text(4, 2, "EcoNode", C_GREEN, 2);
    snprintf(buf, sizeof(buf), "cfg v%d", config_get_config_version());
    text(ST7735_W - text_width(buf, 1) - 2, 6, buf, C_GREY, 1);
    snprintf(buf, sizeof(buf), "node_id %u", config_get_node_id());
    text(4, 22, buf, C_WHITE, 1);
    text(4, 33, topic, C_CYAN, 1);
    text(4, 46, "GATT service UUID:", C_GREY, 1);
    /* 36 characters do not fit in 160 px: split after the third group. */
    if (strlen(uuid) == CONFIG_UUID_STR_LEN) {
        snprintf(buf, sizeof(buf), "%.18s", uuid);
        text(4, 57, buf, C_YELLOW, 1);
        text(4, 68, uuid + 19, C_YELLOW, 1);
    }
    flush();
}

/* Labels are at most 4 characters so the status bar fits in 160 px (6 px per character):
 * "NET:WIFI BLE:SEG" ends at x = 98 and "SD:OK" starts at x = 128. */
static const char *net_label(const status_t *st)
{
    if (st->net_fault) {
        return "ERRO";
    }
    switch (st->net) {
    case NET_ONLINE: return "OK";
    case NET_WIFI_UP: return "WIFI";
    case NET_CONNECTING: return "...";
    default: return "OFF";
    }
}

static const char *ble_label(status_ble_t b)
{
    switch (b) {
    case BLE_SECURED: return "SEG";  /* encrypted and authenticated */
    case BLE_CONNECTED: return "LIG";
    case BLE_ADVERTISING: return "ADV";
    default: return "OFF";
    }
}

static void draw_status_bar(const status_t *st)
{
    char buf[32];
    fill_rect(0, 68, ST7735_W, 12, 0x2104);
    int x = text(2, 70, "NET:", C_GREY, 1);
    x = text(x, 70, net_label(st), st->net == NET_ONLINE ? C_GREEN : (st->net_fault ? C_RED : C_YELLOW), 1);
    x = text(x + 6, 70, "BLE:", C_GREY, 1);
    text(x, 70, ble_label(st->ble), st->ble >= BLE_CONNECTED ? C_CYAN : C_WHITE, 1);
    snprintf(buf, sizeof(buf), "SD:%s", st->sd_ok ? "OK" : "--");
    text(ST7735_W - text_width(buf, 1) - 2, 70, buf, st->sd_ok ? C_GREEN : C_RED, 1);
}

static void draw_header(const status_t *st)
{
    char buf[24];
    snprintf(buf, sizeof(buf), "EcoNode %u", config_get_node_id());
    text(2, 2, buf, C_GREY, 1);
    if (st->time_synced) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(buf, sizeof(buf), "%H:%M", &tm);
        text(ST7735_W - text_width(buf, 1) - 2, 2, buf, C_WHITE, 1);
    }
    if (st->backlog > 0) {
        /* Between the name (ends at x = 74) and the clock (starts at x = 128). */
        snprintf(buf, sizeof(buf), "f:%u", (unsigned)(st->backlog > 9999 ? 9999 : st->backlog));
        text(80, 2, buf, C_YELLOW, 1);
    }
}

static void draw_main(const status_t *st, const sample_t *s, bool have_sample)
{
    char buf[24];
    clear();
    draw_header(st);

    if (!have_sample || s->status != SAMPLE_OK) {
        text(4, 16, "--.-" FONT_DEGREE "C", C_RED, 3);
        text(4, 44, have_sample ? "erro no sensor" : "a aguardar leitura", C_GREY, 1);
    } else {
        snprintf(buf, sizeof(buf), "%.1f" FONT_DEGREE "C", (double)s->temperature_c);
        text(4, 14, buf, C_WHITE, 3);
        snprintf(buf, sizeof(buf), "%.1f%%", (double)s->humidity_pct);
        text(4, 42, buf, C_CYAN, 2);
    }
    draw_status_bar(st);
}

static void draw_provisioning(const status_t *st)
{
    char buf[16];
    clear();
    text(2, 2, "PROVISIONAMENTO", C_BLUE, 1);
    if (st->passkey != 0) {
        text(2, 16, "Codigo BLE:", C_WHITE, 1);
        snprintf(buf, sizeof(buf), "%06u", (unsigned)st->passkey);
        text(8, 30, buf, C_YELLOW, 3);
    } else {
        char name[CONFIG_NAME_MAX_LEN + 1] = "";
        config_get_ble_name(name, sizeof(name));
        text(2, 16, "Sem rede configurada.", C_WHITE, 1);
        text(2, 28, "Ligue por BLE a:", C_GREY, 1);
        text(2, 40, name, C_CYAN, 2);
    }
    draw_status_bar(st);
}

/* ---- task --------------------------------------------------------------------------- */

static void on_status_change(void *ctx)
{
    if (s_task) {
        xTaskNotify(s_task, EVT_STATUS, eSetBits);
    }
}

/* Everything the screens show. Redrawing (~20 ms of SPI) only happens when it changes. */
typedef struct {
    bool provisioning;
    uint32_t passkey;
    bool have_sample;
    uint8_t sample_status;
    int16_t temp_dc; /* tenths, as displayed */
    int16_t hum_dc;
    status_net_t net;
    bool net_fault;
    status_ble_t ble;
    bool sd_ok;
    uint32_t backlog;
    int clock_min; /* minutes since midnight, -1 if the clock is not set */
} view_t;

static int clock_minutes(bool synced)
{
    if (!synced) {
        return -1;
    }
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    return tm.tm_hour * 60 + tm.tm_min;
}

/* Ticks until the next minute boundary, for the clock; forever if the clock is not set. */
static TickType_t until_next_minute(bool synced)
{
    if (!synced) {
        return portMAX_DELAY;
    }
    int s = 60 - (int)(time(NULL) % 60);
    return pdMS_TO_TICKS(s * 1000 + 50);
}

static void display_task(void *arg)
{
    sample_t last = {0};
    view_t shown;
    memset(&shown, 0xFF, sizeof(shown)); /* differs from any real view: first pass draws */

    vTaskDelay(pdMS_TO_TICKS(BOOT_SCREEN_MS));
    for (;;) {
        sample_t s;
        bool retry = false;
        view_t v;
        memset(&v, 0, sizeof(v)); /* padding included, so memcmp is meaningful */
        if (xQueueReceive(s_queue, &s, 0) == pdTRUE) {
            last = s;
        }
        status_t st;
        status_get(&st);
        v.provisioning = st.provisioning;
        v.passkey = st.passkey;
        if (!st.provisioning && st.passkey == 0) { /* the provisioning screen shows no sample */
            v.have_sample = last.format_version != 0;
            v.sample_status = last.status;
            v.temp_dc = (int16_t)(last.temperature_c * 10.0f);
            v.hum_dc = (int16_t)(last.humidity_pct * 10.0f);
        }
        v.net = st.net;
        v.net_fault = st.net_fault;
        v.ble = st.ble;
        v.sd_ok = st.sd_ok;
        v.backlog = st.backlog;
        v.clock_min = clock_minutes(st.time_synced);

        if (memcmp(&v, &shown, sizeof(v)) != 0) {
            if (st.provisioning || st.passkey != 0) {
                draw_provisioning(&st);
            } else {
                draw_main(&st, &last, v.have_sample);
            }
            if (flush()) {
                shown = v;
            } else {
                retry = true; /* bus busy (e.g. a card mount attempt): try again shortly */
            }
        }

        /* Sleep until a sample, a status change or the next minute of the clock. */
        uint32_t bits;
        xTaskNotifyWait(0, UINT32_MAX, &bits,
                        retry ? pdMS_TO_TICKS(500) : until_next_minute(st.time_synced));
    }
}

esp_err_t display_start(void)
{
    s_fb = heap_caps_malloc(ST7735_W * ST7735_H * sizeof(uint16_t), MALLOC_CAP_DMA);
    if (s_fb == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = st7735_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel init failed: %s", esp_err_to_name(err));
        return err;
    }
    draw_boot();

    s_queue = xQueueCreate(1, sizeof(sample_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(display_task, "display", TASK_STACK, NULL, TASK_PRIO, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    err = databus_subscribe_latest(s_queue, "display", s_task);
    if (err != ESP_OK) {
        return err;
    }
    return status_add_listener(on_status_change, NULL);
}
