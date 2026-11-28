#include "telemetry.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "config.h"
#include "databus.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "oplog.h"
#include "status.h"
#include "storage.h"
#include "transport.h"

static const char *TAG = "telemetry";

#define QUEUE_LEN 16            /* samples waiting for the task (the queue file is written per sample) */
#define TASK_STACK 6144
#define TASK_PRIO 3
#define NET_FAULT_AFTER 3       /* consecutive transport failures before the LED turns red */
#define SWITCH_DRAIN_US (5 * 1000 * 1000) /* RF13: wait at most this long for in-flight confirmations */
#define WIFI_BACKOFF_MAX_S 60
#define WIFI_AUTH_FAILS_TO_PROVISION 5
#define LINE_LEN 256
#define TZ_PORTUGAL "WET0WEST,M3.5.0/1,M10.5.0"
#define WIFI_LISTEN_INTERVAL 3 /* beacons skipped in max modem sleep */

/*
 * Persistent queue (RF4', RF17, RF5'). Every reading is appended to QUEUE_FILE before any
 * attempt to send it; QUEUE_IDX holds the byte offset of the first reading not yet confirmed,
 * so the delivery state survives a restart. A reading is confirmed only by the transport's
 * confirmation (PUBACK in MQTT; ACK of a CON message in CoAP).
 * The file keeps the v1.0 name, so a v1.0 backlog is delivered as well.
 */
#define QUEUE_FILE "backlog.txt"
#define QUEUE_IDX "backlog.idx"
#define WINDOW 8          /* readings published and still waiting for their PUBACK */
#define IDX_SAVE_EVERY 10 /* confirmed readings between two index writes */
#define RAM_SLOTS 32      /* fallback queue while the card is unavailable */
#define RESET_ABOVE (32 * 1024) /* a fully confirmed file is only restarted above this size */

/* Task notification bits: signals only, the data stays in the queue (spec v2.0, section 5). */
#define EVT_WIFI_CHANGED (1u << 0)
#define EVT_URI_CHANGED (1u << 1)
#define EVT_GOT_IP (1u << 2)
#define EVT_ACK (1u << 3)
#define EVT_CONNECTED (1u << 4)
#define EVT_DISCONNECTED (1u << 5)
#define EVT_SWITCH_TIMEOUT (1u << 6)
#define EVT_TRIAL_TIMEOUT (1u << 7)
#define EVT_ECHO (1u << 8)
#define EVT_SAVE (1u << 9)

static QueueHandle_t s_queue;
static TaskHandle_t s_task;
static esp_timer_handle_t s_reconnect_timer;
static esp_timer_handle_t s_switch_timer;
static esp_timer_handle_t s_trial_timer;

/* RF7': new network settings are confirmed by a connection made after they were applied. */
static volatile int64_t s_trial_changed_at; /* last network change while on trial */
static volatile int64_t s_tp_started_at;
static volatile int64_t s_connected_at;

static volatile bool s_got_ip;
static volatile bool s_connected; /* the transport reports a connection to the server */
static bool s_wifi_started;
static bool s_sntp_started;
static int s_wifi_retries;
static int s_wifi_auth_fails;
static int s_net_fails;

/* Transport (RF13): chosen by the scheme of the URI; replaced in an orderly way when the URI changes. */
static const transport_t *s_tp;
static bool s_tp_dirty = true; /* (re)start the transport at the next chance: first start or URI changed */
static bool s_switching;       /* URI changed: no new publications until the window drains */
static char s_uri[CONFIG_URI_MAX_LEN + 1];
static char s_topic_base[CONFIG_TOPIC_MAX_LEN + 2];
static char s_client_id[24];

/* ---- persistent queue ---------------------------------------------------------------- */

typedef struct {
    int msg_id;
    long end;  /* file offset after this reading (file entries only) */
    bool ram;  /* the reading came from the RAM fallback queue */
    bool acked;
} inflight_t;

static inflight_t s_fly[WINDOW]; /* in publish order; acked is written by the transport's task */
static int s_fly_n;
static portMUX_TYPE s_fly_lock = portMUX_INITIALIZER_UNLOCKED;

static bool s_loaded;            /* the queue file state has been read from the card */
static long s_done;              /* everything before this offset is confirmed */
static long s_next;              /* offset of the next reading to publish */
static long s_size;              /* size of the queue file */
static uint32_t s_file_pending;  /* readings in the file not yet confirmed */
static uint32_t s_saved_since;   /* confirmations since the index was last written */

