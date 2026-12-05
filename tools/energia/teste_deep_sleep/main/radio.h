#pragma once

#include <stdbool.h>
#include <stdint.h>

/* True once the Wi-Fi credentials were read from the card (kept in RTC memory across deep-sleep). */
bool radio_have_credentials(void);

/* Mounts the microSD, reads wifi.ssid and wifi.password from config.json, unmounts and frees the
 * SPI bus. Call before anything else uses SPI2. */
bool radio_load_credentials(void);

/* One radio window: Wi-Fi up, one MQTT QoS 1 message to econode/1031/janela, Wi-Fi down. Logs the
 * time to IP, to the MQTT connection and to the PUBACK. */
void radio_window(uint32_t cycle, const char *broker_uri, bool fast_reconnect);
