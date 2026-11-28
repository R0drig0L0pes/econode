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
 * Telemetry message (format_version 2):
 *   {"format_version":2,"node_id":1031,"seq":42,"boot":7,"ts":<epoch ms or 0>,"synced":1,
 *    "uptime_ms":...,"temp_c":23.71,"hum_pct":54.20,"status":0,"dropped":0,"pending":1,"lost":0,"battery":100}
 *   seq is monotonic across restarts; boot counts restarts; synced: 1 = ts from SNTP at
 *   acquisition, 0 = clock not set (ts 0), 2 = ts rebuilt from uptime_ms after a later sync in
 *   the same boot; pending = readings not yet confirmed by the server (RF18); lost = readings
 *   dropped because the card was unavailable and the RAM queue was full; battery = supply level
 *   (RF19: 100 % on USB, or the simulated value, see power.h).
 *
 * Delivery (RF4', RF5', RF17): every reading is appended to /sdcard/backlog.txt before it is
 * sent, and counts as delivered only when its PUBACK arrives; /sdcard/backlog.idx keeps the
 * offset of the first unconfirmed reading, so the state survives a restart. Readings are
 * published in acquisition order, at most 8 awaiting confirmation; after a disconnection the
 * unconfirmed ones are sent again (duplicates are possible: seq identifies them). Without a
 * card, readings wait in a 32-entry RAM queue. The task is woken only by notifications.
 *
 * Without a valid Wi-Fi configuration, or after repeated authentication failures, the
 * node is put in provisioning mode (status) until new credentials arrive (RF10).
 */
#pragma once

#include "esp_err.h"

#define TELEMETRY_FORMAT_VERSION 2

/** Requires NVS, the default event loop, config, storage and status. */
esp_err_t telemetry_start(void);
