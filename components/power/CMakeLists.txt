idf_component_register(SRCS "power.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES board oplog status esp_pm esp_timer)
