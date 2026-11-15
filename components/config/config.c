#include "config.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cJSON.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "storage.h"

static const char *TAG = "config";

#define MAX_LISTENERS 8
#define MAX_FILE_BYTES 4096

typedef struct {
    int config_version;
    uint16_t node_id;
    uint8_t turma;
    char gatt_uuid[CONFIG_UUID_STR_LEN + 1];
    char ble_name[CONFIG_NAME_MAX_LEN + 1];
    uint32_t sample_period_s;
    char wifi_ssid[CONFIG_SSID_MAX_LEN + 1];
    char wifi_password[CONFIG_PASSWORD_MAX_LEN + 1];
    char telemetry_uri[CONFIG_URI_MAX_LEN + 1];
    char topic_base[CONFIG_TOPIC_MAX_LEN + 1];
} config_data_t;

/* Group values (turma 3, NMEC 113811 + 112822 -> D = 1, node_id = 1031 = 0x0407). */
static const config_data_t DEFAULTS = {
    .config_version = CONFIG_FILE_VERSION,
    .node_id = 1031,
    .turma = 3,
    .gatt_uuid = "E0C0DE00-0000-4000-8000-000000000407",
    .ble_name = "EcoNode-1031",
    .sample_period_s = 2, /* DHT20 datasheet recommends >= 2 s to limit self-heating */
    .wifi_ssid = "",
    .wifi_password = "",
    .telemetry_uri = "",
    .topic_base = "econode/1031/",
};

static config_data_t s_cfg = DEFAULTS;
static SemaphoreHandle_t s_lock;
static char s_name[32];

static struct {
    config_listener_t cb;
    void *ctx;
} s_listeners[MAX_LISTENERS];
static size_t s_num_listeners;

/* ---- helpers ------------------------------------------------------------------------ */

static void lock(void)
{
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (s_lock) {
        xSemaphoreGive(s_lock);
    }
}

static void notify(config_key_t key)
{
    /* Listeners are only added during start-up, so the array is stable here. */
    for (size_t i = 0; i < s_num_listeners; i++) {
        s_listeners[i].cb(key, s_listeners[i].ctx);
    }
}

static esp_err_t copy_out(char *dst, size_t len, const char *src)
{
    if (dst == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    size_t n = strlen(src);
    esp_err_t err = ESP_OK;
    if (n >= len) {
        err = ESP_ERR_INVALID_SIZE;
    } else {
        memcpy(dst, src, n + 1);
    }
    unlock();
    return err;
}

static bool period_valid(double p)
{
    return p >= CONFIG_SAMPLE_PERIOD_MIN_S && p <= CONFIG_SAMPLE_PERIOD_MAX_S && p == (uint32_t)p;
}

static bool uri_valid(const char *uri)
{
    /* Empty URI = telemetry disabled. Supported schemes: mqtt(s):// and ws(s)://. */
    if (uri[0] == '\0') {
        return true;
    }
    return strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "mqtts://", 8) == 0 ||
           strncmp(uri, "ws://", 5) == 0 || strncmp(uri, "wss://", 6) == 0;
}

/* Copy a JSON string field into dst if present, a string and short enough. */
static void read_string(const cJSON *obj, const char *name, char *dst, size_t dst_size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, name);
    if (item == NULL) {
        return;
    }
    if (!cJSON_IsString(item) || strlen(item->valuestring) >= dst_size) {
        ESP_LOGW(TAG, "field '%s' invalid, keeping default", name);
        return;
    }
    strcpy(dst, item->valuestring);
}

