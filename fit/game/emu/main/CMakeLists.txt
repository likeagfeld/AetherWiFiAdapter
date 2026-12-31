idf_component_register(SRCS "main.c" "aw_way.c" "aw_fig.c" "aw_ota.c" "aw_store.c" "aefw_sock.c" INCLUDE_DIRS "."
    REQUIRES aw_core esp_wifi esp_eth esp_netif esp_event nvs_flash lwip esp_timer app_update esp_app_format esp_http_server)
