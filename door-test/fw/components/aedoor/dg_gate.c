/* SPDX-License-Identifier: GPL-3.0-only
 * Every write and erase of ESP-IDF's flash driver asks here first. */
#include <stdbool.h>
#include "esp_flash.h"
#include "esp_flash_internal.h"
#include "dg_core.h"
#ifdef AEDOOR_DOOR
#define WHO DG_WHO_DOOR
#else
#define WHO DG_WHO_ONE
#endif
#ifdef AEDOOR_FULL              /* one file for both layouts: without a Door ESP-IDF's own answer counts */
extern int dg_here;
int aedoor_here(void);
bool __real_esp_partition_main_flash_region_safe(size_t at, size_t n);
esp_err_t __real_esp_flash_set_dangerous_write_protection(esp_flash_t *chip, const bool on);
#define HAND_ON(call) if (!aedoor_here()) { if (!dg_here) return call; return no_; }
#else
#define HAND_ON(call) (void)0
#endif
bool __wrap_esp_partition_main_flash_region_safe(size_t at, size_t n) { const bool no_ = false; (void)no_; HAND_ON(__real_esp_partition_main_flash_region_safe(at, n)); return dg_gate(WHO, at, n); }
/* the switch that would turn the question off does nothing */
esp_err_t __wrap_esp_flash_set_dangerous_write_protection(esp_flash_t *chip, const bool on) { const esp_err_t no_ = ESP_OK; (void)no_; HAND_ON(__real_esp_flash_set_dangerous_write_protection(chip, on)); (void)chip; (void)on; return ESP_OK; }