static char s_ram[RAM_SLOTS][LINE_LEN];
static int s_ram_head, s_ram_n, s_ram_sent; /* ring: n entries from head, the first sent are in flight */
static uint32_t s_lost;                    /* readings dropped because the RAM queue was full */
static uint32_t s_boot;                    /* restart counter, kept in NVS */

static uint32_t pending(void)
{
    return s_file_pending + (uint32_t)s_ram_n;
}

static bool count_cb(const char *line, void *ctx)
{
    (*(uint32_t *)ctx)++;
    return true;
}

static void queue_load(void)
{
    s_size = storage_file_size(QUEUE_FILE);
    if (s_size < 0) {
        if (!storage_is_mounted()) {
            return; /* no card yet: try again later */
        }
        s_size = 0; /* card present, no queue file */
    }
    char buf[24];
    s_done = 0;
    if (s_size > 0 && storage_read_file(QUEUE_IDX, buf, sizeof(buf), NULL) == ESP_OK) {
        s_done = strtol(buf, NULL, 10);
    }
    if (s_done < 0 || s_done > s_size) {
        s_done = 0;
    }
    long off = s_done;
    long prev;
    uint32_t n = 0;
    while (off < s_size) {
        prev = off;
        if (storage_read_lines(QUEUE_FILE, &off, 100, count_cb, &n) != ESP_OK || off <= prev) {
            break;
        }
    }
    s_file_pending = n;
    s_next = s_done;
    s_loaded = true;
    status_set_backlog(pending());
    ESP_LOGI(TAG, "%" PRIu32 " readings waiting in the queue", n);
}

static void index_save(void)
{
    char buf[24];
    int len = snprintf(buf, sizeof(buf), "%ld", s_done);
    if (storage_write_file_atomic(QUEUE_IDX, buf, (size_t)len) == ESP_OK) {
        s_saved_since = 0;
    }
}

/* Everything in the file was confirmed: start a new, empty file. */
static void queue_reset(void)
{
    storage_remove(QUEUE_FILE);
    storage_remove(QUEUE_IDX);
    s_done = s_next = s_size = 0;
    s_file_pending = 0;
    s_saved_since = 0;
}

static void ram_push(const char *json)
{
    if (s_ram_n == RAM_SLOTS) {
        if (s_ram_sent == s_ram_n) {
            s_lost++; /* every slot is in flight: the new reading cannot be kept */
            return;
        }
        /* Drop the oldest reading not in flight; the loss is reported in the JSON. */
        for (int i = s_ram_sent; i < s_ram_n - 1; i++) {
            int a = (s_ram_head + i) % RAM_SLOTS, b = (s_ram_head + i + 1) % RAM_SLOTS;
            memcpy(s_ram[a], s_ram[b], LINE_LEN);
        }
        s_ram_n--;
        s_lost++;
    }
    strlcpy(s_ram[(s_ram_head + s_ram_n) % RAM_SLOTS], json, LINE_LEN);
    s_ram_n++;
}

/* The card is back: readings kept in RAM and not in flight go to the file, in order. */
static void ram_to_file(void)
{
    while (s_ram_n > s_ram_sent) {
        const char *line = s_ram[(s_ram_head + s_ram_sent) % RAM_SLOTS];
        if (storage_append_line(QUEUE_FILE, line, NULL) != ESP_OK) {
            return;
        }
        s_size += (long)strlen(line) + 1;
        s_file_pending++;
        for (int i = s_ram_sent; i < s_ram_n - 1; i++) {
            memcpy(s_ram[(s_ram_head + i) % RAM_SLOTS], s_ram[(s_ram_head + i + 1) % RAM_SLOTS], LINE_LEN);
        }
        s_ram_n--;
    }
}

/* Store a new reading: in the file if possible, otherwise in RAM. */
static void queue_append(const char *json)
{
    if (!s_loaded && storage_is_mounted()) {
        queue_load();
    }
    if (s_loaded && storage_is_mounted()) {
        ram_to_file();
        if (s_ram_n == s_ram_sent && storage_append_line(QUEUE_FILE, json, NULL) == ESP_OK) {
            s_size += (long)strlen(json) + 1;
            s_file_pending++;
            return;
        }
    }
    ram_push(json);
}

/* Readings acquired before the first SNTP sync carry ts 0 and synced 0. If the clock is set
 * later in the same boot, ts is rebuilt from uptime_ms when the reading is sent (synced 2). */
