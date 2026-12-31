/* The firmware's own GOT_IP block (block.h, cut from its aw_wifi.c) with the image's mDNS library, Ethernet in the radio's place. */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_eth.h"
#include "mdns.h"
static bool mdns_started; static volatile int got_n;
static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
#include "block.h"
    printf("GOT IP %d\n", ++got_n);
}
void app_main(void)
{
    esp_netif_init(); esp_event_loop_create_default();
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH(); esp_netif_t *n = esp_netif_new(&nc);
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG(); eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG(); pc.autonego_timeout_ms = 100;
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mc); esp_eth_phy_t *phy = esp_eth_phy_new_dp83848(&pc);
    esp_eth_config_t ec = ETH_DEFAULT_CONFIG(mac, phy); esp_eth_handle_t h = NULL; bool all = true;
    ESP_ERROR_CHECK(esp_eth_driver_install(&ec, &h)); ESP_ERROR_CHECK(esp_eth_ioctl(h, ETH_CMD_S_PROMISCUOUS, &all));
    ESP_ERROR_CHECK(esp_netif_attach(n, esp_eth_new_netif_glue(h)));
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL); ESP_ERROR_CHECK(esp_eth_start(h));
    for (;;) {                      /* 25 s after an address the lease is given up and a new one asked for */
        int k = got_n; vTaskDelay(pdMS_TO_TICKS(k ? 25000 : 500));
        if (k == 1) { esp_eth_stop(h); vTaskDelay(pdMS_TO_TICKS(1500)); esp_eth_start(h); vTaskDelay(pdMS_TO_TICKS(1000000)); }
    }
}
