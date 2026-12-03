#include "ble.h"

#include <ctype.h>
#include <inttypes.h>
#include <string.h>
#include "config.h"
#include "databus.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "oplog.h"
#include "power.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "status.h"

/* Provided by NimBLE's store module (bonds in NVS). */
void ble_store_config_init(void);

static const char *TAG = "ble";

#define TASK_STACK 4096
#define TASK_PRIO 3
#define HOST_TASK_STACK 4096
#define HOST_TASK_PRIO 4
#define ADV_ITVL_NORMAL_MS 1000 /* slow advertising saves energy (RF11) */
#define ADV_ITVL_PROV_MS 100    /* fast discovery while waiting for provisioning */
#define ADV_NAME_MAX 22         /* what fits in the advertising packet next to flags and UUID */
#define CONN_ITVL_MIN_MS 100    /* requested connection parameters (RF11) */
#define CONN_ITVL_MAX_MS 200
#define CONN_LATENCY 4          /* may skip 4 events when idle: ~1 s between radio wake-ups */
#define CONN_TIMEOUT_MS 6000    /* > (1 + latency) * interval * 2 = 2 s */

/* Notification bits for the BLE task */
#define SAVE_RETRY_MS 2000
#define SAVE_RETRIES 5
#define EVT_SAVE (1u << 0)
#define EVT_RESTART (1u << 1)
#define EVT_STATUS (1u << 2)
#define EVT_ADV (1u << 3)

enum { CHR_TEMP = 1, CHR_HUM, CFG_PERIOD, CFG_SSID, CFG_PASS, CFG_URI, CFG_CMD, CFG_STATUS, CHR_BATTERY, CFG_PSK };
#define CFG_CHRS 7

static QueueHandle_t s_queue;
static TaskHandle_t s_task;
static SemaphoreHandle_t s_lock; /* guards the cached values and pending credentials */

static int16_t s_temp_raw = INT16_MIN;  /* 0x8000: unknown */
static uint16_t s_hum_raw = UINT16_MAX; /* 0xFFFF: unknown */
static char s_pending_ssid[CONFIG_SSID_MAX_LEN + 1];
static char s_pending_pass[CONFIG_PASSWORD_MAX_LEN + 1];
static bool s_have_ssid;
static bool s_last_provisioning;

static uint8_t s_own_addr_type;
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_temp_handle, s_hum_handle, s_status_handle, s_batt_handle;
static uint8_t s_last_battery = 100; /* last level notified (RF19) */

/* ---- GATT table -------------------------------------------------------------------- */

static int ess_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);
static int cfg_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);
static int bas_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);

static const ble_uuid16_t ESS_UUID = BLE_UUID16_INIT(0x181A);
static const ble_uuid16_t TEMP_UUID = BLE_UUID16_INIT(0x2A6E);
static const ble_uuid16_t HUM_UUID = BLE_UUID16_INIT(0x2A6F);
static const ble_uuid16_t BAS_UUID = BLE_UUID16_INIT(0x180F); /* Battery Service (RF19) */
static const ble_uuid16_t BATT_LEVEL_UUID = BLE_UUID16_INIT(0x2A19);

/* Filled at start-up from the UUID in config.json. */
static ble_uuid128_t s_cfg_svc_uuid;
static ble_uuid128_t s_cfg_chr_uuid[CFG_CHRS];

#define ENC_W (BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN)

static struct ble_gatt_chr_def s_ess_chrs[] = {
    {.uuid = &TEMP_UUID.u, .access_cb = ess_access, .arg = (void *)CHR_TEMP,
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_temp_handle},
    {.uuid = &HUM_UUID.u, .access_cb = ess_access, .arg = (void *)CHR_HUM,
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_hum_handle},
    {0},
};

static struct ble_gatt_chr_def s_cfg_chrs[] = {
    {.uuid = &s_cfg_chr_uuid[0].u, .access_cb = cfg_access, .arg = (void *)CFG_PERIOD,
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | ENC_W},
    {.uuid = &s_cfg_chr_uuid[1].u, .access_cb = cfg_access, .arg = (void *)CFG_SSID, .flags = ENC_W},
    {.uuid = &s_cfg_chr_uuid[2].u, .access_cb = cfg_access, .arg = (void *)CFG_PASS, .flags = ENC_W},
    {.uuid = &s_cfg_chr_uuid[3].u, .access_cb = cfg_access, .arg = (void *)CFG_URI,
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | ENC_W},
    {.uuid = &s_cfg_chr_uuid[4].u, .access_cb = cfg_access, .arg = (void *)CFG_CMD, .flags = ENC_W},
    {.uuid = &s_cfg_chr_uuid[5].u, .access_cb = cfg_access, .arg = (void *)CFG_STATUS,
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_status_handle},
    /* DTLS PSK for coaps:// (RF15): write-only, like the Wi-Fi credentials (RNF6'). */
    {.uuid = &s_cfg_chr_uuid[6].u, .access_cb = cfg_access, .arg = (void *)CFG_PSK, .flags = ENC_W},
    {0},
};

