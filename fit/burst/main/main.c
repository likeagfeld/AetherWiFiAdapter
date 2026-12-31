/* A burst of mDNS packets while a game's block is held: the firmware's own GOT_IP block and the image's mDNS library, Ethernet in the
 * radio's place. Every frame gets a piece of 1,696 B as the radio's driver takes one, freed when the stack lets go of it. ADDED LOAD:
 * a task above mDNS's own (priority 2, core 0) is busy for BUSY_MS from the burst's first packet, so that the queue fills. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_eth.h"
#include "esp_timer.h"
#include "mdns.h"
#define PIECE 1696
#define BLOCK 40960
#define BUSY_MS 300
#define CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
static bool mdns_started; static volatile int got_n, armed;
static volatile unsigned frames, refused, other, other_size; static volatile size_t least;
static TaskHandle_t busy_h;
static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
#include "block.h"
    printf("GOT IP %d\n", ++got_n);
}
void esp_heap_trace_alloc_hook(void *p, size_t n, uint32_t caps)
{
    (void)p; (void)n; (void)caps;
    if (armed) { size_t f = heap_caps_get_free_size(CAPS); if (f < least) least = f; }
}
void esp_heap_trace_free_hook(void *p) { (void)p; }
static void failed(size_t n, uint32_t caps, const char *who) { (void)caps; (void)who; if (armed && n != PIECE) { other++; other_size = n; } }
static void busy(void *x)
{
    (void)x;
    for (;;) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); int64_t e = esp_timer_get_time() + BUSY_MS * 1000; while (esp_timer_get_time() < e) { } }
}
static esp_err_t in(esp_eth_handle_t h, uint8_t *b, uint32_t n, void *ctx)
{
    (void)h;
    int md = n > 42 && b[12] == 8 && b[13] == 0 && b[23] == 17 && b[36] == 0x14 && b[37] == 0xE9;
    uint8_t *p = heap_caps_malloc(PIECE, CAPS);
    if (armed && md) { if (!frames++) xTaskNotifyGive(busy_h); if (!p) refused++; }
    if (p) memcpy(p, b, n);
    free(b);
    return p ? esp_netif_receive((esp_netif_t *)ctx, p, n, NULL) : ESP_ERR_NO_MEM;
}
void app_main(void)
{
    static const int level[] = { 38700, 30000, 22700 };     /* the last: what a real match left free as its play began */
    esp_netif_init(); esp_event_loop_create_default();
    esp_netif_config_t nc = ESP_NETIF_DEFAULT_ETH(); esp_netif_t *n = esp_netif_new(&nc);
    eth_mac_config_t mc = ETH_MAC_DEFAULT_CONFIG(); eth_phy_config_t pc = ETH_PHY_DEFAULT_CONFIG(); pc.autonego_timeout_ms = 100;
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mc); esp_eth_phy_t *phy = esp_eth_phy_new_dp83848(&pc);
    esp_eth_config_t ec = ETH_DEFAULT_CONFIG(mac, phy); esp_eth_handle_t h = NULL; bool all = true;
    ESP_ERROR_CHECK(esp_eth_driver_install(&ec, &h)); ESP_ERROR_CHECK(esp_eth_ioctl(h, ETH_CMD_S_PROMISCUOUS, &all));
    ESP_ERROR_CHECK(esp_netif_attach(n, esp_eth_new_netif_glue(h)));
    ESP_ERROR_CHECK(esp_eth_update_input_path(h, in, n));
    heap_caps_register_failed_alloc_callback(failed);
    xTaskCreatePinnedToCore(busy, "busy", 2048, NULL, 2, &busy_h, 0);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL); ESP_ERROR_CHECK(esp_eth_start(h));
    while (!got_n) vTaskDelay(10);
    vTaskDelay(pdMS_TO_TICKS(12000));
    void *block = heap_caps_malloc(BLOCK, CAPS);
    printf("QUEUE %d BLOCK %s\n", CONFIG_MDNS_ACTION_QUEUE_LEN, block ? "held" : "REFUSED");
    for (int k = 0; k < 3; k++) {
        while (heap_caps_get_free_size(CAPS) > (size_t)level[k] + 1000) if (!heap_caps_malloc(1000, CAPS)) break;
        frames = refused = other = other_size = 0; least = heap_caps_get_free_size(CAPS); armed = 1;
        printf("ARMED %d free %u largest %u\n", k, (unsigned)least, (unsigned)heap_caps_get_largest_free_block(CAPS));
        for (int i = 0; i < 6000 && !frames; i++) vTaskDelay(pdMS_TO_TICKS(10));
        vTaskDelay(pdMS_TO_TICKS(15000)); armed = 0;
        printf("BURST %d frames %u refused %u least %u free after %u other refusals %u (last %u B)\n", k, frames, refused, (unsigned)least,
               (unsigned)heap_caps_get_free_size(CAPS), other, other_size);
    }
    printf("DONE\n");
    for (;;) vTaskDelay(1000);
}
