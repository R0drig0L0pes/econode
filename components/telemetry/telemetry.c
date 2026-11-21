#include "telemetry.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "databus.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "oplog.h"
#include "status.h"
#include "storage.h"

static const char *TAG = "telemetry";

#define QUEUE_LEN 16            /* absorbs ~16 s of samples at 1 s while a batch is replayed */
#define TASK_STACK 6144
#define TASK_PRIO 3
#define KEEPALIVE_S 30          /* broker publishes the Last Will ~45 s after a silent loss */
#define MQTT_RECONNECT_MS 5000
#define MQTT_FAULT_AFTER 3      /* consecutive failures before the LED turns red */
#define WIFI_BACKOFF_MAX_S 60
#define WIFI_AUTH_FAILS_TO_PROVISION 5
#define BACKLOG_FILE "backlog.txt"
#define BACKLOG_MAX_BYTES (256 * 1024)
#define BATCH_LINES 20
#define LINE_LEN 256
#define CA_FILE "ca.pem"
#define CA_MAX_BYTES 4096
#define TZ_PORTUGAL "WET0WEST,M3.5.0/1,M10.5.0"
#define WIFI_LISTEN_INTERVAL 3 /* beacons skipped in max modem sleep */
/* QoS 1 messages stay in the client's RAM outbox until the PUBACK arrives. A full outbox makes
 * publish() fail (the message then goes to the backlog), and the replay waits while it is
 * still above half, so a slow broker can never exhaust the heap. */
#define OUTBOX_LIMIT_BYTES (16 * 1024)
#define OUTBOX_REPLAY_BELOW (8 * 1024)

/* Task notification bits */
#define EVT_WIFI_CHANGED (1u << 0)
#define EVT_URI_CHANGED (1u << 1)
#define EVT_GOT_IP (1u << 2)

static QueueHandle_t s_queue;
static TaskHandle_t s_task;
static esp_mqtt_client_handle_t s_mqtt;
static esp_timer_handle_t s_reconnect_timer;

static volatile bool s_got_ip;
static volatile bool s_mqtt_connected;
static bool s_wifi_started;
static bool s_sntp_started;
static int s_wifi_retries;
static int s_wifi_auth_fails;
static int s_mqtt_fails;
static bool s_mqtt_dirty = true; /* (re)create the MQTT client at the next chance: first start or URI changed */

static char s_topic_tel[CONFIG_TOPIC_MAX_LEN + 16];
static char s_topic_status[CONFIG_TOPIC_MAX_LEN + 16];
static char s_client_id[24];
static char s_uri[CONFIG_URI_MAX_LEN + 1];
static char *s_ca_pem;

static uint32_t s_backlog_count;
static long s_backlog_bytes;
static long s_backlog_offset;
static uint32_t s_backlog_dropped;

/* ---- backlog ------------------------------------------------------------------------ */

static bool count_cb(const char *line, void *ctx)
{
    (*(uint32_t *)ctx)++;
    return true;
}

static void backlog_load(void)
{
    s_backlog_bytes = storage_file_size(BACKLOG_FILE);
    if (s_backlog_bytes <= 0) {
        s_backlog_bytes = 0;
        return;
    }
    long off = 0;
    long prev;
    uint32_t n = 0;
    do {
        prev = off;
        if (storage_read_lines(BACKLOG_FILE, &off, 100, count_cb, &n) != ESP_OK) {
            break;
        }
    } while (off > prev && off < s_backlog_bytes); /* stop if the position does not advance */
    s_backlog_count = n;
    status_set_backlog(n);
    ESP_LOGI(TAG, "%" PRIu32 " messages waiting in the backlog", n);
}

static void backlog_append(const char *json)
{
    if (s_backlog_bytes > BACKLOG_MAX_BYTES) {
        s_backlog_dropped++; /* the card still has every reading in readings.csv */
        return;
    }
    if (storage_append_line(BACKLOG_FILE, json, NULL) == ESP_OK) {
        s_backlog_count++;
        s_backlog_bytes += (long)strlen(json) + 1;
        status_set_backlog(s_backlog_count);
    }
}

typedef struct {
    size_t n;
    char lines[BATCH_LINES][LINE_LEN];
} batch_t;

static batch_t s_batch; /* only used by the telemetry task */

static bool collect_cb(const char *line, void *ctx)
{
    batch_t *b = ctx;
    strlcpy(b->lines[b->n++], line, LINE_LEN);
    return true;
}

