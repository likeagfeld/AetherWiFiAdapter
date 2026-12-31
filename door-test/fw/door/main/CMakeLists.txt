set(F ../from)
if(DOOR_TEST)        # the emulator: its network card for the WiFi, keys and address of the test
    set(T ${DOOR_TEST})
endif()
idf_component_register(SRCS door.c door_net.c door_web.c door_inst.c ${F}/aw_portal.c ${F}/aw_update.c ${F}/aw_pieces.c ${F}/aw_sha256.c ${F}/aw_self.c ${F}/ae_upd.c
    INCLUDE_DIRS . ${T} ${F} EMBED_TXTFILES page.html
    REQUIRES aedoor esp_wifi esp_netif esp_event esp_http_server esp-tls mbedtls nvs_flash lwip esp_timer esp_app_format esp_partition spi_flash esp_driver_gpio esp_eth)
target_compile_definitions(${COMPONENT_LIB} PRIVATE AW_SELF_LOADER=1)
if(DOOR_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE DOOR_ETH=1 "DOOR_URL=\"https://10.0.2.2/update-one.txt\"")
endif()
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)
