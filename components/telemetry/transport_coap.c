/*
 * CoAP transport (RF12, RF14), built on espressif/coap (libcoap 4.3, thread-safe build).
 *
 * Client: each reading is a confirmable POST (CON) to the URI path, or to <base>telemetry when
 * the URI has no path, with Content-Format application/json and a 4-byte token that carries the
 * reading's id. The ACK with a 2.xx response is the delivery confirmation (on_delivered, RF5').
 * libcoap retransmits a CON without ACK with exponential back-off (ACK_TIMEOUT 2 s,
 * MAX_RETRANSMIT 4, RFC 7252); when the retransmissions run out the server is considered
 * unreachable (on_disconnected) and sending resumes after RETRY_US. Responses are matched by
 * token; a second confirmation of a token already confirmed is a duplicate and is ignored.
 * UDP has no connection: the server counts as reached (on_connected) when it answers a CoAP
 * ping (empty CON, answered with RST), sent at start and after each RETRY_US. This is also
 * what confirms new network settings on trial (RF7').
 *
 * Server: the node exposes <base>telemetry (e.g. coap://<node>/econode/1031/telemetry) as an
 * observable resource (RFC 7641): GET returns the latest reading, and every new reading is
 * notified to the observers with confirmable notifications. libcoap answers repeated CON
 * requests from the same peer (same message id) without running the handler twice.
 * <base>config is the configuration echo (RF7'), also observable. Changes over CoAP need an
 * authenticated peer: over coap:// anyone on the network could send them, so PUT is refused
 * (4.03) until coaps:// with DTLS and PSK (RF15).
 *
 * The CoAP task runs coap_io_process(); the telemetry task calls publish() at the same time,
 * which the thread-safe build allows. Callbacks run in the CoAP task.
 */
#include "transport.h"

#include <stdio.h>
#include <string.h>
#include "coap3/coap.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "coap";

#define COAP_TASK_STACK 6144
#define COAP_TASK_PRIO 3
#define IO_WAIT_MS 1000            /* bound on how late a retransmission can be processed */
#define RETRY_US (10 * 1000 * 1000) /* after the retransmissions ran out, try again after 10 s */
#define LOCAL_PORT 5683
#define PAYLOAD_MAX 300
#define PATH_MAX_LEN 96
#define RECENT_IDS 16              /* confirmed ids remembered to detect duplicate confirmations */

static coap_context_t *s_ctx;
static coap_session_t *s_session;
static coap_resource_t *s_resource;
static coap_resource_t *s_cfg_resource;
static coap_optlist_t *s_optlist;
static transport_events_t s_ev;
static TaskHandle_t s_task;
static SemaphoreHandle_t s_task_done;
static volatile bool s_running;
static volatile bool s_connected;
static volatile bool s_probing; /* a ping is waiting for its answer */
static int64_t s_retry_at;
static uint32_t s_next_id;
static int s_recent[RECENT_IDS];
static int s_recent_pos;
static char s_last[PAYLOAD_MAX] = "{}"; /* latest reading, served to GET and to observers */
static char s_echo[PAYLOAD_MAX] = "{}"; /* current configuration (RF7') */
static portMUX_TYPE s_last_lock = portMUX_INITIALIZER_UNLOCKED;

static bool handles(const char *uri)
{
    /* coaps:// needs DTLS with a PSK from config.json (RF15). */
    return strncmp(uri, "coap://", 7) == 0;
}

static int id_from_token(const coap_pdu_t *pdu)
{
    coap_bin_const_t t = coap_pdu_get_token(pdu);
    if (t.length != 4) {
        return -1;
    }
    return (int)(((uint32_t)t.s[0] << 24) | ((uint32_t)t.s[1] << 16) | ((uint32_t)t.s[2] << 8) | t.s[3]);
}

static bool seen_recently(int id)
{
    for (int i = 0; i < RECENT_IDS; i++) {
        if (s_recent[i] == id) {
            return true;
        }
    }
    s_recent[s_recent_pos] = id;
    s_recent_pos = (s_recent_pos + 1) % RECENT_IDS;
    return false;
}

