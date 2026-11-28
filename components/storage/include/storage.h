/**
 * @file storage.h
 * @brief microSD card service: mount, automatic remount and line-oriented file access.
 *
 * This is a platform service used by several modules (config, oplog, datalog,
 * telemetry backlog), not a data consumer, so using it does not couple consumers to each
 * other (docs/adr/0014-storage-como-servico.md). Every operation takes the shared SPI bus
 * lock, opens, works and closes the file, so a card pulled out never leaves a file open.
 *
 * File names are relative to the card root (e.g. "readings.csv").
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

/** VFS mount point of the card. */
#define STORAGE_MOUNT_POINT "/sdcard"

/** Called for each line by storage_read_lines(); return false to stop early. */
typedef bool (*storage_line_cb_t)(const char *line, void *ctx);

/**
 * @brief Mount the FAT filesystem of the card. Never formats the card.
 *
 * Requires board_init(). If it fails, later operations retry the mount at most every
 * few seconds, so inserting a card at run time is detected.
 */
esp_err_t storage_init(void);

/** @return true while the card is mounted. */
bool storage_is_mounted(void);

/**
 * @brief Append one line (a '\n' is added) to a file.
 * @param header Written first if the file does not exist yet; may be NULL.
 */
esp_err_t storage_append_line(const char *name, const char *line, const char *header);

/**
 * @brief Call @p cb for up to @p max_lines lines of a file, starting at byte @p *offset.
 *
 * Reading in batches lets the caller do slow work (e.g. publishing) between calls
 * without holding the SPI bus. On return @p *offset points to the next unread line.
 *
 * @return ESP_OK, ESP_ERR_NOT_FOUND if the file does not exist, or another error.
 */
esp_err_t storage_read_lines(const char *name, long *offset, size_t max_lines,
                             storage_line_cb_t cb, void *ctx);

/** @brief Read a whole (small) file into a NUL-terminated buffer. */
esp_err_t storage_read_file(const char *name, char *buf, size_t size, size_t *len);

/** @brief Write a whole file atomically (temporary file, then rename). */
esp_err_t storage_write_file_atomic(const char *name, const char *data, size_t len);

/**
 * @brief Finish or undo a storage_write_file_atomic() interrupted by a power loss (RF7').
 *
 * The temporary file is only renamed after it was written and closed, and the old file is
 * removed just before the rename. So a temporary file next to the old one is an interrupted
 * write (discarded), and a temporary file alone is a complete one (renamed into place).
 *
 * @return ESP_OK if nothing was left over or it was resolved.
 */
esp_err_t storage_recover_atomic(const char *name);

/** @return size of the file in bytes, or -1 if it does not exist. */
long storage_file_size(const char *name);

esp_err_t storage_remove(const char *name);