/* Re-send one batch of the backlog, oldest first. Called only while connected. */
static void backlog_replay_batch(void)
{
    if (esp_mqtt_client_get_outbox_size(s_mqtt) > OUTBOX_REPLAY_BELOW) {
        return; /* previous batches not acknowledged yet: try again in 100 ms */
    }
    long start = s_backlog_offset;
    s_batch.n = 0;
    esp_err_t err = storage_read_lines(BACKLOG_FILE, &s_backlog_offset, BATCH_LINES, collect_cb, &s_batch);
    if (err == ESP_ERR_NOT_FOUND || (err == ESP_OK && s_batch.n == 0)) {
        storage_remove(BACKLOG_FILE);
        oplog_write('I', "telemetry", "backlog sent (dropped %" PRIu32 " over the size limit)", s_backlog_dropped);
        s_backlog_count = 0;
        s_backlog_bytes = 0;
        s_backlog_offset = 0;
        s_backlog_dropped = 0;
        status_set_backlog(0);
        return;
    }
    if (err != ESP_OK) {
        return;
    }
    for (size_t i = 0; i < s_batch.n; i++) {
        if (!s_mqtt_connected || esp_mqtt_client_publish(s_mqtt, s_topic_tel, s_batch.lines[i], 0, 1, 0) < 0) {
            /* Resend the whole batch later: QoS 1 already allows duplicates. */
            s_backlog_offset = start;
            return;
        }
    }
    status_pulse_tx();
    s_backlog_count = s_backlog_count > s_batch.n ? s_backlog_count - (uint32_t)s_batch.n : 0;
    status_set_backlog(s_backlog_count);
}

/* ---- telemetry message ------------------------------------------------------------- */

static void to_json(const sample_t *s, char *out, size_t size)
{
    int n = snprintf(out, size,
                     "{\"format_version\":%d,\"node_id\":%u,\"seq\":%" PRIu32 ",\"ts\":%" PRId64
                     ",\"uptime_ms\":%" PRId64 ",",
                     TELEMETRY_FORMAT_VERSION, config_get_node_id(), s->seq, sample_epoch_ms(s),
                     s->timestamp_us / 1000);
    if (s->status == SAMPLE_OK) {
        snprintf(out + n, size - n, "\"temp_c\":%.2f,\"hum_pct\":%.2f,\"status\":0,\"dropped\":%u}",
                 (double)s->temperature_c, (double)s->humidity_pct, s->dropped);
    } else {
        snprintf(out + n, size - n, "\"temp_c\":null,\"hum_pct\":null,\"status\":%u,\"dropped\":%u}",
                 s->status, s->dropped);
    }
}

static bool telemetry_enabled(void)
{
    char uri[CONFIG_URI_MAX_LEN + 1];
    return config_get_telemetry_uri(uri, sizeof(uri)) == ESP_OK && uri[0] != '\0';
}

static void handle_sample(const sample_t *s)
{
    if (!telemetry_enabled()) {
        return; /* no server configured: nothing to send, nothing to keep for later */
    }
    char json[LINE_LEN];
    to_json(s, json, sizeof(json));
    /* While older messages wait in the backlog, new ones queue behind them to keep the order.
     * Without a card the backlog can be neither read nor written: send live instead (seq and ts
     * still let the server order the old messages when they are replayed later). */
    if (s_mqtt_connected && (s_backlog_count == 0 || !storage_is_mounted())) {
        if (esp_mqtt_client_publish(s_mqtt, s_topic_tel, json, 0, 1, 0) >= 0) {
            status_pulse_tx();
            return;
        }
    }
    backlog_append(json);
}

/* ---- MQTT -------------------------------------------------------------------------- */

static bool uri_needs_tls(const char *uri)
{
    return strncmp(uri, "mqtts://", 8) == 0 || strncmp(uri, "wss://", 6) == 0;
}

static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t ev = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        s_mqtt_connected = true;
        s_mqtt_fails = 0;
        esp_mqtt_client_publish(s_mqtt, s_topic_status, "online", 0, 1, 1);
        status_set_net(NET_ONLINE);
        status_set_net_fault(false);
        oplog_write('I', "telemetry", "broker connected"); /* the task loop then replays the backlog */
        break;
    case MQTT_EVENT_DISCONNECTED:
        if (s_mqtt_connected) {
            oplog_write('W', "telemetry", "broker disconnected");
        }
        s_mqtt_connected = false;
        status_set_net(s_got_ip ? NET_WIFI_UP : NET_CONNECTING);
        if (++s_mqtt_fails >= MQTT_FAULT_AFTER) {
            status_set_net_fault(true);
        }
        break;
    case MQTT_EVENT_ERROR:
        if (ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            ESP_LOGW(TAG, "transport error: esp-tls 0x%x, errno %d", ev->error_handle->esp_tls_last_esp_err,
                     ev->error_handle->esp_transport_sock_errno);
        } else if (ev->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            ESP_LOGW(TAG, "connection refused: 0x%x", ev->error_handle->connect_return_code);
        }
        break;
    default:
        break;
    }
}

