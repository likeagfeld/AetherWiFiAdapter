idf_component_register(SRCS quiet.c PRIV_REQUIRES esp_driver_gpio esp_event esp_netif esp_system esp_timer esp_wifi heap)
foreach(f gpio_get_level esp_timer_impl_init esp_wifi_init esp_wifi_set_storage esp_wifi_set_config esp_wifi_set_ps esp_wifi_connect esp_wifi_sta_get_ap_info esp_wifi_set_mode esp_wifi_start esp_netif_create_default_wifi_sta esp_netif_create_default_wifi_ap)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${f}" "-u __wrap_${f}")
endforeach()