static const char *with_time(const char *line, char *out, size_t size)
{
    const char *ts = strstr(line, "\"ts\":0,");
    const char *bt = strstr(line, "\"boot\":");
    const char *up = strstr(line, "\"uptime_ms\":");
    const char *sy = strstr(line, "\"synced\":0");
    struct timeval now;
    gettimeofday(&now, NULL);
    if (!ts || !bt || !up || !sy || now.tv_sec < 1735689600 /* 2025-01-01 */ ||
        strtoul(bt + 7, NULL, 10) != s_boot) {
        return line;
    }
    int64_t up_ms = strtoll(up + 12, NULL, 10);
    int64_t now_ms = (int64_t)now.tv_sec * 1000 + now.tv_usec / 1000;
    int64_t epoch = now_ms - (esp_timer_get_time() / 1000 - up_ms);
    /* Copy the line with the two fields replaced (ts comes before synced in the JSON). */
    int n = snprintf(out, size, "%.*s\"ts\":%" PRId64 ",%.*s\"synced\":2%s", (int)(ts - line), line, epoch,
                     (int)(sy - (ts + 7)), ts + 7, sy + 10);
    return (n > 0 && (size_t)n < size) ? out : line;
}

static bool publish(const char *line, int *msg_id)
{
    char fixed[LINE_LEN + 24];
    const char *msg = with_time(line, fixed, sizeof(fixed));
    int id = s_tp->publish(msg);
    if (id < 0) {
        return false;
    }
    *msg_id = id;
    return true;
}

static void fly_add(int msg_id, long end, bool ram)
{
    taskENTER_CRITICAL(&s_fly_lock);
    s_fly[s_fly_n++] = (inflight_t){.msg_id = msg_id, .end = end, .ram = ram};
    taskEXIT_CRITICAL(&s_fly_lock);
}

typedef struct {
    size_t n;
    long ends[WINDOW];
    char lines[WINDOW][LINE_LEN];
    long off;
} batch_t;

static batch_t s_batch; /* only used by the telemetry task */

static bool collect_cb(const char *line, void *ctx)
{
    batch_t *b = ctx;
    strlcpy(b->lines[b->n], line, LINE_LEN);
    b->off += (long)strlen(line) + 1; /* lines end in "\n" (written by storage_append_line) */
    b->ends[b->n] = b->off;
    b->n++;
    return true;
}

/* Publish readings, oldest first, until the window is full. Called on every event. */
static void pump(void)
{
    if (!s_connected || s_tp == NULL || s_switching) {
        return; /* while switching transport, only confirmations of the old one are awaited */
    }
    while (s_fly_n < WINDOW) {
        bool file_ready = s_loaded && s_next < s_size && storage_is_mounted();
        if (file_ready) {
            s_batch.n = 0;
            s_batch.off = s_next;
            long off = s_next;
            if (storage_read_lines(QUEUE_FILE, &off, (size_t)(WINDOW - s_fly_n), collect_cb, &s_batch) != ESP_OK ||
                s_batch.n == 0) {
                return;
            }
            s_batch.ends[s_batch.n - 1] = off; /* the file position is authoritative */
            for (size_t i = 0; i < s_batch.n; i++) {
                int id;
                if (!publish(s_batch.lines[i], &id)) {
                    return;
                }
                s_next = s_batch.ends[i];
                fly_add(id, s_next, false);
            }
            status_pulse_tx();
            continue;
        }
        /* RAM readings go out only when no older reading is left unsent in the file. */
        if (s_ram_n > s_ram_sent && !(s_loaded && s_next < s_size)) {
            int id;
            if (!publish(s_ram[(s_ram_head + s_ram_sent) % RAM_SLOTS], &id)) {
                return;
            }
            s_ram_sent++;
            fly_add(id, 0, true);
            status_pulse_tx();
            continue;
        }
        return;
    }
}