static void parse(const cJSON *root, config_data_t *out)
{
    const cJSON *ver = cJSON_GetObjectItemCaseSensitive(root, "config_version");
    if (cJSON_IsNumber(ver)) {
        out->config_version = ver->valueint;
        if (ver->valueint != CONFIG_FILE_VERSION) {
            ESP_LOGW(TAG, "config_version %d, firmware expects %d", ver->valueint, CONFIG_FILE_VERSION);
        }
    } else {
        ESP_LOGW(TAG, "config_version missing");
    }

    const cJSON *node = cJSON_GetObjectItemCaseSensitive(root, "node");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(node, "node_id");
    if (cJSON_IsNumber(id) && id->valueint > 0 && id->valueint <= 0xFFFF) {
        out->node_id = (uint16_t)id->valueint;
    }
    const cJSON *turma = cJSON_GetObjectItemCaseSensitive(node, "turma");
    if (cJSON_IsNumber(turma)) {
        out->turma = (uint8_t)turma->valueint;
    }
    read_string(node, "gatt_service_uuid", out->gatt_uuid, sizeof(out->gatt_uuid));
    read_string(node, "ble_name", out->ble_name, sizeof(out->ble_name));

    const cJSON *sampling = cJSON_GetObjectItemCaseSensitive(root, "sampling");
    const cJSON *period = cJSON_GetObjectItemCaseSensitive(sampling, "period_s");
    if (cJSON_IsNumber(period)) {
        if (period_valid(period->valuedouble)) {
            out->sample_period_s = (uint32_t)period->valuedouble;
        } else {
            ESP_LOGW(TAG, "period_s out of range [%d, %d], keeping %" PRIu32,
                     CONFIG_SAMPLE_PERIOD_MIN_S, CONFIG_SAMPLE_PERIOD_MAX_S, out->sample_period_s);
        }
    }

    const cJSON *wifi = cJSON_GetObjectItemCaseSensitive(root, "wifi");
    read_string(wifi, "ssid", out->wifi_ssid, sizeof(out->wifi_ssid));
    read_string(wifi, "password", out->wifi_password, sizeof(out->wifi_password));

    const cJSON *tel = cJSON_GetObjectItemCaseSensitive(root, "telemetry");
    char uri[CONFIG_URI_MAX_LEN + 1] = "";
    read_string(tel, "uri", uri, sizeof(uri));
    if (uri_valid(uri)) {
        strcpy(out->telemetry_uri, uri);
    } else {
        ESP_LOGW(TAG, "telemetry uri has an unsupported scheme, telemetry disabled");
    }
    read_string(tel, "topic_base", out->topic_base, sizeof(out->topic_base));
}

static char *read_file(const char *name)
{
    char *buf = malloc(MAX_FILE_BYTES + 1);
    if (buf == NULL) {
        return NULL;
    }
    if (storage_read_file(name, buf, MAX_FILE_BYTES + 1, NULL) != ESP_OK) {
        free(buf);
        return NULL;
    }
    return buf;
}

/* The GATT UUID must end in the node_id (spec section 2.1.3); a mismatch is a typo. */
static void check_uuid(const config_data_t *c)
{
    char expected[5];
    snprintf(expected, sizeof(expected), "%04X", c->node_id);
    size_t n = strlen(c->gatt_uuid);
    if (n < 4 || strcasecmp(c->gatt_uuid + n - 4, expected) != 0) {
        ESP_LOGW(TAG, "gatt_service_uuid does not end in node_id 0x%s", expected);
    }
}

/* ---- public API --------------------------------------------------------------------- */

esp_err_t config_init(const char *name)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    strlcpy(s_name, name, sizeof(s_name));

    char *text = read_file(name);
    if (text == NULL) {
        ESP_LOGE(TAG, "cannot read %s, using built-in defaults", name);
        return ESP_ERR_NOT_FOUND;
    }
    cJSON *root = cJSON_Parse(text);
    free(text);
    if (root == NULL) {
        ESP_LOGE(TAG, "%s is not valid JSON, using built-in defaults", name);
        return ESP_ERR_INVALID_STATE;
    }

    config_data_t tmp = DEFAULTS;
    parse(root, &tmp);
    cJSON_Delete(root);
    check_uuid(&tmp);

    lock();
    s_cfg = tmp;
    unlock();

    /* No secrets here: only whether Wi-Fi is configured. */
    ESP_LOGI(TAG, "loaded v%d: node_id=%u period=%" PRIu32 "s wifi=%s telemetry=%s",
             tmp.config_version, tmp.node_id, tmp.sample_period_s,
             tmp.wifi_ssid[0] ? "configured" : "not configured",
             tmp.telemetry_uri[0] ? "enabled" : "disabled");
    return ESP_OK;
}

int config_get_config_version(void)
{
    lock();
    int v = s_cfg.config_version;
    unlock();
    return v;
}

uint16_t config_get_node_id(void)
{
    lock();
    uint16_t v = s_cfg.node_id;
    unlock();
    return v;
}

uint32_t config_get_sample_period_s(void)
{
    lock();
    uint32_t v = s_cfg.sample_period_s;
    unlock();
    return v;
}

