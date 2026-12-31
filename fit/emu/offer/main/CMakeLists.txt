idf_component_register(SRCS "main.c" "aw_upd.c" "aw_ota.c" "aw_store.c" "aw_self.c" "aw_offer.c" "aw_modem.c" "ae_upd.c" "aw_upload.c" INCLUDE_DIRS "."
    REQUIRES aw_core esp-tls mbedtls esp_eth esp_netif esp_event nvs_flash lwip esp_timer app_update esp_app_format esp_http_server)
