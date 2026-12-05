/*
 * Radio window for the deep-sleep test (RNF8, RF16): connect to Wi-Fi, publish one message over MQTT
 * (QoS 1, waits for the PUBACK), disconnect. Measures what one wake-up with radio costs.
 *
 * The Wi-Fi credentials are read once, on the first boot, from config.json on the microSD card (the
 * same file the EcoNode firmware uses) and kept in RTC memory across deep-sleep. They are never
 * logged and never stored in flash (WIFI_STORAGE_RAM).
 */
#include "radio.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "driver/gpio.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "mqtt_client.h"
#include "nvs_flash.h"

#define PIN_SPI_SCLK 21
#define PIN_SPI_MOSI 19
#define PIN_SPI_MISO 20
#define PIN_TFT_CS 22
#define PIN_SD_CS 18
#define MOUNT "/sdcard"

#define WIFI_TIMEOUT_MS 15000
#define MQTT_TIMEOUT_MS 10000

#define BIT_IP BIT0
#define BIT_MQTT_UP BIT1
#define BIT_PUBACK BIT2

static const char *TAG = "radio";

/* Kept across deep-sleep. bssid/channel let a reconnect skip the scan (FAST_RECONNECT). */
static RTC_DATA_ATTR char s_ssid[33];
static RTC_DATA_ATTR char s_pass[65];
static RTC_DATA_ATTR bool s_have_creds;
static RTC_DATA_ATTR uint8_t s_bssid[6];
static RTC_DATA_ATTR uint8_t s_channel;

static EventGroupHandle_t s_ev;
static int s_msg_id = -1;

bool radio_have_credentials(void)
{
    return s_have_creds;
}

bool radio_load_credentials(void)
{
    gpio_set_direction(PIN_TFT_CS, GPIO_MODE_OUTPUT); /* TFT deselected during the card init */
    gpio_set_level(PIN_TFT_CS, 1);
    const spi_bus_config_t bus = {
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = PIN_SPI_MISO,
        .sclk_io_num = PIN_SPI_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(TAG, "SPI init failed");
        return false;
    }
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = PIN_SD_CS;
    slot.host_id = SPI2_HOST;
    const esp_vfs_fat_sdmmc_mount_config_t mcfg = {.format_if_mount_failed = false, .max_files = 1};
    sdmmc_card_t *card = NULL;
    bool ok = false;
    if (esp_vfs_fat_sdspi_mount(MOUNT, &host, &slot, &mcfg, &card) == ESP_OK) {
        FILE *f = fopen(MOUNT "/config.json", "r");
        if (f) {
            static char buf[2048];
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            buf[n] = '\0';
            cJSON *root = cJSON_Parse(buf);
            const cJSON *wifi = cJSON_GetObjectItemCaseSensitive(root, "wifi");
            const cJSON *ssid = cJSON_GetObjectItemCaseSensitive(wifi, "ssid");
            const cJSON *pass = cJSON_GetObjectItemCaseSensitive(wifi, "password");
            if (cJSON_IsString(ssid) && cJSON_IsString(pass) && ssid->valuestring[0] != '\0') {
                strlcpy(s_ssid, ssid->valuestring, sizeof(s_ssid));
                strlcpy(s_pass, pass->valuestring, sizeof(s_pass));
                s_have_creds = ok = true;
            }
            cJSON_Delete(root);
            memset(buf, 0, sizeof(buf)); /* the password must not linger in RAM */
        }
        esp_vfs_fat_sdcard_unmount(MOUNT, card);
    }
    spi_bus_free(SPI2_HOST);
    if (ok) {
        ESP_LOGW(TAG, "credentials read from config.json (SSID %u bytes)", (unsigned)strlen(s_ssid));
    } else {
        ESP_LOGE(TAG, "no usable wifi.ssid/wifi.password in config.json");
    }
    return ok;
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_ev, BIT_IP);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect(); /* retry until the timeout */
    }
}

static void on_mqtt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    const esp_mqtt_event_handle_t e = data;
    if (id == MQTT_EVENT_CONNECTED) {
        xEventGroupSetBits(s_ev, BIT_MQTT_UP);
    } else if (id == MQTT_EVENT_PUBLISHED && e->msg_id == s_msg_id) {
        xEventGroupSetBits(s_ev, BIT_PUBACK);
    }
}

static int64_t ms_since(int64_t t0_us)
{
    return (esp_timer_get_time() - t0_us) / 1000;
}

void radio_window(uint32_t cycle, const char *broker_uri, bool fast_reconnect)
{
    const int64_t t0 = esp_timer_get_time();
    int64_t t_ip = -1, t_mqtt = -1, t_ack = -1;
    s_ev = xEventGroupCreate();

    nvs_flash_init(); /* the Wi-Fi driver needs NVS; nothing is written (WIFI_STORAGE_RAM) */
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    const wifi_init_config_t icfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&icfg);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);

    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, s_ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, s_pass, sizeof(wc.sta.password));
    const bool fast = fast_reconnect && s_channel != 0;
    if (fast) {
        memcpy(wc.sta.bssid, s_bssid, sizeof(s_bssid));
        wc.sta.bssid_set = true;
        wc.sta.channel = s_channel;
    }
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_start();
    esp_wifi_connect();

    char payload[160];
    esp_mqtt_client_handle_t mq = NULL;
    if (xEventGroupWaitBits(s_ev, BIT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(WIFI_TIMEOUT_MS)) & BIT_IP) {
        t_ip = ms_since(t0);
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            memcpy(s_bssid, ap.bssid, sizeof(s_bssid));
            s_channel = ap.primary;
        }
        const esp_mqtt_client_config_t mc = {.broker.address.uri = broker_uri};
        mq = esp_mqtt_client_init(&mc);
        esp_mqtt_client_register_event(mq, ESP_EVENT_ANY_ID, on_mqtt, NULL);
        esp_mqtt_client_start(mq);
        if (xEventGroupWaitBits(s_ev, BIT_MQTT_UP, pdFALSE, pdTRUE, pdMS_TO_TICKS(MQTT_TIMEOUT_MS)) & BIT_MQTT_UP) {
            t_mqtt = ms_since(t0);
            snprintf(payload, sizeof(payload),
                     "{\"cycle\":%lu,\"fast\":%d,\"t_ip_ms\":%lld,\"t_mqtt_ms\":%lld}",
                     (unsigned long)cycle, fast, (long long)t_ip, (long long)t_mqtt);
            s_msg_id = esp_mqtt_client_publish(mq, "econode/1031/janela", payload, 0, 1, 0);
            if (xEventGroupWaitBits(s_ev, BIT_PUBACK, pdFALSE, pdTRUE, pdMS_TO_TICKS(MQTT_TIMEOUT_MS)) & BIT_PUBACK) {
                t_ack = ms_since(t0);
            }
        }
        esp_mqtt_client_stop(mq);
        esp_mqtt_client_destroy(mq);
    }
    esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event);
    esp_wifi_disconnect();
    esp_wifi_stop();
    ESP_LOGW(TAG, "cycle %lu: fast %d, ip %lld ms, mqtt %lld ms, puback %lld ms, window %lld ms (-1 = timeout)",
             (unsigned long)cycle, fast, (long long)t_ip, (long long)t_mqtt, (long long)t_ack,
             (long long)ms_since(t0));
}
