#include "storage.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "board.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "sdkconfig.h"
#include "sdmmc_cmd.h"
#include "status.h"

static const char *TAG = "storage";

#define LOCK_TIMEOUT pdMS_TO_TICKS(2000)
#define REMOUNT_INTERVAL_US (5 * 1000 * 1000)
#define PATH_MAX_LEN 64
#define LINE_MAX_LEN 320

static sdmmc_card_t *s_card;
static int64_t s_last_mount_try;

static void make_path(char *out, const char *name)
{
    snprintf(out, PATH_MAX_LEN, STORAGE_MOUNT_POINT "/%s", name);
}

/* Caller holds the SPI lock. */
static esp_err_t mount_locked(void)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = BOARD_SPI_HOST;
    host.max_freq_khz = CONFIG_ECONODE_SD_SPI_KHZ;

    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = board_sd_cs_gpio();
    slot.host_id = host.slot;

    const esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false, /* never erase the user's card */
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };

    s_last_mount_try = esp_timer_get_time();
    esp_err_t err = esp_vfs_fat_sdspi_mount(STORAGE_MOUNT_POINT, &host, &slot, &mount_cfg, &s_card);
    if (err != ESP_OK) {
        s_card = NULL;
        status_set_sd_ok(false);
        return err;
    }
    status_set_sd_ok(true);
    ESP_LOGI(TAG, "card mounted on %s", STORAGE_MOUNT_POINT);
    return ESP_OK;
}

/* Caller holds the SPI lock. Called when an operation fails, e.g. the card was pulled out. */
static void unmount_locked(void)
{
    if (s_card) {
        esp_vfs_fat_sdcard_unmount(STORAGE_MOUNT_POINT, s_card);
        s_card = NULL;
    }
    status_set_sd_ok(false);
    ESP_LOGW(TAG, "card lost, will retry mounting");
}

/* Take the bus and make sure the card is mounted (retrying at most every few seconds). */
static esp_err_t begin(void)
{
    if (board_spi_lock(LOCK_TIMEOUT) != ESP_OK) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_card == NULL) {
        if (esp_timer_get_time() - s_last_mount_try < REMOUNT_INTERVAL_US || mount_locked() != ESP_OK) {
            board_spi_unlock();
            return ESP_ERR_INVALID_STATE;
        }
    }
    return ESP_OK;
}

esp_err_t storage_init(void)
{
    if (board_spi_lock(LOCK_TIMEOUT) != ESP_OK) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t err = mount_locked();
    board_spi_unlock();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mount failed: %s", esp_err_to_name(err));
    }
    return err;
}

bool storage_is_mounted(void)
{
    return s_card != NULL;
}

esp_err_t storage_append_line(const char *name, const char *line, const char *header)
{
    esp_err_t err = begin();
    if (err != ESP_OK) {
        return err;
    }
    char path[PATH_MAX_LEN];
    make_path(path, name);
    struct stat st;
    bool is_new = stat(path, &st) != 0;

    FILE *f = fopen(path, "a");
    if (f == NULL) {
        ESP_LOGE(TAG, "fopen %s: %s", path, strerror(errno));
        unmount_locked();
        board_spi_unlock();
        return ESP_FAIL;
    }
    bool ok = true;
    if (is_new && header) {
        ok = fprintf(f, "%s\n", header) > 0;
    }
    ok = ok && fprintf(f, "%s\n", line) > 0;
    ok = (fclose(f) == 0) && ok;
    if (!ok) {
        ESP_LOGE(TAG, "write %s failed", path);
        unmount_locked();
    }
    board_spi_unlock();
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t storage_read_lines(const char *name, long *offset, size_t max_lines,
                             storage_line_cb_t cb, void *ctx)
{
    esp_err_t err = begin();
    if (err != ESP_OK) {
        return err;
    }
    char path[PATH_MAX_LEN];
    make_path(path, name);
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        board_spi_unlock();
        return ESP_ERR_NOT_FOUND;
    }
    fseek(f, *offset, SEEK_SET);
    static char line[LINE_MAX_LEN]; /* only used with the lock held */
    size_t n = 0;
    while (n < max_lines && fgets(line, sizeof(line), f) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') {
            continue;
        }
        n++;
        if (!cb(line, ctx)) {
            break;
        }
    }
    *offset = ftell(f);
    fclose(f);
    board_spi_unlock();
    return ESP_OK;
}