esp_err_t config_get_gatt_uuid(char *buf, size_t len) { return copy_out(buf, len, s_cfg.gatt_uuid); }
esp_err_t config_get_ble_name(char *buf, size_t len) { return copy_out(buf, len, s_cfg.ble_name); }
esp_err_t config_get_wifi_ssid(char *buf, size_t len) { return copy_out(buf, len, s_cfg.wifi_ssid); }
esp_err_t config_get_wifi_password(char *buf, size_t len) { return copy_out(buf, len, s_cfg.wifi_password); }
esp_err_t config_get_telemetry_uri(char *buf, size_t len) { return copy_out(buf, len, s_cfg.telemetry_uri); }
esp_err_t config_get_topic_base(char *buf, size_t len) { return copy_out(buf, len, s_cfg.topic_base); }

bool config_has_network(void)
{
    lock();
    bool v = s_cfg.wifi_ssid[0] != '\0';
    unlock();
    return v;
}

esp_err_t config_set_sample_period_s(uint32_t period_s)
{
    if (!period_valid(period_s)) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    s_cfg.sample_period_s = period_s;
    unlock();
    ESP_LOGI(TAG, "sample period set to %" PRIu32 " s", period_s);
    notify(CONFIG_KEY_SAMPLE_PERIOD);
    return ESP_OK;
}

esp_err_t config_set_wifi_credentials(const char *ssid, const char *password)
{
    if (ssid == NULL || password == NULL || strlen(ssid) == 0 ||
        strlen(ssid) > CONFIG_SSID_MAX_LEN || strlen(password) > CONFIG_PASSWORD_MAX_LEN) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    strcpy(s_cfg.wifi_ssid, ssid);
    strcpy(s_cfg.wifi_password, password);
    unlock();
    ESP_LOGI(TAG, "wifi credentials updated"); /* never log the values */
    notify(CONFIG_KEY_WIFI);
    return ESP_OK;
}

esp_err_t config_set_telemetry_uri(const char *uri)
{
    if (uri == NULL || strlen(uri) > CONFIG_URI_MAX_LEN || !uri_valid(uri)) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    strcpy(s_cfg.telemetry_uri, uri);
    unlock();
    ESP_LOGI(TAG, "telemetry uri set to %s", uri);
    notify(CONFIG_KEY_TELEMETRY_URI);
    return ESP_OK;
}

esp_err_t config_persist(void)
{
    lock();
    config_data_t c = s_cfg;
    unlock();

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "config_version", CONFIG_FILE_VERSION);
    cJSON *node = cJSON_AddObjectToObject(root, "node");
    cJSON_AddNumberToObject(node, "node_id", c.node_id);
    cJSON_AddNumberToObject(node, "turma", c.turma);
    cJSON_AddStringToObject(node, "gatt_service_uuid", c.gatt_uuid);
    cJSON_AddStringToObject(node, "ble_name", c.ble_name);
    cJSON *sampling = cJSON_AddObjectToObject(root, "sampling");
    cJSON_AddNumberToObject(sampling, "period_s", c.sample_period_s);
    cJSON *wifi = cJSON_AddObjectToObject(root, "wifi");
    cJSON_AddStringToObject(wifi, "ssid", c.wifi_ssid);
    cJSON_AddStringToObject(wifi, "password", c.wifi_password);
    cJSON *tel = cJSON_AddObjectToObject(root, "telemetry");
    cJSON_AddStringToObject(tel, "uri", c.telemetry_uri);
    cJSON_AddStringToObject(tel, "topic_base", c.topic_base);

    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    memset(&c, 0, sizeof(c)); /* scrub the copy of the password */
    if (text == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* Written to a temporary file first, so a power loss never leaves a half-written config. */
    esp_err_t err = storage_write_file_atomic(s_name, text, strlen(text));
    memset(text, 0, strlen(text));
    free(text);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving %s failed: %s", s_name, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "configuration saved to %s", s_name);
    return ESP_OK;
}

esp_err_t config_add_listener(config_listener_t cb, void *ctx)
{
    if (cb == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_num_listeners >= MAX_LISTENERS) {
        return ESP_ERR_NO_MEM;
    }
    s_listeners[s_num_listeners].cb = cb;
    s_listeners[s_num_listeners].ctx = ctx;
    s_num_listeners++;
    return ESP_OK;
}
