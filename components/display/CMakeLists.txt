idf_component_register(SRCS "display.c" "st7735.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES board config databus status esp_driver_spi esp_driver_gpio)