esp_err_t storage_read_file(const char *name, char *buf, size_t size, size_t *len)
{
    esp_err_t err = begin();
    if (err != ESP_OK) {
        return err;
    }
    char path[PATH_MAX_LEN];
    make_path(path, name);
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        board_spi_unlock();
        return ESP_ERR_NOT_FOUND;
    }
    size_t n = fread(buf, 1, size - 1, f);
    fclose(f);
    board_spi_unlock();
    buf[n] = '\0';
    if (len) {
        *len = n;
    }
    return ESP_OK;
}

#if CONFIG_ECONODE_TEST_POWERCUT_STAGE
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
/* TEST ONLY (Kconfig ECONODE_TEST_POWERCUT_STAGE): park the writer so the board can be unplugged. */
static void powercut_wait(const char *name, int stage)
{
    for (;;) {
        ESP_LOGW(TAG, "POWER-CUT TEST stage %d: writing %s stopped, unplug the board now", stage, name);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
#endif

esp_err_t storage_write_file_atomic(const char *name, const char *data, size_t len)
{
    esp_err_t err = begin();
    if (err != ESP_OK) {
        return err;
    }
    char path[PATH_MAX_LEN];
    char tmp[PATH_MAX_LEN + 4];
    make_path(path, name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);

    FILE *f = fopen(tmp, "w");
    bool ok = f != NULL;
    if (ok) {
#if CONFIG_ECONODE_TEST_POWERCUT_STAGE == 1
        if (strcmp(name, "config.json") == 0) {
            fwrite(data, 1, len / 2, f);
            fflush(f);
            fsync(fileno(f));
            powercut_wait(name, 1);
        }
#endif
        ok = fwrite(data, 1, len, f) == len;
        ok = (fclose(f) == 0) && ok;
    }
    if (ok) {
        remove(path); /* FAT rename() does not overwrite */
#if CONFIG_ECONODE_TEST_POWERCUT_STAGE == 2
        if (strcmp(name, "config.json") == 0) {
            powercut_wait(name, 2);
        }
#endif
        ok = rename(tmp, path) == 0;
    } else {
        remove(tmp);
    }
    board_spi_unlock();
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t storage_recover_atomic(const char *name)
{
    esp_err_t err = begin();
    if (err != ESP_OK) {
        return err;
    }
    char path[PATH_MAX_LEN];
    char tmp[PATH_MAX_LEN + 4];
    make_path(path, name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);

    struct stat st;
#if CONFIG_ECONODE_TEST_POWERCUT_STAGE
    vTaskDelay(pdMS_TO_TICKS(3000)); /* TEST ONLY: let the PC reopen the serial port first */
#endif
    bool has_tmp = stat(tmp, &st) == 0;
    bool has_file = stat(path, &st) == 0;
#if CONFIG_ECONODE_TEST_POWERCUT_STAGE
    ESP_LOGW(TAG, "POWER-CUT TEST: %s %s, %s.tmp %s", name, has_file ? "present" : "missing", name,
             has_tmp ? "present" : "missing");
#endif
    bool ok = true;
    if (has_tmp && has_file) {
        ok = remove(tmp) == 0; /* power lost while writing the temporary file: keep the old one */
        ESP_LOGW(TAG, "%s: interrupted write discarded", name);
    } else if (has_tmp) {
        ok = rename(tmp, path) == 0; /* power lost between remove and rename: finish it */
        ESP_LOGW(TAG, "%s: interrupted replacement completed", name);
    }
    board_spi_unlock();
    return ok ? ESP_OK : ESP_FAIL;
}

long storage_file_size(const char *name)
{
    if (begin() != ESP_OK) {
        return -1;
    }
    char path[PATH_MAX_LEN];
    make_path(path, name);
    struct stat st;
    long size = stat(path, &st) == 0 ? (long)st.st_size : -1;
    board_spi_unlock();
    return size;
}

esp_err_t storage_remove(const char *name)
{
    esp_err_t err = begin();
    if (err != ESP_OK) {
        return err;
    }
    char path[PATH_MAX_LEN];
    make_path(path, name);
    int rc = remove(path);
    board_spi_unlock();
    return rc == 0 ? ESP_OK : ESP_FAIL;
}
