#ifndef UART0_C3_H
#define UART0_C3_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

void uart0_c3_set_baudrate(uint32_t clk_hz, uint32_t baud);
void uart0_c3_init(uint32_t clk_hz, uint32_t baud);

/* TX FIFO operations */
bool uart0_c3_tx_ready(void);
void uart0_c3_putc(char c);
void uart0_c3_puts(const char *s);
size_t uart0_c3_write_nonblock(const uint8_t *buf, size_t len);
void uart0_c3_write(const uint8_t *buf, size_t len);
void uart0_c3_flush_tx(void);

/* RX polling & ring-buffer IRQ operations */
bool uart0_c3_available(void);
int uart0_c3_getc_nonblock(void);
uint8_t uart0_c3_getc(void);
size_t uart0_c3_read(uint8_t *buf, size_t max_len);

void uart0_c3_enable_rx_irq(bool enable);
void uart0_c3_irq_handler(void);

#endif