/* Remove confirmed readings from the head of the window, in order. */
static void process_acks(void)
{
    bool advanced = false;
    for (;;) {
        taskENTER_CRITICAL(&s_fly_lock);
        bool head_acked = s_fly_n > 0 && s_fly[0].acked;
        inflight_t head = s_fly[0];
        if (head_acked) {
            memmove(&s_fly[0], &s_fly[1], (size_t)(s_fly_n - 1) * sizeof(inflight_t));
            s_fly_n--;
        }
        taskEXIT_CRITICAL(&s_fly_lock);
        if (!head_acked) {
            break;
        }
        if (head.ram) {
            s_ram_head = (s_ram_head + 1) % RAM_SLOTS;
            s_ram_n--;
            s_ram_sent--;
        } else {
            s_done = head.end;
            if (s_file_pending > 0) {
                s_file_pending--;
            }
            s_saved_since++;
            advanced = true;
        }
    }
    if (advanced) {
        if (s_file_pending == 0 && s_done >= s_size && s_fly_n == 0 && s_size > RESET_ABOVE) {
            queue_reset();
        } else if (s_saved_since >= IDX_SAVE_EVERY) {
            index_save();
        }
    }
    status_set_backlog(pending());
}

/* Connection lost or transport changed: unconfirmed readings are sent again (RF5', RF13). */
static void rewind_window(void)
{
    taskENTER_CRITICAL(&s_fly_lock);
    s_fly_n = 0;
    taskEXIT_CRITICAL(&s_fly_lock);
    s_next = s_done;
    s_ram_sent = 0;
}

