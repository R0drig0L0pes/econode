idf_component_register(SRCS "sensor.c" "dht20.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES board config databus status esp_timer esp_driver_i2c nvs_flash)
