#ifndef TIMER_C3_H
#define TIMER_C3_H

#include <stdint.h>
#include <stdbool.h>

void timer0_c3_init_us(uint32_t apb_clk_hz);
uint64_t timer0_c3_read_ticks(void);
uint64_t timer0_c3_micros(void);
uint64_t timer0_c3_millis(void);

void delay_us(uint64_t us);
void delay_ms(uint64_t ms);

#endif