/* Battery Level: read and notify as the standard defines. A write (paired, authenticated) selects the
 * simulation: 0-100 fixed level, 0xFE discharge, 0xFF real supply (power.h). */
static struct ble_gatt_chr_def s_bas_chrs[] = {
    {.uuid = &BATT_LEVEL_UUID.u, .access_cb = bas_access, .arg = (void *)CHR_BATTERY,
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | ENC_W, .val_handle = &s_batt_handle},
    {0},
};

static const struct ble_gatt_svc_def s_services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &ESS_UUID.u, .characteristics = s_ess_chrs},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &s_cfg_svc_uuid.u, .characteristics = s_cfg_chrs},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &BAS_UUID.u, .characteristics = s_bas_chrs},
    {0},
};

/* "E0C0DE00-0000-4000-8000-000000000407" -> NimBLE little-endian value. */
static bool parse_uuid128(const char *s, ble_uuid128_t *out)
{
    uint8_t be[16];
    int n = 0;
    for (const char *p = s; *p && n < 32; p++) {
        if (*p == '-') {
            continue;
        }
        if (!isxdigit((unsigned char)*p)) {
            return false;
        }
        int v = isdigit((unsigned char)*p) ? *p - '0' : (toupper((unsigned char)*p) - 'A' + 10);
        if (n % 2 == 0) {
            be[n / 2] = (uint8_t)(v << 4);
        } else {
            be[n / 2] |= (uint8_t)v;
        }
        n++;
    }
    if (n != 32) {
        return false;
    }
    out->u.type = BLE_UUID_TYPE_128;
    for (int i = 0; i < 16; i++) {
        out->value[i] = be[15 - i];
    }
    return true;
}

static esp_err_t build_uuids(void)
{
    char str[CONFIG_UUID_STR_LEN + 1];
    config_get_gatt_uuid(str, sizeof(str));
    if (!parse_uuid128(str, &s_cfg_svc_uuid)) {
        ESP_LOGE(TAG, "invalid gatt_service_uuid in config: %s", str);
        return ESP_ERR_INVALID_ARG;
    }
    /* Characteristics replace the first group E0C0DE00 by E0C0DE01, 02, ...: in the
     * little-endian layout that byte is value[12]. */
    for (int i = 0; i < CFG_CHRS; i++) {
        s_cfg_chr_uuid[i] = s_cfg_svc_uuid;
        s_cfg_chr_uuid[i].value[12] = (uint8_t)(i + 1);
    }
    return ESP_OK;
}

/* ---- access callbacks: run in the NimBLE host task, must never block ----------------- */

static int append(struct ble_gatt_access_ctxt *ctxt, const void *data, size_t len)
{
    return os_mbuf_append(ctxt->om, data, len) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int ess_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int16_t t = s_temp_raw;
    uint16_t h = s_hum_raw;
    xSemaphoreGive(s_lock);
    /* The C6 is little-endian, like the GATT encoding. */
    return (int)(intptr_t)arg == CHR_TEMP ? append(ctxt, &t, sizeof(t)) : append(ctxt, &h, sizeof(h));
}

static int bas_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        status_t st;
        status_get(&st);
        return append(ctxt, &st.battery, 1);
    }
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t v;
        if (OS_MBUF_PKTLEN(ctxt->om) != 1 || os_mbuf_copydata(ctxt->om, 0, 1, &v) != 0) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        return power_battery_simulate(v) == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

/* Copy a write into buf and check the format-version byte. */
static int take_write(struct ble_gatt_access_ctxt *ctxt, uint8_t *buf, size_t min, size_t max, uint16_t *len)
{
    uint16_t n = OS_MBUF_PKTLEN(ctxt->om);
    if (n < min || n > max) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, (uint16_t)max, len) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    return buf[0] == BLE_CFG_FORMAT_VERSION ? 0 : BLE_ATT_ERR_VALUE_NOT_ALLOWED;
}