static void lost_server(const char *why)
{
    bool was_probing = s_probing;
    s_probing = false;
    s_retry_at = esp_timer_get_time() + RETRY_US;
    if (!s_connected && was_probing) {
        ESP_LOGW(TAG, "%s: server not reached, retrying in %d s", why, RETRY_US / 1000000);
    }
    if (s_connected) {
        ESP_LOGW(TAG, "%s: server unreachable, retrying in %d s", why, RETRY_US / 1000000);
        s_connected = false;
        s_ev.on_disconnected();
    }
}

/* Answer to the ping (RST to an empty CON): the server is reachable. */
static void on_pong(coap_session_t *session, const coap_pdu_t *received, const coap_mid_t mid)
{
    if (s_probing) {
        s_probing = false;
        s_connected = true;
        s_ev.on_connected();
    }
}

/* ACK (piggybacked response) or separate response to one of our POSTs. */
static coap_response_t on_response(coap_session_t *session, const coap_pdu_t *sent, const coap_pdu_t *received,
                                   const coap_mid_t mid)
{
    int id = id_from_token(received);
    coap_pdu_code_t code = coap_pdu_get_code(received);
    if (id < 0) {
        return COAP_RESPONSE_OK; /* not one of ours */
    }
    if (COAP_RESPONSE_CLASS(code) != 2) {
        ESP_LOGW(TAG, "reading %d refused by the server: %d.%02d", id, code >> 5, code & 0x1F);
        lost_server("server error");
        return COAP_RESPONSE_OK;
    }
    if (seen_recently(id)) {
        ESP_LOGW(TAG, "duplicate confirmation of reading %d ignored", id);
        return COAP_RESPONSE_OK;
    }
    s_ev.on_delivered(id);
    return COAP_RESPONSE_OK;
}

/* A CON was not acknowledged after all its retransmissions (or could not be sent). */
static void on_nack(coap_session_t *session, const coap_pdu_t *sent, const coap_nack_reason_t reason,
                    const coap_mid_t mid)
{
    if (reason == COAP_NACK_TOO_MANY_RETRIES) {
        lost_server("no ACK after the retransmissions");
    } else if (reason == COAP_NACK_NOT_DELIVERABLE || reason == COAP_NACK_ICMP_ISSUE) {
        lost_server("message not deliverable");
    } else if (reason == COAP_NACK_RST) {
        lost_server("message reset by the server"); /* the reading stays in the queue */
    }
}

/* GET on the observable resource: the latest reading as JSON (also used for notifications). */
static void on_get(coap_resource_t *resource, coap_session_t *session, const coap_pdu_t *request,
                   const coap_string_t *query, coap_pdu_t *response)
{
    char copy[PAYLOAD_MAX];
    taskENTER_CRITICAL(&s_last_lock);
    strlcpy(copy, s_last, sizeof(copy));
    taskEXIT_CRITICAL(&s_last_lock);
    coap_pdu_set_code(response, COAP_RESPONSE_CODE_CONTENT);
    coap_add_data_large_response(resource, session, request, response, query, COAP_MEDIATYPE_APPLICATION_JSON, -1,
                                 0, strlen(copy), (const uint8_t *)copy, NULL, NULL);
}

/* GET on <base>config: the configuration echo (RF7'). */
static void on_get_config(coap_resource_t *resource, coap_session_t *session, const coap_pdu_t *request,
                          const coap_string_t *query, coap_pdu_t *response)
{
    char copy[PAYLOAD_MAX];
    taskENTER_CRITICAL(&s_last_lock);
    strlcpy(copy, s_echo, sizeof(copy));
    taskEXIT_CRITICAL(&s_last_lock);
    coap_pdu_set_code(response, COAP_RESPONSE_CODE_CONTENT);
    coap_add_data_large_response(resource, session, request, response, query, COAP_MEDIATYPE_APPLICATION_JSON, -1,
                                 0, strlen(copy), (const uint8_t *)copy, NULL, NULL);
}

/* PUT on <base>config: refused without an authenticated peer (coaps://, RF15). */
static void on_put_config(coap_resource_t *resource, coap_session_t *session, const coap_pdu_t *request,
                          const coap_string_t *query, coap_pdu_t *response)
{
    static const char why[] = "configuration changes need coaps://";
    ESP_LOGW(TAG, "configuration change over coap:// refused");
    coap_pdu_set_code(response, COAP_RESPONSE_CODE_FORBIDDEN);
    coap_add_data(response, sizeof(why) - 1, (const uint8_t *)why);
}

