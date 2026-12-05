idf_component_register(SRCS "main.c" "radio.c"
                       PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_driver_sdspi esp_timer esp_wifi
                                     esp_netif esp_event nvs_flash fatfs sdmmc)
