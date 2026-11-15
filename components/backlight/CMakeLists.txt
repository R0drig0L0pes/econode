idf_component_register(SRCS "backlight.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES status esp_driver_ledc esp_adc)