static void io_task(void *arg)
{
    while (s_running) {
        coap_io_process(s_ctx, IO_WAIT_MS);
        if (s_running && !s_connected && !s_probing && esp_timer_get_time() >= s_retry_at) {
            s_probing = true; /* answered by on_pong, or on_nack after the retransmissions */
            if (coap_session_send_ping(s_session) == COAP_INVALID_MID) {
                lost_server("ping not sent");
            }
        }
    }
    xSemaphoreGive(s_task_done);
    vTaskDelete(NULL);
}

/* Uri-Path options: from the URI if it has a path, otherwise <base>telemetry. */
static bool build_path(const coap_uri_t *uri, const char *base, char *resource_path, size_t size)
{
    snprintf(resource_path, size, "%stelemetry", base);
    const char *p = uri->path.length ? (const char *)uri->path.s : resource_path;
    size_t len = uri->path.length ? uri->path.length : strlen(resource_path);
    while (len > 0) {
        const char *slash = memchr(p, '/', len);
        size_t seg = slash ? (size_t)(slash - p) : len;
        if (seg > 0) {
            coap_insert_optlist(&s_optlist, coap_new_optlist(COAP_OPTION_URI_PATH, seg, (const uint8_t *)p));
        }
        p += seg + (slash ? 1 : 0);
        len -= seg + (slash ? 1 : 0);
    }
    uint8_t buf[4];
    coap_insert_optlist(&s_optlist, coap_new_optlist(COAP_OPTION_CONTENT_FORMAT,
                                                    coap_encode_var_safe(buf, sizeof(buf),
                                                                         COAP_MEDIATYPE_APPLICATION_JSON),
                                                    buf));
    return true;
}

static void stop(void);

static esp_err_t start(const transport_config_t *cfg, const transport_events_t *events)
{
    static bool started_up;
    if (!started_up) {
        coap_startup();
        coap_set_log_level(COAP_LOG_WARN);
        started_up = true;
    }
    s_ev = *events;
    memset(s_recent, 0xFF, sizeof(s_recent)); /* -1: no id */

    coap_uri_t uri;
    if (coap_split_uri((const uint8_t *)cfg->uri, strlen(cfg->uri), &uri) != 0 || uri.scheme != COAP_URI_SCHEME_COAP) {
        return ESP_ERR_INVALID_ARG;
    }
    coap_addr_info_t *info = coap_resolve_address_info(&uri.host, uri.port, uri.port, uri.port, uri.port, 0,
                                                       1 << uri.scheme, COAP_RESOLVE_TYPE_REMOTE);
    if (info == NULL) {
        ESP_LOGW(TAG, "server name not resolved");
        return ESP_ERR_NOT_FOUND;
    }
    coap_address_t dst = info->addr;
    coap_free_address_info(info);

    s_ctx = coap_new_context(NULL);
    if (s_ctx == NULL) {
        return ESP_ERR_NO_MEM;
    }
    coap_register_response_handler(s_ctx, on_response);
    coap_register_nack_handler(s_ctx, on_nack);
    coap_register_pong_handler(s_ctx, on_pong);

    char resource_path[PATH_MAX_LEN];
    build_path(&uri, cfg->topic_base, resource_path, sizeof(resource_path));
    s_session = coap_new_client_session(s_ctx, NULL, &dst, COAP_PROTO_UDP);

    /* Server side: the observable resource (RF14). */
    coap_address_t listen;
    coap_address_init(&listen);
    listen.addr.sin.sin_family = AF_INET;
    listen.addr.sin.sin_port = htons(LOCAL_PORT);
    listen.addr.sin.sin_addr.s_addr = htonl(INADDR_ANY);
    listen.size = sizeof(struct sockaddr_in);
    coap_endpoint_t *ep = coap_new_endpoint(s_ctx, &listen, COAP_PROTO_UDP);
    snprintf(resource_path, sizeof(resource_path), "%stelemetry", cfg->topic_base);
    coap_str_const_t *rp = coap_new_str_const((const uint8_t *)resource_path, strlen(resource_path));
    s_resource = rp ? coap_resource_init(rp, COAP_RESOURCE_FLAGS_RELEASE_URI | COAP_RESOURCE_FLAGS_NOTIFY_CON) : NULL;
    if (s_session == NULL || ep == NULL || s_resource == NULL) {
        ESP_LOGE(TAG, "CoAP setup failed (session %p, endpoint %p, resource %p)", s_session, ep, s_resource);
        stop();
        return ESP_FAIL;
    }
    coap_register_request_handler(s_resource, COAP_REQUEST_GET, on_get);
    coap_resource_set_get_observable(s_resource, 1);
    coap_add_resource(s_ctx, s_resource);

    snprintf(resource_path, sizeof(resource_path), "%sconfig", cfg->topic_base);
    rp = coap_new_str_const((const uint8_t *)resource_path, strlen(resource_path));
    s_cfg_resource = rp ? coap_resource_init(rp, COAP_RESOURCE_FLAGS_RELEASE_URI | COAP_RESOURCE_FLAGS_NOTIFY_CON) : NULL;
    if (s_cfg_resource) {
        coap_register_request_handler(s_cfg_resource, COAP_REQUEST_GET, on_get_config);
        coap_register_request_handler(s_cfg_resource, COAP_REQUEST_PUT, on_put_config);
        coap_resource_set_get_observable(s_cfg_resource, 1);
        coap_add_resource(s_ctx, s_cfg_resource);
    }
    snprintf(resource_path, sizeof(resource_path), "%stelemetry", cfg->topic_base); /* for the log below */

    s_task_done = s_task_done ? s_task_done : xSemaphoreCreateBinary();
    s_running = true;
    s_connected = false;
    s_probing = false;
    s_retry_at = 0; /* the CoAP task pings the server on its first pass */
    if (xTaskCreate(io_task, "coap", COAP_TASK_STACK, NULL, COAP_TASK_PRIO, &s_task) != pdPASS) {
        s_running = false;
        stop();
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "client ready, observable resource /%s on UDP port %d", resource_path, LOCAL_PORT);
    return ESP_OK;
}

