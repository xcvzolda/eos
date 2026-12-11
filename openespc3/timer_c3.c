#include "timer_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/* ESP32-C3 Timer Group 0 Base Address */
#define TIMG0_BASE_ADDR          0x6001F000u

/*
 * Verify exact offsets against your ESP32-C3 Technical Reference Manual:
 * T0CONFIG   : prescaler (divider), increase/decrease, alarm/autoreload, enable
 * T0LO / HI  : latched 54-bit counter low/high words
 * T0UPDATE   : write to trigger atomic latch of counter into T0LO / T0HI
 * T0LOADLO/HI: reload value to load on T0LOAD write
 * T0LOAD     : write any value to load T0LOADLO/HI into the counter
 */
#define TIMG0_T0CONFIG_REG       REG32(TIMG0_BASE_ADDR + 0x0000u)
#define TIMG0_T0LO_REG           REG32(TIMG0_BASE_ADDR + 0x0004u)
#define TIMG0_T0HI_REG           REG32(TIMG0_BASE_ADDR + 0x0008u)
#define TIMG0_T0UPDATE_REG       REG32(TIMG0_BASE_ADDR + 0x000Cu)
#define TIMG0_T0LOADLO_REG       REG32(TIMG0_BASE_ADDR + 0x0018u)
#define TIMG0_T0LOADHI_REG       REG32(TIMG0_BASE_ADDR + 0x001Cu)
#define TIMG0_T0LOAD_REG         REG32(TIMG0_BASE_ADDR + 0x0020u)

/* Common T0CONFIG bit positions (confirm in ESP32-C3 TRM) */
#define T0_EN_BIT                (1u << 31)  /* Counter enable */
#define T0_INCREASE_BIT          (1u << 30)  /* 1 = count up, 0 = count down */
#define T0_DIVIDER_SHIFT         13u         /* 16-bit clock prescaler [2..65536] */
#define T0_DIVIDER_MASK          (0xFFFFu << T0_DIVIDER_SHIFT)
#define T0_UPDATE_BUSY_BIT       (1u << 31)  /* Clears when latch completes (if used) */

/* 54-bit counter mask (bits 0..53) */
#define T0_54BIT_MASK            0x003FFFFFFFFFFFFFULL

static uint64_t s_ticks_per_us = 1u;

void timer0_c3_init_us(uint32_t apb_clk_hz) {
    /* Default APB clock is 80 MHz when not explicitly passed */
    uint32_t clk = (apb_clk_hz != 0u) ? apb_clk_hz : 80000000u;

    /* Target 1 MHz timer tick (1 tick = 1 us), clamped to valid divider range */
    uint32_t divider = clk / 1000000u;
    if (divider < 2u) {
        divider = 2u;
    } else if (divider > 65536u) {
        divider = 65536u;
    }
    s_ticks_per_us = (uint64_t)(clk / divider);
    if (s_ticks_per_us == 0u) {
        s_ticks_per_us = 1u;
    }

    /* Disable counter before modifying divider and mode */
    uint32_t cfg = TIMG0_T0CONFIG_REG;
    cfg &= ~T0_EN_BIT;
    TIMG0_T0CONFIG_REG = cfg;

    /* Set divider (0 maps to 65536 on hardware prescaler) and count-up direction */
    uint32_t div_field = (divider == 65536u) ? 0u : divider;
    cfg &= ~T0_DIVIDER_MASK;
    cfg |= ((div_field << T0_DIVIDER_SHIFT) & T0_DIVIDER_MASK) | T0_INCREASE_BIT;
    TIMG0_T0CONFIG_REG = cfg;

    /* Zero counter and trigger reload */
    TIMG0_T0LOADLO_REG = 0u;
    TIMG0_T0LOADHI_REG = 0u;
    TIMG0_T0LOAD_REG   = 1u;

    /* Enable counter */
    TIMG0_T0CONFIG_REG = cfg | T0_EN_BIT;
}

uint64_t timer0_c3_read_ticks(void) {
    /* Request atomic counter snapshot */
    TIMG0_T0UPDATE_REG = 1u;
    while ((TIMG0_T0UPDATE_REG & T0_UPDATE_BUSY_BIT) != 0u) {
        __asm__ volatile ("nop");
    }

    uint64_t lo = (uint64_t)TIMG0_T0LO_REG;
    uint64_t hi = (uint64_t)TIMG0_T0HI_REG;
    return ((hi << 32) | lo) & T0_54BIT_MASK;
}

uint64_t timer0_c3_micros(void) {
    return timer0_c3_read_ticks() / s_ticks_per_us;
}

uint64_t timer0_c3_millis(void) {
    return timer0_c3_micros() / 1000ULL;
}

void delay_us(uint64_t us) {
    uint64_t start = timer0_c3_micros();
    while ((timer0_c3_micros() - start) < us) {
        __asm__ volatile ("nop");
    }
}

void delay_ms(uint64_t ms) {
    while (ms > 0ULL) {
        uint64_t chunk = (ms > 1000ULL) ? 1000ULL : ms;
        delay_us(chunk * 1000ULL);
        ms -= chunk;
    }
}
