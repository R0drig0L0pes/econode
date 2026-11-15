/**
 * @file oplog.h
 * @brief Operations log (audit trail) on the card: /sdcard/ops.log.
 *
 * Line format (version 1), ';'-separated:
 *   format_version;epoch_ms;uptime_ms;level;module;message
 * epoch_ms is 0 until the clock is synchronised.
 *
 * oplog_write() never blocks: the entry is queued and written by a low-priority task.
 * If the queue is full the entry is dropped and counted.
 *
 * SECURITY (RNF6): never pass credentials in the message.
 */
#pragma once

#include "esp_err.h"

#define OPLOG_FORMAT_VERSION 1

/** Start the writer task. Requires the storage service. */
esp_err_t oplog_init(void);

/**
 * @brief Queue an entry. Usable from any task (not from ISRs).
 * @param level 'I' info, 'W' warning, 'E' error.
 */
void oplog_write(char level, const char *module, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
