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
    char psk_identity[CONFIG_PSK_ID_MAX_LEN + 1]; /* coaps:// (RF15) */
    uint8_t psk[CONFIG_PSK_MAX_LEN];              /* SECRET (RNF6') */
    size_t psk_len;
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

/* RF7': network settings known to work, kept while new ones are on trial. */
typedef struct {
    char wifi_ssid[CONFIG_SSID_MAX_LEN + 1];
    char wifi_password[CONFIG_PASSWORD_MAX_LEN + 1];
    char telemetry_uri[CONFIG_URI_MAX_LEN + 1];
    char psk_identity[CONFIG_PSK_ID_MAX_LEN + 1];
    uint8_t psk[CONFIG_PSK_MAX_LEN];
    size_t psk_len;
} net_settings_t;

static bool s_trial;
static net_settings_t s_good;
static config_source_t s_trial_src;
static config_source_t s_last_src;
static config_result_t s_last_result = CONFIG_RESULT_NONE;
static char s_last_why[48];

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
    /* Empty URI = telemetry disabled. Supported schemes: mqtt(s)://, ws(s)://, coap:// (RF12)
     * and coaps:// with DTLS and PSK (RF15). */
    if (uri[0] == '\0') {
        return true;
    }
    return strncmp(uri, "mqtt://", 7) == 0 || strncmp(uri, "mqtts://", 8) == 0 ||
           strncmp(uri, "ws://", 5) == 0 || strncmp(uri, "wss://", 6) == 0 || strncmp(uri, "coap://", 7) == 0 ||
           strncmp(uri, "coaps://", 8) == 0;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* Hex string -> bytes; returns the byte count, or 0 if the string is not valid hex or too long. */
