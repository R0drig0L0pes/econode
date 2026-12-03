idf_component_register(SRCS "telemetry.c" "transport.c" "transport_mqtt.c" "transport_coap.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES config databus oplog status storage
                                     esp_wifi esp_netif esp_event esp_timer mbedtls nvs_flash
                       EMBED_TXTFILES "certs/ca_local.pem")
# The MQTT client comes from the component manager, see idf_component.yml in this directory.
