/*
 * MQTT transport (RF5, RF13): one esp-mqtt client for mqtt://, mqtts://, ws:// and wss://
 * (docs/adr/0007-transporte-telemetria.md). Readings go to <base>telemetry with QoS 1, and
 * the PUBACK (MQTT_EVENT_PUBLISHED) is reported as on_delivered. <base>status carries
 * "online" (retained) and the Last Will "offline".
 *
 * Configuration (RF7'): changes arrive on <base>config/set (QoS 1) and the echo of the current
 * configuration is published on <base>config, retained, so a client sees it on subscribing.
 * Retained messages on config/set are ignored: a change applies once, when it is sent, and is
 * not replayed on every reconnection.
 */
#include "transport.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "mqtt_client.h"
#include "sdkconfig.h"
#include "storage.h"

static const char *TAG = "mqtt";

#define KEEPALIVE_S 30 /* broker publishes the Last Will ~45 s after a silent loss */
#define RECONNECT_MS 5000
#define OUTBOX_LIMIT_BYTES (16 * 1024)
#define CA_FILE "ca.pem"
#define CA_MAX_BYTES 4096
#define TOPIC_MAX 96
#define CONFIG_MSG_MAX 512

static esp_mqtt_client_handle_t s_client;
static transport_events_t s_ev;
static char s_topic_tel[TOPIC_MAX];
static char s_topic_status[TOPIC_MAX];
static char s_topic_cfg[TOPIC_MAX];
static char s_topic_cfg_set[TOPIC_MAX];
static char *s_ca_pem;

static bool handles(const char *uri)
{
    return strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "mqtts://", 8) == 0 ||
           strncmp(uri, "ws://", 5) == 0 || strncmp(uri, "wss://", 6) == 0;
}

static bool needs_tls(const char *uri)
{
    return strncmp(uri, "mqtts://", 8) == 0 || strncmp(uri, "wss://", 6) == 0;
}

/* CA of the local broker, built in (certs/ca_local.pem): used when the card has no ca.pem. */
extern const char ca_local_pem_start[] asm("_binary_ca_local_pem_start");

/* True if the URI host is an IPv4 private address (RFC 1918), i.e. the local broker. */
static bool host_is_private(const char *uri)
{
    const char *h = strstr(uri, "://");
    h = h ? h + 3 : uri;
    size_t auth_len = strcspn(h, "/?#");
    for (const char *p = h; p < h + auth_len; p++) { /* skip userinfo */
        if (*p == '@') {
            h = p + 1;
        }
    }
    unsigned a, b, c, d;
    if (sscanf(h, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
        return false;
    }
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t ev = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        esp_mqtt_client_publish(s_client, s_topic_status, "online", 0, 1, 1);
        esp_mqtt_client_subscribe(s_client, s_topic_cfg_set, 1);
        s_ev.on_connected();
        break;
    case MQTT_EVENT_DATA:
        /* Only whole, non-retained messages on config/set (small JSON objects). */
        if (ev->topic_len == (int)strlen(s_topic_cfg_set) && strncmp(ev->topic, s_topic_cfg_set, ev->topic_len) == 0) {
            if (ev->retain) {
                ESP_LOGW(TAG, "retained configuration message ignored");
            } else if (ev->current_data_offset != 0 || ev->data_len != ev->total_data_len ||
                       ev->total_data_len > CONFIG_MSG_MAX) {
                ESP_LOGW(TAG, "configuration message too long, ignored");
            } else {
                s_ev.on_config(ev->data, ev->data_len);
            }
        }
        break;
    case MQTT_EVENT_PUBLISHED: /* PUBACK of a QoS 1 message (RF5') */
        s_ev.on_delivered(ev->msg_id);
        break;
    case MQTT_EVENT_DISCONNECTED:
        s_ev.on_disconnected();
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

static esp_err_t start(const transport_config_t *cfg, const transport_events_t *events)
{
    s_ev = *events;
    snprintf(s_topic_tel, sizeof(s_topic_tel), "%stelemetry", cfg->topic_base);
    snprintf(s_topic_status, sizeof(s_topic_status), "%sstatus", cfg->topic_base);
    snprintf(s_topic_cfg, sizeof(s_topic_cfg), "%sconfig", cfg->topic_base);
    snprintf(s_topic_cfg_set, sizeof(s_topic_cfg_set), "%sconfig/set", cfg->topic_base);

    esp_mqtt_client_config_t mc = {
        .broker.address.uri = cfg->uri,
        .credentials.client_id = cfg->client_id,
        .session.keepalive = KEEPALIVE_S,
        .session.last_will = {
            .topic = s_topic_status,
            .msg = "offline",
            .msg_len = 7,
            .qos = 1,
            .retain = 1,
        },
        .network.reconnect_timeout_ms = RECONNECT_MS,
        .outbox.limit = OUTBOX_LIMIT_BYTES,
    };
    if (needs_tls(cfg->uri)) {
        /* A CA on the card wins; then the built-in local CA for a private address;
         * otherwise the public CA bundle (ADR 0019). */
        if (s_ca_pem == NULL) {
            s_ca_pem = malloc(CA_MAX_BYTES);
            if (s_ca_pem && storage_read_file(CA_FILE, s_ca_pem, CA_MAX_BYTES, NULL) != ESP_OK) {
                free(s_ca_pem);
                s_ca_pem = NULL;
            }
        }
        if (s_ca_pem) {
            mc.broker.verification.certificate = s_ca_pem;
        } else if (host_is_private(cfg->uri)) {
            mc.broker.verification.certificate = ca_local_pem_start;
        } else {
            mc.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
        }
    }
    s_client = esp_mqtt_client_init(&mc); /* copies the strings it keeps */
    if (s_client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, event_handler, NULL);
    esp_err_t err = esp_mqtt_client_start(s_client);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "client started, topics %s / %s", s_topic_tel, s_topic_status);
    }
    return err;
}

static void stop(void)
{
    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
}

static int publish(const char *payload)
{
    return s_client ? esp_mqtt_client_publish(s_client, s_topic_tel, payload, 0, 1, 0) : -1;
}

static void echo(const char *json)
{
    /* Retained: a client subscribing later still sees the current configuration. Its PUBACK
     * id matches no reading in flight, so the queue ignores it. */
    if (s_client) {
        esp_mqtt_client_enqueue(s_client, s_topic_cfg, json, 0, 1, 1, true);
    }
}

const transport_t transport_mqtt = {
    .name = "MQTT",
    .handles = handles,
    .start = start,
    .stop = stop,
    .publish = publish,
    .echo = echo,
};
