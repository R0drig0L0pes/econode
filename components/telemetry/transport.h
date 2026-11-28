/*
 * Telemetry transport interface (RF13), private to the telemetry component.
 *
 * The scheme of the configured URI selects the implementation (transport_for_uri). The
 * persistent queue in telemetry.c only sees this interface: it publishes one reading at a
 * time and waits for on_delivered, which each transport raises on its own confirmation
 * (PUBACK for MQTT with QoS 1; ACK of a CON message for CoAP), as RF5' requires.
 * Adding a transport means one new implementation and one entry in transport.c.
 *
 * The same channel carries configuration (RF7'): changes received by the transport go to
 * on_config, and the echo of the current configuration goes out through echo().
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    void (*on_connected)(void);
    void (*on_disconnected)(void);
    void (*on_delivered)(int msg_id); /* the server confirmed the message with this id */
    /* A configuration change received from the server side; returns true if it was applied. */
    bool (*on_config)(const char *json, int len);
} transport_events_t;

typedef struct {
    const char *uri;        /* full URI from config.json; never logged (it may hold credentials) */
    const char *topic_base; /* e.g. "econode/1031/" */
    const char *client_id;  /* e.g. "econode-1031" */
} transport_config_t;

typedef struct {
    const char *name;
    bool (*handles)(const char *uri);
    /* Called from the telemetry task; events arrive from the transport's own task. */
    esp_err_t (*start)(const transport_config_t *cfg, const transport_events_t *events);
    void (*stop)(void);
    /* Send one reading; returns its id (>= 0) to match on_delivered, or < 0 if not sent. */
    int (*publish)(const char *payload);
    /* Optional: every new reading at acquisition, connected or not (CoAP observable resource). */
    void (*offer)(const char *payload);
    /* Optional: publish the current configuration (JSON without secrets), RF7'. */
    void (*echo)(const char *json);
} transport_t;

/** The transport for the scheme of @p uri, or NULL if no transport handles it. */
const transport_t *transport_for_uri(const char *uri);

/** Length of the scheme of @p uri, including "://" (for logging without credentials). */
int transport_scheme_len(const char *uri);

extern const transport_t transport_mqtt;
extern const transport_t transport_coap;
