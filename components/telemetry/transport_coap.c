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
 * (4.03); over coaps:// the peer proved it knows the PSK, so PUT applies the change.
 *
 * coaps:// (RF15): the client session and the node's own resources use DTLS 1.2 with the PSK
 * (identity and key) from config.json. The server counts as reached when it answers a CoAP ping
 * sent inside the session once the handshake is complete (the handshake proves it holds the same
 * PSK; libcoap raises no event for a completed client handshake, so the CoAP task watches the
 * session state). A failed handshake is retried with a new session after RETRY_US. The resources are then served only
 * over DTLS (port 5684), never in clear. The key is never logged (RNF6').
 *
 * The CoAP task runs coap_io_process(); the telemetry task calls publish() at the same time,
 * which the thread-safe build allows. Callbacks run in the CoAP task.
 */
#include "transport.h"

#include <stdio.h>
#include <string.h>
#include "coap3/coap.h"
#include "config.h"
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
#define LOCAL_PORT_DTLS 5684
#define HANDSHAKE_US (30 * 1000 * 1000) /* a DTLS handshake with no outcome after this is a failure */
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

/* coaps:// (RF15). The PSK is kept only while the transport runs, to open new sessions. */
static bool s_dtls;
static coap_address_t s_dst;
static char s_psk_id[CONFIG_PSK_ID_MAX_LEN + 1];
static uint8_t s_psk[CONFIG_PSK_MAX_LEN];
static size_t s_psk_len;
static int64_t s_handshake_until;
static bool s_pinged; /* the ping inside the new DTLS session was sent */
static SemaphoreHandle_t s_sess_lock; /* s_session is replaced by the CoAP task while publish() runs */
static int s_recent[RECENT_IDS];
static int s_recent_pos;
static char s_last[PAYLOAD_MAX] = "{}"; /* latest reading, served to GET and to observers */
static char s_echo[PAYLOAD_MAX] = "{}"; /* current configuration (RF7') */
static portMUX_TYPE s_last_lock = portMUX_INITIALIZER_UNLOCKED;

static bool handles(const char *uri)
{
    return strncmp(uri, "coap://", 7) == 0 || strncmp(uri, "coaps://", 8) == 0;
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
    if (session == s_session && s_probing) {
        s_probing = false;
        s_connected = true;
        s_ev.on_connected();
    }
}

/* coaps:// (RF15): the handshake of our client session decides whether the server is reached. */
static int on_event(coap_session_t *session, const coap_event_t event)
{
    if (!s_dtls || session != s_session || coap_session_get_type(session) != COAP_SESSION_TYPE_CLIENT) {
        return 0; /* coap:// is decided by the ping; or a peer's session on the node's own endpoint */
    }
    /* A completed handshake raises no event here (libcoap 4.3.5 with Mbed TLS): the CoAP task
     * watches the session state instead. Only failures are handled. */
    if (event == COAP_EVENT_DTLS_ERROR || event == COAP_EVENT_SESSION_FAILED) {
        lost_server("DTLS handshake failed");
    } else if (event == COAP_EVENT_DTLS_CLOSED || event == COAP_EVENT_SESSION_CLOSED) {
        lost_server("DTLS session closed");
    }
    return 0;
}

/* ACK (piggybacked response) or separate response to one of our POSTs. */
static coap_response_t on_response(coap_session_t *session, const coap_pdu_t *sent, const coap_pdu_t *received,
                                   const coap_mid_t mid)
{
    int id = id_from_token(received);
    coap_pdu_code_t code = coap_pdu_get_code(received);
    if (session != s_session || id < 0) {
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
    if (session != s_session) {
        /* A peer of the node's own resources (an observer that left, a failed handshake on the
         * DTLS endpoint): libcoap drops it, and it says nothing about our server. */
        return;
    }
    if (reason == COAP_NACK_TOO_MANY_RETRIES) {
        lost_server("no ACK after the retransmissions");
    } else if (reason == COAP_NACK_NOT_DELIVERABLE || reason == COAP_NACK_ICMP_ISSUE) {
        lost_server("message not deliverable");
    } else if (reason == COAP_NACK_TLS_FAILED) {
        lost_server("DTLS session failed");
    } else if (reason == COAP_NACK_RST) {
        if (sent && coap_pdu_get_code(sent) == COAP_EMPTY_CODE) {
            /* RST to our empty CON is the normal answer to a CoAP ping (RFC 7252 §4.3). libcoap
             * reports it here before the pong handler, so it is handled as the pong. */
            on_pong(session, sent, mid);
            return;
        }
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

/* PUT on <base>config (RF7'): applied only from a peer authenticated by the PSK (coaps://, RF15). */
static void on_put_config(coap_resource_t *resource, coap_session_t *session, const coap_pdu_t *request,
                          const coap_string_t *query, coap_pdu_t *response)
{
    if (coap_session_get_proto(session) != COAP_PROTO_DTLS) {
        static const char why[] = "configuration changes need coaps://";
        ESP_LOGW(TAG, "configuration change over coap:// refused");
        coap_pdu_set_code(response, COAP_RESPONSE_CODE_FORBIDDEN);
        coap_add_data(response, sizeof(why) - 1, (const uint8_t *)why);
        return;
    }
    size_t len = 0;
    const uint8_t *data = NULL;
    coap_get_data(request, &len, &data);
    bool ok = len > 0 && s_ev.on_config && s_ev.on_config((const char *)data, (int)len);
    /* The reason of a rejection is in the echo (observable GET on this resource). */
    coap_pdu_set_code(response, ok ? COAP_RESPONSE_CODE_CHANGED : COAP_RESPONSE_CODE_BAD_REQUEST);
}

/* (Re)create the client session: plain UDP, or DTLS with the PSK, which starts the handshake. */
static bool new_session(void)
{
    xSemaphoreTake(s_sess_lock, portMAX_DELAY);
    coap_session_t *old = s_session;
    s_session = NULL; /* detached first: its "closed" event is not about the new session */
    if (old) {
        coap_session_release(old);
    }
    if (s_dtls) {
        coap_dtls_cpsk_t cpsk = {
            .version = COAP_DTLS_CPSK_SETUP_VERSION,
            .psk_info = {.identity = {.s = (const uint8_t *)s_psk_id, .length = strlen(s_psk_id)},
                         .key = {.s = s_psk, .length = s_psk_len}},
        };
        s_session = coap_new_client_session_psk2(s_ctx, NULL, &s_dst, COAP_PROTO_DTLS, &cpsk);
    } else {
        s_session = coap_new_client_session(s_ctx, NULL, &s_dst, COAP_PROTO_UDP);
    }
    xSemaphoreGive(s_sess_lock);
    return s_session != NULL;
}

static void io_task(void *arg)
{
    while (s_running) {
        coap_io_process(s_ctx, IO_WAIT_MS);
        if (!s_running || s_connected) {
            continue;
        }
        int64_t now = esp_timer_get_time();
        if (s_dtls) {
            /* A new handshake each time. Once the session is established, a CoAP ping inside it
             * (answered by on_pong) confirms the server; failures arrive through on_event. */
            if (s_probing && now >= s_handshake_until) {
                lost_server("DTLS handshake timed out");
            } else if (s_probing && !s_pinged && s_session &&
                       coap_session_get_state(s_session) == COAP_SESSION_STATE_ESTABLISHED) {
                ESP_LOGI(TAG, "DTLS session established (PSK)");
                s_pinged = true;
                if (coap_session_send_ping(s_session) == COAP_INVALID_MID) {
                    lost_server("ping not sent");
                }
            } else if (!s_probing && now >= s_retry_at) {
                s_probing = true;
                s_pinged = false;
                s_handshake_until = now + HANDSHAKE_US;
                if (!new_session()) {
                    lost_server("DTLS session not created");
                }
            }
        } else if (!s_probing && now >= s_retry_at) {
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
#if CONFIG_COAP_DEBUGGING /* diagnostic builds only (Kconfig COAP_DEBUGGING) */
        coap_set_log_level(CONFIG_COAP_LOG_DEFAULT_LEVEL);
        coap_dtls_set_log_level(CONFIG_COAP_LOG_DEFAULT_LEVEL);
#else
        coap_set_log_level(COAP_LOG_WARN);
#endif
        started_up = true;
    }
    s_ev = *events;
    memset(s_recent, 0xFF, sizeof(s_recent)); /* -1: no id */

    coap_uri_t uri;
    if (coap_split_uri((const uint8_t *)cfg->uri, strlen(cfg->uri), &uri) != 0 ||
        (uri.scheme != COAP_URI_SCHEME_COAP && uri.scheme != COAP_URI_SCHEME_COAPS)) {
        return ESP_ERR_INVALID_ARG;
    }
    s_dtls = uri.scheme == COAP_URI_SCHEME_COAPS;
    if (s_dtls) {
        if (!coap_dtls_is_supported()) {
            ESP_LOGE(TAG, "coaps:// needs DTLS support in the CoAP library");
            return ESP_ERR_NOT_SUPPORTED;
        }
        if (config_get_psk(s_psk_id, sizeof(s_psk_id), s_psk, sizeof(s_psk), &s_psk_len) != ESP_OK) {
            ESP_LOGW(TAG, "coaps:// without a PSK in config.json: telemetry stays in the queue");
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (s_sess_lock == NULL) {
        s_sess_lock = xSemaphoreCreateMutex();
        if (s_sess_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    coap_addr_info_t *info = coap_resolve_address_info(&uri.host, uri.port, uri.port, uri.port, uri.port, 0,
                                                       1 << uri.scheme, COAP_RESOLVE_TYPE_REMOTE);
    if (info == NULL) {
        ESP_LOGW(TAG, "server name not resolved");
        return ESP_ERR_NOT_FOUND;
    }
    s_dst = info->addr;
    coap_free_address_info(info);

    s_ctx = coap_new_context(NULL);
    if (s_ctx == NULL) {
        return ESP_ERR_NO_MEM;
    }
    coap_register_response_handler(s_ctx, on_response);
    coap_register_nack_handler(s_ctx, on_nack);
    coap_register_pong_handler(s_ctx, on_pong);
    coap_register_event_handler(s_ctx, on_event);
    if (s_dtls) {
        /* The node's own resources: DTLS with the same PSK; any identity with the right key. */
        coap_dtls_spsk_t spsk = {
            .version = COAP_DTLS_SPSK_SETUP_VERSION,
            .psk_info = {.hint = {.s = (const uint8_t *)s_psk_id, .length = strlen(s_psk_id)},
                         .key = {.s = s_psk, .length = s_psk_len}},
        };
        if (!coap_context_set_psk2(s_ctx, &spsk)) {
            ESP_LOGE(TAG, "DTLS server PSK not set");
            stop();
            return ESP_FAIL;
        }
    }

    char resource_path[PATH_MAX_LEN];
    build_path(&uri, cfg->topic_base, resource_path, sizeof(resource_path));
    /* coaps:// opens its session (and handshake) in the CoAP task, see io_task. */
    if (!s_dtls) {
        new_session();
    }

    /* Server side: the observable resource (RF14). */
    coap_address_t listen;
    coap_address_init(&listen);
    listen.addr.sin.sin_family = AF_INET;
    listen.addr.sin.sin_port = htons(s_dtls ? LOCAL_PORT_DTLS : LOCAL_PORT);
    listen.addr.sin.sin_addr.s_addr = htonl(INADDR_ANY);
    listen.size = sizeof(struct sockaddr_in);
    coap_endpoint_t *ep = coap_new_endpoint(s_ctx, &listen, s_dtls ? COAP_PROTO_DTLS : COAP_PROTO_UDP);
    snprintf(resource_path, sizeof(resource_path), "%stelemetry", cfg->topic_base);
    coap_str_const_t *rp = coap_new_str_const((const uint8_t *)resource_path, strlen(resource_path));
    s_resource = rp ? coap_resource_init(rp, COAP_RESOURCE_FLAGS_RELEASE_URI | COAP_RESOURCE_FLAGS_NOTIFY_CON) : NULL;
    if ((!s_dtls && s_session == NULL) || ep == NULL || s_resource == NULL) {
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
    ESP_LOGI(TAG, "client ready, observable resource /%s on %s port %d", resource_path, s_dtls ? "DTLS" : "UDP",
             s_dtls ? LOCAL_PORT_DTLS : LOCAL_PORT);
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
    if (s_sess_lock) {
        xSemaphoreTake(s_sess_lock, portMAX_DELAY);
    }
    coap_session_t *old = s_session;
    s_session = NULL;
    if (old) {
        coap_session_release(old);
    }
    if (s_sess_lock) {
        xSemaphoreGive(s_sess_lock);
    }
    memset(s_psk, 0, sizeof(s_psk)); /* RNF6' */
    s_psk_len = 0;
    memset(s_psk_id, 0, sizeof(s_psk_id));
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
    if (!s_connected || s_sess_lock == NULL) {
        return -1;
    }
    xSemaphoreTake(s_sess_lock, portMAX_DELAY);
    coap_pdu_t *pdu = s_session ? coap_new_pdu(COAP_MESSAGE_CON, COAP_REQUEST_CODE_POST, s_session) : NULL;
    if (pdu == NULL) {
        xSemaphoreGive(s_sess_lock);
        return -1;
    }
    int id = (int)(s_next_id++ & 0x7FFFFFFF);
    const uint8_t token[4] = {(uint8_t)(id >> 24), (uint8_t)(id >> 16), (uint8_t)(id >> 8), (uint8_t)id};
    coap_add_token(pdu, sizeof(token), token);
    coap_add_optlist_pdu(pdu, &s_optlist);
    coap_add_data(pdu, strlen(payload), (const uint8_t *)payload);
    coap_mid_t mid = coap_send(s_session, pdu); /* coap_send frees the PDU */
    xSemaphoreGive(s_sess_lock);
    return mid == COAP_INVALID_MID ? -1 : id;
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