static int read_cfg(int id, struct ble_gatt_access_ctxt *ctxt)
{
    uint8_t buf[CONFIG_URI_MAX_LEN + 2] = {BLE_CFG_FORMAT_VERSION};
    switch (id) {
    case CFG_PERIOD: {
        uint32_t p = config_get_sample_period_s();
        buf[1] = (uint8_t)(p & 0xFF);
        buf[2] = (uint8_t)(p >> 8);
        return append(ctxt, buf, 3);
    }
    case CFG_URI:
        config_get_telemetry_uri_public((char *)buf + 1, sizeof(buf) - 1); /* RNF6': no credentials */
        return append(ctxt, buf, 1 + strlen((char *)buf + 1));
    case CFG_STATUS: {
        status_t st;
        status_get(&st);
        uint16_t backlog = st.backlog > UINT16_MAX ? UINT16_MAX : (uint16_t)st.backlog;
        const uint8_t v[] = {BLE_CFG_FORMAT_VERSION, (uint8_t)st.net, st.provisioning, st.sd_ok,
                             st.sensor_ok, st.time_synced, (uint8_t)(backlog & 0xFF), (uint8_t)(backlog >> 8)};
        return append(ctxt, v, sizeof(v));
    }
    default:
        return BLE_ATT_ERR_READ_NOT_PERMITTED; /* SSID, password, PSK and command are write-only */
    }
}

static int write_cfg(int id, struct ble_gatt_access_ctxt *ctxt)
{
    uint8_t buf[CONFIG_URI_MAX_LEN + 2];
    uint16_t len = 0;
    int rc;
    switch (id) {
    case CFG_PERIOD:
        if ((rc = take_write(ctxt, buf, 3, 3, &len)) != 0) {
            return rc;
        }
        if (config_set_sample_period_s(buf[1] | (buf[2] << 8)) != ESP_OK) {
            return BLE_ATT_ERR_VALUE_NOT_ALLOWED; /* outside [1, 3600] */
        }
        xTaskNotify(s_task, EVT_SAVE, eSetBits);
        return 0;
    case CFG_SSID:
    case CFG_PASS: {
        bool ssid = id == CFG_SSID;
        size_t max = ssid ? CONFIG_SSID_MAX_LEN : CONFIG_PASSWORD_MAX_LEN;
        if ((rc = take_write(ctxt, buf, ssid ? 2 : 1, max + 1, &len)) != 0) {
            return rc;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        char *dst = ssid ? s_pending_ssid : s_pending_pass;
        memcpy(dst, buf + 1, len - 1);
        dst[len - 1] = '\0';
        if (ssid) {
            s_have_ssid = true;
        }
        xSemaphoreGive(s_lock);
        memset(buf, 0, sizeof(buf));
        ESP_LOGI(TAG, "%s received (%u bytes)", ssid ? "SSID" : "password", len - 1); /* never the value */
        return 0;
    }
    case CFG_URI:
        if ((rc = take_write(ctxt, buf, 1, CONFIG_URI_MAX_LEN + 1, &len)) != 0) {
            return rc;
        }
        buf[len] = '\0';
        if (config_set_telemetry_uri((char *)buf + 1) != ESP_OK) {
            return BLE_ATT_ERR_VALUE_NOT_ALLOWED; /* unsupported scheme */
        }
        xTaskNotify(s_task, EVT_SAVE, eSetBits);
        return 0;
    case CFG_PSK: {
        /* [01][identity length n][identity, n bytes][key, 1-64 bytes] */
        if ((rc = take_write(ctxt, buf, 4, 2 + CONFIG_PSK_ID_MAX_LEN + CONFIG_PSK_MAX_LEN, &len)) != 0) {
            return rc;
        }
        size_t id_len = buf[1];
        if (id_len == 0 || id_len > CONFIG_PSK_ID_MAX_LEN || len < 2 + id_len + 1 ||
            len - 2 - id_len > CONFIG_PSK_MAX_LEN) {
            memset(buf, 0, sizeof(buf));
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        char identity[CONFIG_PSK_ID_MAX_LEN + 1];
        memcpy(identity, buf + 2, id_len);
        identity[id_len] = '\0';
        esp_err_t err = config_set_psk(identity, buf + 2 + id_len, len - 2 - id_len);
        memset(buf, 0, sizeof(buf));
        if (err != ESP_OK) {
            return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        }
        ESP_LOGI(TAG, "PSK received (%u bytes)", (unsigned)(len - 2 - id_len)); /* never the value */
        xTaskNotify(s_task, EVT_SAVE, eSetBits);
        return 0;
    }
    case CFG_CMD:
        if ((rc = take_write(ctxt, buf, 2, 2, &len)) != 0) {
            return rc;
        }
        if (buf[1] == 1) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            esp_err_t err = s_have_ssid ? config_set_wifi_credentials(s_pending_ssid, s_pending_pass)
                                        : ESP_ERR_INVALID_STATE;
            memset(s_pending_ssid, 0, sizeof(s_pending_ssid));
            memset(s_pending_pass, 0, sizeof(s_pending_pass));
            s_have_ssid = false;
            xSemaphoreGive(s_lock);
            if (err != ESP_OK) {
                return BLE_ATT_ERR_VALUE_NOT_ALLOWED; /* no SSID written first */
            }
            oplog_write('I', "ble", "wifi credentials provisioned over BLE");
            xTaskNotify(s_task, EVT_SAVE, eSetBits);
            return 0;
        }
        if (buf[1] == 2) {
            xTaskNotify(s_task, EVT_RESTART, eSetBits);
            return 0;
        }
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    default:
        return BLE_ATT_ERR_WRITE_NOT_PERMITTED;
    }
}

static int cfg_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    int id = (int)(intptr_t)arg;
    switch (ctxt->op) {
    case BLE_GATT_ACCESS_OP_READ_CHR:
        return read_cfg(id, ctxt);
    case BLE_GATT_ACCESS_OP_WRITE_CHR:
        return write_cfg(id, ctxt);
    default:
        return BLE_ATT_ERR_UNLIKELY;
    }
}

