/**
 * @file datalog.h
 * @brief Data consumer that records every sample in /sdcard/readings.csv (RF4).
 *
 * CSV columns (format version 1):
 *   format_version,seq,epoch_ms,uptime_ms,temp_c,hum_pct,status,dropped
 * epoch_ms is 0 while the clock is not synchronised; uptime_ms always orders the rows.
 * Failed readings are recorded too (status != 0, empty values), so gaps are explained.
 *
 * Lines are written in batches (menuconfig "EcoNode data log": every 30 s or 16 lines by
 * default; 0 = every sample) to save energy and card wear (docs/adr/0015).
 */
#pragma once

#include "esp_err.h"

#define DATALOG_FORMAT_VERSION 1

/** Create the queue, subscribe to the databus and start the task. */
esp_err_t datalog_start(void);
