/* WiFi, settings and portal glue (variant "net"). Everything here runs on core 0. */
#ifndef AW_NET_H
#define AW_NET_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "aw_portal.h"

/* settings (NVS namespace "aw") */
void aw_store_init(void);
const aw_store_t *aw_store(void);
void aw_store_get_str(const char *key, char *out, size_t cap); /* "" when absent */
bool aw_store_get_admin(uint8_t blob[AW_ADMIN_BLOB]);
uint8_t aw_store_get_u8(const char *key);
void aw_store_set_u8(const char *key, uint8_t v);
void aw_store_forget_wifi(void);
void aw_store_forget_admin(void);

/* WiFi */
void aw_wifi_start(void);
const char *aw_wifi_mode(void);        /* "setup", "home", "setup-fallback", "joining" */
bool aw_wifi_ready(void);              /* access point up or home address obtained */
void aw_wifi_ip(char *out, size_t cap);
int aw_wifi_rssi(void);                /* 0 = not connected */
int aw_wifi_ap(char bssid[18], int *channel);   /* the access point it is on: its signal in dBm; 0 = not connected */
const char *aw_wifi_ap_name(void);
bool aw_wifi_peer_is_local(uint32_t peer_addr_be);

/* portal */
void aw_httpd_start(void);
bool aw_httpd_running(void);
void aw_restart_soon(void);

/* firmware slots */
void aw_ota_boot_check(void);          /* call first thing at boot */
int aw_ota_confirm(void);              /* call once the firmware proved healthy; 0: noted */
int aw_ota_on_trial(void);             /* 1: it was not yet */
const char *aw_ota_running_label(void);
uint32_t aw_ota_slot_size(void);
/* Receives an upload of `size` bytes through `read` and checks it; returns an aw_upd_err_t. */
int aw_ota_receive(uint32_t size, int (*read)(void *ctx, uint8_t *buf, size_t cap), void *ctx, char *version, size_t vcap);

/* log kept in RAM, readable over WiFi */
void aw_log_start(void);
size_t aw_log_copy(char *out, size_t cap, size_t skip); /* bytes copied, oldest first */

/* link numbers for the status page, refreshed once a second by main.c */
typedef struct { uint32_t up_per_s, down_per_s; } aw_rates_t;
extern aw_rates_t aw_rates;

#endif
