#ifndef WDT_C3_H
#define WDT_C3_H

#include <stdint.h>
#include <stdbool.h>

/* Disable both RTC WDT and TIMG0 MWDT0 for quiet bare-metal bring-up */
void wdt_c3_disable_all(void);

/* RTC Watchdog Timer control */
void rtc_wdt_c3_disable(void);
void rtc_wdt_c3_feed(void);
void rtc_wdt_c3_enable_reset(uint32_t stage0_ticks);

/* Timer Group 0 Main WDT (MWDT0) control */
void mwdt0_c3_disable(void);
void mwdt0_c3_feed(void);
void mwdt0_c3_enable_reset(uint32_t stage0_ticks);

#endif