static void boot_count(void)
{
    nvs_handle_t h;
    if (nvs_open("telemetry", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u32(h, "boot", &s_boot);
        s_boot++;
        nvs_set_u32(h, "boot", s_boot);
        nvs_commit(h);
        nvs_close(h);
    }
}

/* ---- telemetry message ------------------------------------------------------------- */

static void to_json(const sample_t *s, char *out, size_t size)
{
    int64_t ts = sample_epoch_ms(s);
    int n = snprintf(out, size,
                     "{\"format_version\":%d,\"node_id\":%u,\"seq\":%" PRIu32 ",\"boot\":%" PRIu32
                     ",\"ts\":%" PRId64 ",\"synced\":%d,\"uptime_ms\":%" PRId64 ",",
                     TELEMETRY_FORMAT_VERSION, config_get_node_id(), s->seq, s_boot, ts, ts != 0,
                     s->timestamp_us / 1000);
    if (s->status == SAMPLE_OK) {
        n += snprintf(out + n, size - n, "\"temp_c\":%.2f,\"hum_pct\":%.2f,\"status\":0,",
                      (double)s->temperature_c, (double)s->humidity_pct);
    } else {
        n += snprintf(out + n, size - n, "\"temp_c\":null,\"hum_pct\":null,\"status\":%u,", s->status);
    }
    status_t st;
    status_get(&st);
    snprintf(out + n, size - n, "\"dropped\":%u,\"pending\":%" PRIu32 ",\"lost\":%" PRIu32 ",\"battery\":%u}",
             s->dropped, pending() + 1, s_lost, st.battery);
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
    queue_append(json); /* stored before any attempt to send it (RF17) */
    if (s_tp && s_tp->offer) {
        s_tp->offer(json); /* e.g. the CoAP observable resource (RF14) */
    }
    status_set_backlog(pending());
}

/* ---- transport (RF13) ------------------------------------------------------------- */

/* Transport events: they run in the transport's task and only record and signal. */
static void tp_on_connected(void)
{
    s_connected_at = esp_timer_get_time();
    s_connected = true;
    s_net_fails = 0;
    status_set_net(NET_ONLINE);
    status_set_net_fault(false);
    oplog_write('I', "telemetry", "server connected (%s)", s_tp ? s_tp->name : "?");
    xTaskNotify(s_task, EVT_CONNECTED, eSetBits);
}

static void tp_on_disconnected(void)
{
    if (s_connected) {
        oplog_write('W', "telemetry", "server disconnected");
    }
    s_connected = false;
    status_set_net(s_got_ip ? NET_WIFI_UP : NET_CONNECTING);
    if (++s_net_fails >= NET_FAULT_AFTER) {
        status_set_net_fault(true);
    }
    xTaskNotify(s_task, EVT_DISCONNECTED, eSetBits);
}

static void tp_on_delivered(int msg_id)
{
    taskENTER_CRITICAL(&s_fly_lock);
    for (int i = 0; i < s_fly_n; i++) {
        if (s_fly[i].msg_id == msg_id) {
            s_fly[i].acked = true;
        }
    }
    taskEXIT_CRITICAL(&s_fly_lock);
    xTaskNotify(s_task, EVT_ACK, eSetBits);
}

/* A configuration change received over the telemetry channel (RF7'); runs in the transport's
 * task. Validation and application are in config; saving is left to the telemetry task. */
static bool tp_on_config(const char *json, int len)
{
    config_source_t src = (s_tp == &transport_coap) ? CONFIG_SRC_COAP : CONFIG_SRC_MQTT;
    bool ok = config_apply_json(json, (size_t)len, src) == ESP_OK;
    oplog_write(ok ? 'I' : 'W', "telemetry", "configuration change over %s %s", s_tp ? s_tp->name : "?",
                ok ? "applied" : "rejected");
    if (ok) {
        xTaskNotify(s_task, EVT_SAVE, eSetBits);
    }
    return ok;
}

static const transport_events_t s_tp_events = {
    .on_connected = tp_on_connected,
    .on_disconnected = tp_on_disconnected,
    .on_delivered = tp_on_delivered,
    .on_config = tp_on_config,
};

/* Echo of the current configuration through the active transport (RF7'). */
static void send_echo(void)
{
    char json[320];
    if (s_tp && s_tp->echo && config_echo_json(json, sizeof(json)) == ESP_OK) {
        s_tp->echo(json);
    }
}

static void transport_stop(void)
{
    if (s_tp) {
        s_tp->stop();
        s_tp = NULL;
    }
    s_connected = false;
    rewind_window(); /* unconfirmed readings stay in the queue for the next transport */
}

static void transport_start(void)
{
    config_get_telemetry_uri(s_uri, sizeof(s_uri));
    if (s_uri[0] == '\0') {
        ESP_LOGI(TAG, "no telemetry URI configured: telemetry disabled");
        return;
    }
    const transport_t *tp = transport_for_uri(s_uri);
    int scheme = transport_scheme_len(s_uri); /* only the scheme is logged (RNF6') */
    if (tp == NULL) {
        ESP_LOGW(TAG, "no transport for %.*s: readings stay in the queue", scheme, s_uri);
        return;
    }
    char base[CONFIG_TOPIC_MAX_LEN + 1];
    config_get_topic_base(base, sizeof(base));
    size_t n = strlen(base);
    snprintf(s_topic_base, sizeof(s_topic_base), "%s%s", base, (n > 0 && base[n - 1] == '/') ? "" : "/");
    snprintf(s_client_id, sizeof(s_client_id), "econode-%u", config_get_node_id());
    const transport_config_t cfg = {.uri = s_uri, .topic_base = s_topic_base, .client_id = s_client_id};
    s_tp = tp; /* set before start: events may arrive at once */
    s_tp_started_at = esp_timer_get_time();
    if (tp->start(&cfg, &s_tp_events) != ESP_OK) {
        ESP_LOGE(TAG, "%s transport failed to start", tp->name);
        s_tp = NULL;
        return;
    }
    ESP_LOGI(TAG, "transport %s (%.*s)", tp->name, scheme, s_uri);
    oplog_write('I', "telemetry", "transport %s (%.*s)", tp->name, scheme, s_uri);
    send_echo(); /* CoAP serves it at once; MQTT sends it when connected */
}

/* URI changed (RF13): stop publishing, let the readings in flight be confirmed (at most
 * SWITCH_DRAIN_US), then switch; whatever is still unconfirmed is sent by the new transport. */
static void request_switch(void)
{
    s_tp_dirty = true;
    if (s_tp && s_connected && s_fly_n > 0) {
        s_switching = true;
        esp_timer_stop(s_switch_timer);
        esp_timer_start_once(s_switch_timer, SWITCH_DRAIN_US);
    }
}

static void switch_timeout_cb(void *arg)
{
    xTaskNotify(s_task, EVT_SWITCH_TIMEOUT, eSetBits);
}

static void trial_timeout_cb(void *arg)
{
    xTaskNotify(s_task, EVT_TRIAL_TIMEOUT, eSetBits);
}

/* RF7': a connection to the server confirms the settings on trial only if it was made after
 * the last change and by the transport started for them (not by the one being replaced). */
static void check_trial(void)
{
    if (!config_trial_active() || !s_connected || s_tp_dirty || s_switching) {
        return;
    }
    int64_t after = s_trial_changed_at > s_tp_started_at ? s_trial_changed_at : s_tp_started_at;
    if (s_connected_at > after) {
        esp_timer_stop(s_trial_timer);
        config_trial_commit();
        oplog_write('I', "telemetry", "new network settings confirmed by the server");
    }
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
        status_set_net(s_connected ? NET_ONLINE : NET_WIFI_UP);
        start_sntp();
        xTaskNotify(s_task, EVT_GOT_IP, eSetBits); /* the task (re)starts the transport if needed */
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
    /* The driver's info messages print the SSID ("connected with <ssid>"): keep only warnings
     * and errors, so no credential appears on the console (RNF6, RNF6'). */
    esp_log_level_set("wifi", ESP_LOG_WARN);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL);

    const esp_timer_create_args_t targs = {.callback = reconnect_cb, .name = "wifi_retry"};
    return esp_timer_create(&targs, &s_reconnect_timer);
}


