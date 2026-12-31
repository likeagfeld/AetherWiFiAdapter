/* SPDX-License-Identifier: GPL-3.0-only
 * Every restart our programs make, a crash included. ESP-IDF's own leaves the second CPU halted (its halt bits outlive a
 * restart of the CPUs alone) and trusts the next program to let it go: BlueRetro does not and would wait for that CPU
 * until the power goes. So: both CPUs let go, then the whole chip restarts. */
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/soc.h"
#include "dg_ops.h"

void IRAM_ATTR dg_let_go(void)
{
    REG_CLR_BIT(RTC_CNTL_OPTIONS0_REG, RTC_CNTL_SW_STALL_APPCPU_C0_M | RTC_CNTL_SW_STALL_PROCPU_C0_M);
    REG_CLR_BIT(RTC_CNTL_SW_CPU_STALL_REG, RTC_CNTL_SW_STALL_APPCPU_C1_M | RTC_CNTL_SW_STALL_PROCPU_C1_M);
}
#ifdef AEDOOR_FULL              /* beside the Door only: with two slots the next program is ours and lets the CPU go itself */
extern int dg_here;
void __real_esp_restart_noos(void) __attribute__((noreturn));
#endif
void IRAM_ATTR __attribute__((noreturn)) __wrap_esp_restart_noos(void)
{
#ifdef AEDOOR_FULL
    if (dg_here == 0 || dg_here == -1) __real_esp_restart_noos();
#endif
    __asm__ volatile("rsil a2, 15" ::: "a2");
    dg_let_go();
    esp_rom_software_reset_system();
    for (;;) ;
}
