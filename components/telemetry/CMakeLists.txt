idf_component_register(SRCS "telemetry.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES config databus oplog status storage
                                     esp_wifi esp_netif esp_event esp_timer mbedtls)
# The MQTT client comes from the component manager, see idf_component.yml in this directory.
