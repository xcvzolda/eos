#include "wdt_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/*
 * ESP32-C3 Base Addresses:
 *   RTC_CNTL (RTC / Low-power management) : 0x60008000
 *   TIMG0    (Timer Group 0)              : 0x6001F000
 * Confirm exact WDT register offsets and bit indices in your ESP32-C3 TRM.
 */
#define RTC_CNTL_BASE_ADDR            0x60008000u
#define TIMG0_BASE_ADDR               0x6001F000u

/* Write-protection unlock key for Espressif WDT peripherals */
#define WDT_WRITE_PROTECT_KEY         0x50D83AA1u

/* RTC WDT registers (verify offsets in ESP32-C3 TRM) */
#define RTC_CNTL_WDTCONFIG0_REG       REG32(RTC_CNTL_BASE_ADDR + 0x0090u)
#define RTC_CNTL_WDTCONFIG1_REG       REG32(RTC_CNTL_BASE_ADDR + 0x0094u)
#define RTC_CNTL_WDTFEED_REG          REG32(RTC_CNTL_BASE_ADDR + 0x00A4u)
#define RTC_CNTL_WDTWPROTECT_REG      REG32(RTC_CNTL_BASE_ADDR + 0x00A8u)

/* TIMG0 MWDT0 registers (verify offsets in ESP32-C3 TRM) */
#define TIMG0_WDTCONFIG0_REG          REG32(TIMG0_BASE_ADDR + 0x0048u)
#define TIMG0_WDTCONFIG1_REG          REG32(TIMG0_BASE_ADDR + 0x004Cu)
#define TIMG0_WDTFEED_REG             REG32(TIMG0_BASE_ADDR + 0x0060u)
#define TIMG0_WDTWPROTECT_REG         REG32(TIMG0_BASE_ADDR + 0x0064u)

/* Common WDTCONFIG0 bit masks (confirm exact positions in ESP32-C3 TRM) */
#define WDT_CONFIG0_EN_BIT            (1u << 31)  /* Master WDT enable */
#define WDT_CONFIG0_FLASHBOOT_MOD_EN  (1u << 10)  /* Flash boot protection enable */
#define WDT_CONFIG0_STG0_SHIFT        29u         /* Stage 0 action field */
#define WDT_CONFIG0_STG0_MASK         (0x3u << WDT_CONFIG0_STG0_SHIFT)
#define WDT_STAGE_ACTION_OFF          0u
#define WDT_STAGE_ACTION_INT          1u
#define WDT_STAGE_ACTION_CPU_RST      2u
#define WDT_STAGE_ACTION_SYS_RST      3u

static inline void rtc_wdt_unlock(void) {
    RTC_CNTL_WDTWPROTECT_REG = WDT_WRITE_PROTECT_KEY;
}

static inline void rtc_wdt_lock(void) {
    RTC_CNTL_WDTWPROTECT_REG = 0u;
}

static inline void mwdt0_unlock(void) {
    TIMG0_WDTWPROTECT_REG = WDT_WRITE_PROTECT_KEY;
}

static inline void mwdt0_lock(void) {
    TIMG0_WDTWPROTECT_REG = 0u;
}

void rtc_wdt_c3_disable(void) {
    rtc_wdt_unlock();
    RTC_CNTL_WDTCONFIG0_REG &= ~(WDT_CONFIG0_EN_BIT | WDT_CONFIG0_FLASHBOOT_MOD_EN | WDT_CONFIG0_STG0_MASK);
    rtc_wdt_lock();
}

void rtc_wdt_c3_feed(void) {
    rtc_wdt_unlock();
    RTC_CNTL_WDTFEED_REG = 1u;
    rtc_wdt_lock();
}

void rtc_wdt_c3_enable_reset(uint32_t stage0_ticks) {
    rtc_wdt_unlock();
    RTC_CNTL_WDTCONFIG1_REG = stage0_ticks;
    uint32_t cfg = RTC_CNTL_WDTCONFIG0_REG;
    cfg &= ~(WDT_CONFIG0_STG0_MASK | WDT_CONFIG0_FLASHBOOT_MOD_EN);
    cfg |= ((WDT_STAGE_ACTION_SYS_RST << WDT_CONFIG0_STG0_SHIFT) & WDT_CONFIG0_STG0_MASK)
         | WDT_CONFIG0_EN_BIT;
    RTC_CNTL_WDTCONFIG0_REG = cfg;
    RTC_CNTL_WDTFEED_REG = 1u;
    rtc_wdt_lock();
}

void mwdt0_c3_disable(void) {
    mwdt0_unlock();
    TIMG0_WDTCONFIG0_REG &= ~(WDT_CONFIG0_EN_BIT | WDT_CONFIG0_STG0_MASK);
    mwdt0_lock();
}

void mwdt0_c3_feed(void) {
    mwdt0_unlock();
    TIMG0_WDTFEED_REG = 1u;
    mwdt0_lock();
}

void mwdt0_c3_enable_reset(uint32_t stage0_ticks) {
    mwdt0_unlock();
    TIMG0_WDTCONFIG1_REG = stage0_ticks;
    uint32_t cfg = TIMG0_WDTCONFIG0_REG;
    cfg &= ~WDT_CONFIG0_STG0_MASK;
    cfg |= ((WDT_STAGE_ACTION_SYS_RST << WDT_CONFIG0_STG0_SHIFT) & WDT_CONFIG0_STG0_MASK)
         | WDT_CONFIG0_EN_BIT;
    TIMG0_WDTCONFIG0_REG = cfg;
    TIMG0_WDTFEED_REG = 1u;
    mwdt0_lock();
}

void wdt_c3_disable_all(void) {
    rtc_wdt_c3_disable();
    mwdt0_c3_disable();
}