static void mqtt_stop(void)
{
    if (s_mqtt) {
        esp_mqtt_client_stop(s_mqtt);
        esp_mqtt_client_destroy(s_mqtt);
        s_mqtt = NULL;
    }
    s_mqtt_connected = false;
}

static void mqtt_start(void)
{
    config_get_telemetry_uri(s_uri, sizeof(s_uri));
    if (s_uri[0] == '\0') {
        ESP_LOGI(TAG, "no telemetry URI configured: telemetry disabled");
        return;
    }
    char base[CONFIG_TOPIC_MAX_LEN + 1];
    config_get_topic_base(base, sizeof(base));
    size_t n = strlen(base);
    const char *sep = (n > 0 && base[n - 1] == '/') ? "" : "/";
    snprintf(s_topic_tel, sizeof(s_topic_tel), "%s%stelemetry", base, sep);
    snprintf(s_topic_status, sizeof(s_topic_status), "%s%sstatus", base, sep);
    snprintf(s_client_id, sizeof(s_client_id), "econode-%u", config_get_node_id());

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = s_uri,
        .credentials.client_id = s_client_id,
        .session.keepalive = KEEPALIVE_S,
        .session.last_will = {
            .topic = s_topic_status,
            .msg = "offline",
            .msg_len = 7,
            .qos = 1,
            .retain = 1,
        },
        .network.reconnect_timeout_ms = MQTT_RECONNECT_MS,
        .outbox.limit = OUTBOX_LIMIT_BYTES,
    };
    if (uri_needs_tls(s_uri)) {
        /* A CA on the card (e.g. the local broker's self-signed certificate) wins;
         * otherwise the public CA bundle is used. */
        if (s_ca_pem == NULL) {
            s_ca_pem = malloc(CA_MAX_BYTES);
            if (s_ca_pem && storage_read_file(CA_FILE, s_ca_pem, CA_MAX_BYTES, NULL) != ESP_OK) {
                free(s_ca_pem);
                s_ca_pem = NULL;
            }
        }
        if (s_ca_pem) {
            cfg.broker.verification.certificate = s_ca_pem;
        } else {
            cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
        }
    }
    s_mqtt = esp_mqtt_client_init(&cfg);
    if (s_mqtt == NULL) {
        ESP_LOGE(TAG, "invalid MQTT configuration");
        return;
    }
    esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_mqtt);
    ESP_LOGI(TAG, "MQTT client started (%s), topics %s / %s", s_uri, s_topic_tel, s_topic_status);
}

/* ---- Wi-Fi ------------------------------------------------------------------------- */

static void reconnect_cb(void *arg)
{
    esp_wifi_connect();
}

static bool is_auth_failure(uint8_t reason)
{
    return reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason == WIFI_REASON_HANDSHAKE_TIMEOUT || reason == WIFI_REASON_AUTH_EXPIRE;
}

static void sntp_synced(struct timeval *tv)
{
    status_set_time_synced(true);
    oplog_write('I', "telemetry", "clock synchronised by SNTP");
}

static void start_sntp(void)
{
    if (s_sntp_started) {
        return;
    }
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.sync_cb = sntp_synced;
    if (esp_netif_sntp_init(&cfg) == ESP_OK) {
        s_sntp_started = true;
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        status_set_net(NET_CONNECTING);
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        s_got_ip = false;
        status_set_net(NET_CONNECTING);
        if (is_auth_failure(d->reason) && ++s_wifi_auth_fails == WIFI_AUTH_FAILS_TO_PROVISION) {
            /* The credentials are wrong: ask for new ones over BLE, keep retrying slowly. */
            status_set_provisioning(true);
            oplog_write('W', "telemetry", "wifi authentication keeps failing (reason %u): provisioning",
                        d->reason);
        }
        int delay_s = 1 << (s_wifi_retries < 6 ? s_wifi_retries : 6);
        if (delay_s > WIFI_BACKOFF_MAX_S) {
            delay_s = WIFI_BACKOFF_MAX_S;
        }
        s_wifi_retries++;
        ESP_LOGW(TAG, "wifi disconnected (reason %u), retry in %d s", d->reason, delay_s);
        esp_timer_stop(s_reconnect_timer);
        esp_timer_start_once(s_reconnect_timer, (uint64_t)delay_s * 1000000);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&e->ip_info.ip));
        oplog_write('I', "telemetry", "wifi connected, IP " IPSTR, IP2STR(&e->ip_info.ip));
        s_got_ip = true;
        s_wifi_retries = 0;
        s_wifi_auth_fails = 0;
        status_set_provisioning(false);
        status_set_net(s_mqtt_connected ? NET_ONLINE : NET_WIFI_UP);
        start_sntp();
        xTaskNotify(s_task, EVT_GOT_IP, eSetBits); /* the task (re)creates the MQTT client if needed */
    }
}

