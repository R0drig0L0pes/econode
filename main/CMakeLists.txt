idf_component_register(SRCS "app_main.c"
                       INCLUDE_DIRS "."
                       REQUIRES backlight ble board config databus datalog display oplog power
                                sensor status storage telemetry nvs_flash esp_event)