static size_t hex_to_bytes(const char *hex, uint8_t *out, size_t max)
{
    size_t n = strlen(hex);
    if (n == 0 || n % 2 != 0 || n / 2 > max) {
        return 0;
    }
    for (size_t i = 0; i < n / 2; i++) {
        int hi = hex_digit(hex[2 * i]);
        int lo = hex_digit(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            return 0;
        }
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return n / 2;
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
    /* coaps:// (RF15): PSK identity and key; the key is hex so any bytes can be used. */
    read_string(tel, "psk_identity", out->psk_identity, sizeof(out->psk_identity));
    const cJSON *psk = cJSON_GetObjectItemCaseSensitive(tel, "psk");
    if (cJSON_IsString(psk) && psk->valuestring[0]) {
        out->psk_len = hex_to_bytes(psk->valuestring, out->psk, sizeof(out->psk));
        if (out->psk_len == 0) {
            ESP_LOGW(TAG, "field 'psk' invalid (hex, at most %d bytes)", CONFIG_PSK_MAX_LEN);
        }
    }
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

    /* A save interrupted by a power loss is finished or undone before reading (RF7'). */
    storage_recover_atomic(name);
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

    /* No secrets here: only whether Wi-Fi and the PSK are configured. */
    ESP_LOGI(TAG, "loaded v%d: node_id=%u period=%" PRIu32 "s wifi=%s telemetry=%s psk=%s",
             tmp.config_version, tmp.node_id, tmp.sample_period_s,
             tmp.wifi_ssid[0] ? "configured" : "not configured",
             tmp.telemetry_uri[0] ? "enabled" : "disabled", tmp.psk_len ? "configured" : "not configured");
    memset(&tmp, 0, sizeof(tmp));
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

esp_err_t config_get_telemetry_uri_public(char *buf, size_t len)
{
    char uri[CONFIG_URI_MAX_LEN + 1];
    esp_err_t err = copy_out(uri, sizeof(uri), s_cfg.telemetry_uri);
    if (err != ESP_OK) {
        return err;
    }
    /* Userinfo is everything between "://" and the last '@' before the path (RFC 3986 §3.2). */
    const char *auth = strstr(uri, "://");
    auth = auth ? auth + 3 : uri;
    size_t auth_len = strcspn(auth, "/?#");
    const char *at = NULL;
    for (const char *p = auth; p < auth + auth_len; p++) {
        if (*p == '@') {
            at = p;
        }
    }
    int n = at ? snprintf(buf, len, "%.*s***%s", (int)(auth - uri), uri, at)
               : snprintf(buf, len, "%s", uri);
    memset(uri, 0, sizeof(uri));
    return (n < 0 || (size_t)n >= len) ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

esp_err_t config_get_psk(char *identity, size_t id_len, uint8_t *key, size_t key_size, size_t *key_len)
{
    if (identity == NULL || key == NULL || key_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    esp_err_t err = ESP_OK;
    if (s_cfg.psk_len == 0) {
        err = ESP_ERR_NOT_FOUND;
    } else if (strlen(s_cfg.psk_identity) >= id_len || s_cfg.psk_len > key_size) {
        err = ESP_ERR_INVALID_SIZE;
    } else {
        strcpy(identity, s_cfg.psk_identity);
        memcpy(key, s_cfg.psk, s_cfg.psk_len);
        *key_len = s_cfg.psk_len;
    }
    unlock();
    return err;
}

bool config_has_network(void)
{
    lock();
    bool v = s_cfg.wifi_ssid[0] != '\0';
    unlock();
    return v;
}

/* ---- changes (RF7') ----------------------------------------------------------------- */

static const char *const SOURCE_NAMES[] = {"gatt", "mqtt", "coap"};
static const char *const RESULT_NAMES[] = {"none", "applied", "rejected", "trial", "confirmed", "reverted"};

static void set_result(config_source_t src, config_result_t res, const char *why)
{
    lock();
    s_last_src = src;
    s_last_result = res;
    strlcpy(s_last_why, why ? why : "", sizeof(s_last_why));
    unlock();
    notify(CONFIG_KEY_RESULT);
}

/* Called with the lock held, before a network setting changes. A trial needs settings to
 * go back to: with no Wi-Fi or no server configured there is nothing known to work. */
static bool begin_trial_locked(config_source_t src)
{
    if (s_trial) {
        s_trial_src = src;
        return true; /* keep the settings from before the first change */
    }
    if (s_cfg.wifi_ssid[0] == '\0' || s_cfg.telemetry_uri[0] == '\0') {
        return false;
    }
    strcpy(s_good.wifi_ssid, s_cfg.wifi_ssid);
    strcpy(s_good.wifi_password, s_cfg.wifi_password);
    strcpy(s_good.telemetry_uri, s_cfg.telemetry_uri);
    strcpy(s_good.psk_identity, s_cfg.psk_identity);
    memcpy(s_good.psk, s_cfg.psk, sizeof(s_good.psk));
    s_good.psk_len = s_cfg.psk_len;
    s_trial = true;
    s_trial_src = src;
    return true;
}

static esp_err_t set_period(uint32_t period_s, config_source_t src)
{
    if (!period_valid(period_s)) {
        set_result(src, CONFIG_RESULT_REJECTED, "period_s out of range");
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    s_cfg.sample_period_s = period_s;
    unlock();
    ESP_LOGI(TAG, "sample period set to %" PRIu32 " s (%s)", period_s, SOURCE_NAMES[src]);
    notify(CONFIG_KEY_SAMPLE_PERIOD);
    set_result(src, CONFIG_RESULT_APPLIED, NULL);
    return ESP_OK;
}

static bool uri_acceptable(const char *uri)
{
    return uri != NULL && strlen(uri) <= CONFIG_URI_MAX_LEN && uri_valid(uri);
}

static esp_err_t set_uri(const char *uri, config_source_t src)
{
    if (!uri_acceptable(uri)) {
        set_result(src, CONFIG_RESULT_REJECTED, "uri scheme not supported");
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    bool same = strcmp(s_cfg.telemetry_uri, uri) == 0;
    /* Disabling telemetry has no server to reach: applied without a trial. */
    bool trial = !same && uri[0] != '\0' && begin_trial_locked(src);
    strcpy(s_cfg.telemetry_uri, uri);
    unlock();
    /* Only the scheme: a URI can carry credentials (user:pass@host), never logged (RNF6'). */
    const char *sep = strstr(uri, "://");
    ESP_LOGI(TAG, "telemetry uri set (%.*s, %s)%s", sep ? (int)(sep - uri) + 3 : 0, uri, SOURCE_NAMES[src],
             trial ? ", on trial" : "");
    if (!same) {
        notify(CONFIG_KEY_TELEMETRY_URI);
    }
    set_result(src, trial ? CONFIG_RESULT_TRIAL : CONFIG_RESULT_APPLIED, NULL);
    return ESP_OK;
}

esp_err_t config_set_sample_period_s(uint32_t period_s)
{
    return set_period(period_s, CONFIG_SRC_GATT);
}

esp_err_t config_set_wifi_credentials(const char *ssid, const char *password)
{
    if (ssid == NULL || password == NULL || strlen(ssid) == 0 ||
        strlen(ssid) > CONFIG_SSID_MAX_LEN || strlen(password) > CONFIG_PASSWORD_MAX_LEN) {
        set_result(CONFIG_SRC_GATT, CONFIG_RESULT_REJECTED, "wifi credentials invalid");
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    bool trial = begin_trial_locked(CONFIG_SRC_GATT);
    strcpy(s_cfg.wifi_ssid, ssid);
    strcpy(s_cfg.wifi_password, password);
    unlock();
    ESP_LOGI(TAG, "wifi credentials updated%s", trial ? ", on trial" : ""); /* never log the values */
    notify(CONFIG_KEY_WIFI);
    set_result(CONFIG_SRC_GATT, trial ? CONFIG_RESULT_TRIAL : CONFIG_RESULT_APPLIED, NULL);
    return ESP_OK;
}

esp_err_t config_set_telemetry_uri(const char *uri)
{
    return set_uri(uri, CONFIG_SRC_GATT);
}

esp_err_t config_set_psk(const char *identity, const uint8_t *key, size_t key_len)
{
    if (identity == NULL || key == NULL || strlen(identity) == 0 || strlen(identity) > CONFIG_PSK_ID_MAX_LEN ||
        key_len == 0 || key_len > CONFIG_PSK_MAX_LEN) {
        set_result(CONFIG_SRC_GATT, CONFIG_RESULT_REJECTED, "psk invalid");
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    /* The PSK is a network setting only while coaps:// is in use: then a wrong key is reverted. */
    bool in_use = strncmp(s_cfg.telemetry_uri, "coaps://", 8) == 0;
    bool trial = in_use && begin_trial_locked(CONFIG_SRC_GATT);
    strcpy(s_cfg.psk_identity, identity);
    memset(s_cfg.psk, 0, sizeof(s_cfg.psk));
    memcpy(s_cfg.psk, key, key_len);
    s_cfg.psk_len = key_len;
    unlock();
    ESP_LOGI(TAG, "psk updated (%u bytes)%s", (unsigned)key_len, trial ? ", on trial" : ""); /* never the value */
    if (in_use) {
        notify(CONFIG_KEY_TELEMETRY_URI); /* the transport restarts with the new key */
    }
    set_result(CONFIG_SRC_GATT, trial ? CONFIG_RESULT_TRIAL : CONFIG_RESULT_APPLIED, NULL);
    return ESP_OK;
}

static esp_err_t reject(cJSON *root, config_source_t src, const char *why)
{
    cJSON_Delete(root);
    ESP_LOGW(TAG, "change from %s rejected: %s", SOURCE_NAMES[src], why);
    set_result(src, CONFIG_RESULT_REJECTED, why);
    return ESP_ERR_INVALID_ARG;
}

esp_err_t config_apply_json(const char *json, size_t len, config_source_t src)
{
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!cJSON_IsObject(root)) {
        return reject(root, src, "not a JSON object");
    }
    /* Validate everything first: a message is applied whole or not at all. */
    const cJSON *period = NULL;
    const cJSON *uri = NULL;
    for (const cJSON *it = root->child; it != NULL; it = it->next) {
        if (strcmp(it->string, "period_s") == 0) {
            if (!cJSON_IsNumber(it) || !period_valid(it->valuedouble)) {
                return reject(root, src, "period_s out of range");
            }
            period = it;
        } else if (strcmp(it->string, "uri") == 0) {
            if (!cJSON_IsString(it) || !uri_acceptable(it->valuestring)) {
                return reject(root, src, "uri scheme not supported");
            }
            uri = it;
        } else {
            /* Includes the Wi-Fi credentials: only over the authenticated GATT link (RF9'). */
            return reject(root, src, "field not accepted");
        }
    }
    if (period == NULL && uri == NULL) {
        return reject(root, src, "no field to change");
    }
    if (period) {
        set_period((uint32_t)period->valuedouble, src);
    }
    if (uri) {
        set_uri(uri->valuestring, src);
    }
    cJSON_Delete(root);
    return ESP_OK;
}

bool config_trial_active(void)
{
    lock();
    bool v = s_trial;
    unlock();
    return v;
}

void config_trial_commit(void)
{
    lock();
    bool was = s_trial;
    s_trial = false;
    memset(&s_good, 0, sizeof(s_good));
    config_source_t src = s_trial_src;
    unlock();
    if (was) {
        ESP_LOGI(TAG, "new network settings confirmed");
        config_persist();
        set_result(src, CONFIG_RESULT_CONFIRMED, NULL);
    }
}

void config_trial_revert(void)
{
    lock();
    if (!s_trial) {
        unlock();
        return;
    }
    bool wifi = strcmp(s_cfg.wifi_ssid, s_good.wifi_ssid) != 0 || strcmp(s_cfg.wifi_password, s_good.wifi_password) != 0;
    bool uri = strcmp(s_cfg.telemetry_uri, s_good.telemetry_uri) != 0 ||
               strcmp(s_cfg.psk_identity, s_good.psk_identity) != 0 || s_cfg.psk_len != s_good.psk_len ||
               memcmp(s_cfg.psk, s_good.psk, sizeof(s_cfg.psk)) != 0;
    strcpy(s_cfg.wifi_ssid, s_good.wifi_ssid);
    strcpy(s_cfg.wifi_password, s_good.wifi_password);
    strcpy(s_cfg.telemetry_uri, s_good.telemetry_uri);
    strcpy(s_cfg.psk_identity, s_good.psk_identity);
    memcpy(s_cfg.psk, s_good.psk, sizeof(s_cfg.psk));
    s_cfg.psk_len = s_good.psk_len;
    memset(&s_good, 0, sizeof(s_good));
    s_trial = false;
    config_source_t src = s_trial_src;
    unlock();
    ESP_LOGW(TAG, "server not reached in %d s: previous network settings restored", CONFIG_TRIAL_S);
    if (wifi) {
        notify(CONFIG_KEY_WIFI);
    }
    if (uri) {
        notify(CONFIG_KEY_TELEMETRY_URI);
    }
    set_result(src, CONFIG_RESULT_REVERTED, NULL); /* the file already holds these settings */
}

esp_err_t config_echo_json(char *buf, size_t len)
{
    lock();
    const char *sep = strstr(s_cfg.telemetry_uri, "://");
    int scheme = sep ? (int)(sep - s_cfg.telemetry_uri) + 3 : 0;
    int n = snprintf(buf, len,
                     "{\"config_version\":%d,\"node_id\":%u,\"period_s\":%" PRIu32 ",\"uri_scheme\":\"%.*s\","
                     "\"wifi_configured\":%s,\"psk_configured\":%s,\"trial\":%s,\"last_change\":{\"source\":\"%s\","
                     "\"result\":\"%s\",\"detail\":\"%s\"}}",
                     s_cfg.config_version, s_cfg.node_id, s_cfg.sample_period_s, scheme, s_cfg.telemetry_uri,
                     s_cfg.wifi_ssid[0] ? "true" : "false", s_cfg.psk_len ? "true" : "false", s_trial ? "true" : "false",
                     s_last_result == CONFIG_RESULT_NONE ? "" : SOURCE_NAMES[s_last_src], RESULT_NAMES[s_last_result],
                     s_last_why);
    unlock();
    return (n > 0 && (size_t)n < len) ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

esp_err_t config_persist(void)
{
    lock();
    config_data_t c = s_cfg;
    if (s_trial) {
        /* Network settings on trial are not saved: a reboot returns to the ones known to work. */
        strcpy(c.wifi_ssid, s_good.wifi_ssid);
        strcpy(c.wifi_password, s_good.wifi_password);
        strcpy(c.telemetry_uri, s_good.telemetry_uri);
        strcpy(c.psk_identity, s_good.psk_identity);
        memcpy(c.psk, s_good.psk, sizeof(c.psk));
        c.psk_len = s_good.psk_len;
    }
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
    if (c.psk_len) {
        char hex[2 * CONFIG_PSK_MAX_LEN + 1];
        for (size_t i = 0; i < c.psk_len; i++) {
            snprintf(hex + 2 * i, 3, "%02x", c.psk[i]);
        }
        cJSON_AddStringToObject(tel, "psk_identity", c.psk_identity);
        cJSON_AddStringToObject(tel, "psk", hex);
        memset(hex, 0, sizeof(hex));
    }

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