/* ---- task -------------------------------------------------------------------------- */

static void on_config_change(config_key_t key, void *ctx)
{
    if ((key == CONFIG_KEY_WIFI || key == CONFIG_KEY_TELEMETRY_URI) && config_trial_active()) {
        /* RF7': the 60 s start with the change, i.e. with the new connection attempt. A reversion
         * also notifies, but by then the trial is over. */
        s_trial_changed_at = esp_timer_get_time();
        esp_timer_stop(s_trial_timer);
        esp_timer_start_once(s_trial_timer, (uint64_t)CONFIG_TRIAL_S * 1000000ULL);
    }
    if (key == CONFIG_KEY_WIFI) {
        xTaskNotify(s_task, EVT_WIFI_CHANGED, eSetBits);
    } else if (key == CONFIG_KEY_TELEMETRY_URI) {
        xTaskNotify(s_task, EVT_URI_CHANGED, eSetBits);
    } else if (key == CONFIG_KEY_RESULT || key == CONFIG_KEY_SAMPLE_PERIOD) {
        xTaskNotify(s_task, EVT_ECHO, eSetBits);
    }
}

static void telemetry_task(void *arg)
{
    boot_count();
    queue_load();
    wifi_start_or_restart();
    for (;;) {
        /* Woken only by events: a new sample, a delivery confirmation, a connection change, a
         * config change or the end of a transport switch. Nothing polls the queue (spec v2.0, s. 5). */
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, portMAX_DELAY);

        sample_t s;
        while (xQueueReceive(s_queue, &s, 0) == pdTRUE) {
            handle_sample(&s);
        }
        if (bits & EVT_DISCONNECTED) {
            rewind_window();
            s_switching = false; /* nothing more will be confirmed: switch now */
        }
        if (bits & EVT_ACK) {
            process_acks();
            if (s_switching && s_fly_n == 0) {
                s_switching = false; /* every reading in flight was confirmed */
            }
        }
        if (bits & EVT_SWITCH_TIMEOUT) {
            s_switching = false; /* the rest is sent again by the new transport */
        }
        if (bits & EVT_TRIAL_TIMEOUT && config_trial_active()) {
            oplog_write('W', "telemetry", "server not reached in %d s: network settings reverted", CONFIG_TRIAL_S);
            config_trial_revert(); /* notifies the changes handled below */
            uint32_t more = 0;
            xTaskNotifyWait(0, EVT_WIFI_CHANGED | EVT_URI_CHANGED, &more, 0);
            bits |= more & (EVT_WIFI_CHANGED | EVT_URI_CHANGED);
        }
        if (bits & EVT_SAVE) {
            config_persist(); /* a change over the telemetry channel (RF7') */
        }
        if (bits & EVT_WIFI_CHANGED) {
            wifi_start_or_restart();
        }
        if (bits & EVT_URI_CHANGED) {
            request_switch(); /* applied now, after the drain, or as soon as Wi-Fi is back */
        }
        if (s_tp_dirty && s_got_ip && !s_switching) {
            s_tp_dirty = false;
            esp_timer_stop(s_switch_timer);
            transport_stop();
            status_set_net(NET_WIFI_UP);
            transport_start();
        }
        if (bits & EVT_CONNECTED) {
            check_trial();
            bits |= EVT_ECHO; /* the retained echo is (re)sent on every connection */
        }
        if (bits & EVT_ECHO) {
            send_echo();
        }
        pump();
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
    const esp_timer_create_args_t sw = {.callback = switch_timeout_cb, .name = "tp_switch"};
    err = esp_timer_create(&sw, &s_switch_timer);
    if (err != ESP_OK) {
        return err;
    }
    const esp_timer_create_args_t tr = {.callback = trial_timeout_cb, .name = "cfg_trial"};
    err = esp_timer_create(&tr, &s_trial_timer);
    if (err != ESP_OK) {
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
