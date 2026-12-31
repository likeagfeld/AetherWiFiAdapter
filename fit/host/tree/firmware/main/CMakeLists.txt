set(srcs "main.c" "aw_port.c")
set(embed "")
if(CONFIG_AW_NET)
    list(APPEND srcs "net/aw_store.c" "net/aw_wifi.c" "net/aw_httpd.c" "net/aw_ota.c" "net/aw_upload.c" "net/aw_log.c" "net/aw_pipe.c")
    set(embed "web/index.html")
endif()
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "."
    PRIV_REQUIRES aw_core esp_driver_gpio esp_timer esp_app_format app_update nvs_flash esp_wifi esp_netif
                  esp_event esp_http_server lwip
    EMBED_TXTFILES ${embed})