static void stop(void)
{
    if (s_running) {
        s_running = false;
        xSemaphoreTake(s_task_done, portMAX_DELAY); /* coap_io_process returns within IO_WAIT_MS */
    }
    s_task = NULL;
    s_connected = false;
    if (s_session) {
        coap_session_release(s_session);
        s_session = NULL;
    }
    if (s_ctx) {
        coap_free_context(s_ctx); /* also frees the endpoint and the resource */
        s_ctx = NULL;
        s_resource = NULL;
        s_cfg_resource = NULL;
    }
    coap_delete_optlist(s_optlist);
    s_optlist = NULL;
}

/* A new reading: it becomes the state of the observable resource and is notified (RF14). */
static void offer(const char *payload)
{
    taskENTER_CRITICAL(&s_last_lock);
    strlcpy(s_last, payload, sizeof(s_last));
    taskEXIT_CRITICAL(&s_last_lock);
    if (s_resource) {
        coap_resource_notify_observers(s_resource, NULL);
    }
}

/* New configuration echo: served by <base>config and notified to its observers (RF7'). */
static void echo(const char *json)
{
    taskENTER_CRITICAL(&s_last_lock);
    strlcpy(s_echo, json, sizeof(s_echo));
    taskEXIT_CRITICAL(&s_last_lock);
    if (s_cfg_resource) {
        coap_resource_notify_observers(s_cfg_resource, NULL);
    }
}

static int publish(const char *payload)
{
    if (!s_connected || s_session == NULL) {
        return -1;
    }
    coap_pdu_t *pdu = coap_new_pdu(COAP_MESSAGE_CON, COAP_REQUEST_CODE_POST, s_session);
    if (pdu == NULL) {
        return -1;
    }
    int id = (int)(s_next_id++ & 0x7FFFFFFF);
    const uint8_t token[4] = {(uint8_t)(id >> 24), (uint8_t)(id >> 16), (uint8_t)(id >> 8), (uint8_t)id};
    coap_add_token(pdu, sizeof(token), token);
    coap_add_optlist_pdu(pdu, &s_optlist);
    coap_add_data(pdu, strlen(payload), (const uint8_t *)payload);
    if (coap_send(s_session, pdu) == COAP_INVALID_MID) {
        return -1; /* coap_send frees the PDU */
    }
    return id;
}

const transport_t transport_coap = {
    .name = "CoAP",
    .handles = handles,
    .start = start,
    .stop = stop,
    .publish = publish,
    .offer = offer,
    .echo = echo,
};