/* ---- GAP ----------------------------------------------------------------------------- */

static int gap_event(struct ble_gap_event *event, void *arg);

static void start_advertising(void)
{
    char name[CONFIG_NAME_MAX_LEN + 1];
    config_get_ble_name(name, sizeof(name));
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (uint8_t *)name;
    /* 31 bytes = flags (3) + 16-bit UUID list (4) + name header (2) + name: at most 22
     * characters. A longer name is sent shortened (AD type "Shortened Local Name"). */
    size_t name_len = strlen(name);
    fields.name_len = (uint8_t)(name_len > ADV_NAME_MAX ? ADV_NAME_MAX : name_len);
    fields.name_is_complete = name_len <= ADV_NAME_MAX;
    fields.uuids16 = (ble_uuid16_t[]){BLE_UUID16_INIT(0x181A)};
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "advertising data too long? rc=%d", rc);
        return;
    }

    status_t st;
    status_get(&st);
    s_last_provisioning = st.provisioning;
    uint32_t itvl = st.provisioning ? ADV_ITVL_PROV_MS : ADV_ITVL_NORMAL_MS;
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = BLE_GAP_ADV_ITVL_MS(itvl),
        .itvl_max = BLE_GAP_ADV_ITVL_MS(itvl + 10),
    };
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "advertising start failed rc=%d", rc);
        return;
    }
    status_set_ble(BLE_ADVERTISING);
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    struct ble_gap_conn_desc desc;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn = event->connect.conn_handle;
            /* With a stored bond the link can already be encrypted here: NimBLE may deliver
             * ENC_CHANGE before CONNECT, so do not overwrite BLE_SECURED. */
            bool secured = ble_gap_conn_find(s_conn, &desc) == 0 && desc.sec_state.encrypted &&
                           desc.sec_state.authenticated;
            status_set_ble(secured ? BLE_SECURED : BLE_CONNECTED);
            oplog_write('I', "ble", "central connected");
            /* Phones open links at 7.5-50 ms; ask for a slower interval and let the node skip
             * events with nothing to send. Notifications every >= 1 s do not need more.
             * The central may refuse; the link keeps working either way (lab 6, Q6). */
            const struct ble_gap_upd_params p = {
                .itvl_min = BLE_GAP_CONN_ITVL_MS(CONN_ITVL_MIN_MS),
                .itvl_max = BLE_GAP_CONN_ITVL_MS(CONN_ITVL_MAX_MS),
                .latency = CONN_LATENCY,
                .supervision_timeout = BLE_GAP_SUPERVISION_TIMEOUT_MS(CONN_TIMEOUT_MS),
            };
            ble_gap_update_params(s_conn, &p);
        } else {
            start_advertising();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        status_set_passkey(0);
        oplog_write('I', "ble", "central disconnected (reason %d)", event->disconnect.reason);
        start_advertising();
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
        status_set_passkey(0);
        if (event->enc_change.status == 0 && ble_gap_conn_find(event->enc_change.conn_handle, &desc) == 0) {
            status_set_ble(desc.sec_state.authenticated ? BLE_SECURED : BLE_CONNECTED);
            ESP_LOGI(TAG, "link encrypted (authenticated=%d bonded=%d key_size=%d)", desc.sec_state.authenticated,
                     desc.sec_state.bonded, desc.sec_state.key_size);
            oplog_write('I', "ble", "link encrypted (authenticated=%d bonded=%d)",
                        desc.sec_state.authenticated, desc.sec_state.bonded);
        } else {
            ESP_LOGW(TAG, "encryption change failed (status %d)", event->enc_change.status);
            oplog_write('W', "ble", "pairing failed (status %d)", event->enc_change.status);
        }
        return 0;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = 100000 + esp_random() % 900000};
            status_set_passkey(io.passkey); /* shown on the TFT; not a network credential */
            ble_sm_inject_io(event->passkey.conn_handle, &io);
        }
        return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* The phone forgot the bond: drop ours and pair again. */
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    default:
        return 0;
    }
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    start_advertising();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "host reset, reason %d", reason);
}

