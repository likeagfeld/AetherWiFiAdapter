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
bool __wrap_esp_partition_main_flash_region_safe(size_t at, size_t n) { return dg_gate(WHO, at, n); }
/* the switch that would turn the question off does nothing */
esp_err_t __wrap_esp_flash_set_dangerous_write_protection(esp_flash_t *chip, const bool on) { (void)chip; (void)on; return ESP_OK; }
