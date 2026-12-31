set(srcs "main.c" "aw_port.c")
set(embed "")
if(CONFIG_AW_NET)
    list(APPEND srcs "net/aw_store.c" "net/aw_wifi.c" "net/aw_httpd.c" "net/aw_ota.c" "net/aw_upload.c" "net/aw_log.c")
    set(embed "web/index.html")
    if(CONFIG_AW_MODEM)
        list(APPEND srcs "net/aw_mchip.c" "net/aw_way.c")
    endif()
    if(CONFIG_AW_SELF)
        list(APPEND srcs "net/aw_upd.c")
    endif()
    if(CONFIG_AW_MEAS)
        list(APPEND srcs "net/aw_meas.c")
    endif()
endif()
set(more aw_helper esp_http_client esp-tls mbedtls heap esp_system xtensa spi_flash)
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "."
    PRIV_REQUIRES aw_core esp_driver_gpio esp_timer esp_app_format app_update nvs_flash esp_wifi esp_netif
                  esp_event esp_http_server lwip ${more}
    EMBED_TXTFILES ${embed})
if(CONFIG_AW_MEAS_PAGES)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
endif()