/* Load the credentials from config into the driver; the local copy is scrubbed. */
static void wifi_apply_config(void)
{
    wifi_config_t wc = {0};
    config_get_wifi_ssid((char *)wc.sta.ssid, sizeof(wc.sta.ssid));
    config_get_wifi_password((char *)wc.sta.password, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = wc.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.listen_interval = WIFI_LISTEN_INTERVAL;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    memset(&wc, 0, sizeof(wc));
}

static void wifi_start_or_restart(void)
{
    if (!config_has_network()) {
        status_set_provisioning(true);
        status_set_net(NET_DISABLED);
        oplog_write('W', "telemetry", "no wifi configuration: provisioning");
        return;
    }
    s_wifi_auth_fails = 0;
    s_wifi_retries = 0;
    esp_timer_stop(s_reconnect_timer);
    if (s_wifi_started) {
        esp_wifi_disconnect();
        wifi_apply_config();
        esp_wifi_connect();
    } else {
        wifi_apply_config();
        if (esp_wifi_start() == ESP_OK) {
            s_wifi_started = true;
            /* The node mostly transmits; listening to 1 beacon in 3 (~300 ms) only delays
             * incoming packets (PUBACK, PINGRESP), which nothing waits for (RF11). */
            esp_wifi_set_ps(WIFI_PS_MAX_MODEM);
        }
    }
    oplog_write('I', "telemetry", "wifi (re)started with the stored configuration");
}

static esp_err_t wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) {
        return err;
    }
    /* Credentials live only in config.json, never duplicated in NVS. */
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL);

    const esp_timer_create_args_t targs = {.callback = reconnect_cb, .name = "wifi_retry"};
    return esp_timer_create(&targs, &s_reconnect_timer);
}

/* ---- task -------------------------------------------------------------------------- */

static void on_config_change(config_key_t key, void *ctx)
{
    if (key == CONFIG_KEY_WIFI) {
        xTaskNotify(s_task, EVT_WIFI_CHANGED, eSetBits);
    } else if (key == CONFIG_KEY_TELEMETRY_URI) {
        xTaskNotify(s_task, EVT_URI_CHANGED, eSetBits);
    }
}

static void telemetry_task(void *arg)
{
    backlog_load();
    wifi_start_or_restart();
    for (;;) {
        /* Block until a sample or a request arrives. Only while the backlog is being
         * re-sent does the task wake up on its own, every 100 ms, for the next batch. */
        bool replaying = s_mqtt_connected && s_backlog_count > 0;
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, replaying ? pdMS_TO_TICKS(100) : portMAX_DELAY);

        sample_t s;
        while (xQueueReceive(s_queue, &s, 0) == pdTRUE) {
            handle_sample(&s);
        }
        if (bits & EVT_WIFI_CHANGED) {
            wifi_start_or_restart();
        }
        if (bits & EVT_URI_CHANGED) {
            s_mqtt_dirty = true; /* applied now, or as soon as Wi-Fi is back */
        }
        if (s_mqtt_dirty && s_got_ip) {
            s_mqtt_dirty = false;
            mqtt_stop();
            status_set_net(NET_WIFI_UP);
            mqtt_start();
        }
        if (s_mqtt_connected && s_backlog_count > 0) {
            backlog_replay_batch();
        }
    }
}

esp_err_t telemetry_start(void)
{
    setenv("TZ", TZ_PORTUGAL, 1);
    tzset();

    s_queue = xQueueCreate(QUEUE_LEN, sizeof(sample_t));
    if (s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = wifi_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi init failed: %s", esp_err_to_name(err));
        return err;
    }
    if (xTaskCreate(telemetry_task, "telemetry", TASK_STACK, NULL, TASK_PRIO, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    err = databus_subscribe(s_queue, "telemetry", s_task);
    if (err != ESP_OK) {
        return err;
    }
    return config_add_listener(on_config_change, NULL);
}
