idf_component_register(SRCS "ble.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES bt config databus oplog power status esp_system)