static void host_task(void *arg)
{
    nimble_port_run(); /* returns only after nimble_port_stop() */
    vTaskDelete(NULL);
}

/* ---- application task ---------------------------------------------------------------- */

static void on_status_change(void *ctx)
{
    if (s_task) {
        xTaskNotify(s_task, EVT_STATUS, eSetBits);
    }
}

static void ble_task(void *arg)
{
    int save_retries = 0; /* > 0 while a failed config.json save is waiting to be retried */
    for (;;) {
        /* Only wakes up for a new sample or a request: no periodic polling, except to retry a
         * failed save (starting the Wi-Fi radio can make a card write fail once). */
        uint32_t bits = 0;
        if (!xTaskNotifyWait(0, UINT32_MAX, &bits,
                             save_retries > 0 ? pdMS_TO_TICKS(SAVE_RETRY_MS) : portMAX_DELAY)) {
            bits = EVT_SAVE;
        }

        sample_t s;
        if (xQueueReceive(s_queue, &s, 0) == pdTRUE) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            if (s.status == SAMPLE_OK) {
                s_temp_raw = (int16_t)(s.temperature_c * 100.0f + (s.temperature_c >= 0 ? 0.5f : -0.5f));
                s_hum_raw = (uint16_t)(s.humidity_pct * 100.0f + 0.5f);
            }
            xSemaphoreGive(s_lock);
            if (s_conn != BLE_HS_CONN_HANDLE_NONE) {
                /* Lock released first: the stack calls ess_access() to build the notification. */
                ble_gatts_chr_updated(s_temp_handle);
                ble_gatts_chr_updated(s_hum_handle);
            }
        }

        if (bits & EVT_SAVE) {
            /* Card I/O stays out of the host task. */
            if (config_persist() == ESP_OK) {
                save_retries = 0;
            } else if (save_retries < SAVE_RETRIES) {
                save_retries++;
            } else {
                save_retries = 0;
                oplog_write('E', "ble", "config.json could not be saved");
            }
        }
        if (bits & EVT_STATUS) {
            status_t st;
            status_get(&st);
            if (s_conn != BLE_HS_CONN_HANDLE_NONE) {
                ble_gatts_chr_updated(s_status_handle);
                if (st.battery != s_last_battery) {
                    ble_gatts_chr_updated(s_batt_handle);
                }
            }
            s_last_battery = st.battery;
            if (st.provisioning != s_last_provisioning && s_conn == BLE_HS_CONN_HANDLE_NONE) {
                ble_gap_adv_stop();
                start_advertising(); /* switch between fast and slow advertising */
            }
        }
        if (bits & EVT_RESTART) {
            oplog_write('I', "ble", "restart requested over BLE");
            vTaskDelay(pdMS_TO_TICKS(500)); /* let the write response and the log go out */
            esp_restart();
        }
    }
}

esp_err_t ble_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_queue = xQueueCreate(1, sizeof(sample_t));
    if (s_lock == NULL || s_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = build_uuids();
    if (err != ESP_OK) {
        return err;
    }
    err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble init failed: %s", esp_err_to_name(err));
        return err;
    }
    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(s_services);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_services);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT table rejected, rc=%d", rc);
        return ESP_FAIL;
    }
    char name[CONFIG_NAME_MAX_LEN + 1];
    config_get_ble_name(name, sizeof(name));
    ble_svc_gap_device_name_set(name);

    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY; /* the TFT shows the passkey */
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist |= BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist |= BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();

    if (xTaskCreate(ble_task, "ble", TASK_STACK, NULL, TASK_PRIO, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    err = databus_subscribe_latest(s_queue, "ble", s_task);
    if (err != ESP_OK) {
        return err;
    }
    if (xTaskCreate(host_task, "nimble_host", HOST_TASK_STACK, NULL, HOST_TASK_PRIO, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return status_add_listener(on_status_change, NULL);
}
