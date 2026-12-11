#ifndef USB_JTAG_C3_H
#define USB_JTAG_C3_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

void usb_jtag_c3_init(void);
void usb_jtag_c3_putc(char c);
void usb_jtag_c3_flush(void);
void usb_jtag_c3_puts(const char *s);
void usb_jtag_c3_write(const uint8_t *buf, size_t len);

bool usb_jtag_c3_available(void);
int  usb_jtag_c3_getc_nonblock(void);
uint8_t usb_jtag_c3_getc(void);

/* Optional interrupt-driven RX into ring buffer */
void usb_jtag_c3_enable_rx_irq(bool enable);
void usb_jtag_c3_irq_handler(void);

#endif
