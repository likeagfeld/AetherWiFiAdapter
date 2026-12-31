idf_component_register(SRCS main.c firmware.c PRIV_REQUIRES aedoor app_update esp_app_format esp_eth esp_event esp_http_server esp_netif esp_partition esp_system esp_timer nvs_flash spi_flash)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=dg_layout")
