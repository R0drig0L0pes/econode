/**
 * @file telemetry.h
 * @brief Network side of the node (RF5, RNF2): Wi-Fi station, SNTP and MQTT telemetry.
 *
 * Transport: one esp-mqtt client; the scheme of the configured URI selects MQTT over
 * TCP (mqtt://), TLS (mqtts://), WebSocket (ws://) or WebSocket+TLS (wss://), so the
 * transport changes by editing config.json only (docs/adr/0007-transporte-telemetria.md).
 *
 * Topics (base from config, e.g. "econode/1031/"):
 *   <base>telemetry  one JSON message per sample, QoS 1
 *   <base>status     "online" / "offline" (Last Will), QoS 1, retained
 *
 * Telemetry message (format_version 1):
 *   {"format_version":1,"node_id":1031,"seq":42,"ts":<epoch ms or 0>,"uptime_ms":...,
 *    "temp_c":23.71,"hum_pct":54.20,"status":0,"dropped":0}
 *
 * While the broker is unreachable, messages go to /sdcard/backlog.txt and are re-sent in
 * order when the connection comes back (docs/adr/0008-backlog-telemetria.md).
 *
 * Without a valid Wi-Fi configuration, or after repeated authentication failures, the
 * node is put in provisioning mode (status) until new credentials arrive (RF10).
 */
#pragma once

#include "esp_err.h"

#define TELEMETRY_FORMAT_VERSION 1

/** Requires NVS, the default event loop, config, storage and status. */
esp_err_t telemetry_start(void);
