#include "usb_jtag_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/* ESP32-C3 USB Serial/JTAG Controller Base (0x60043000) */
#define USB_SERIAL_JTAG_BASE          0x60043000u

#define USB_JTAG_EP1_REG              REG32(USB_SERIAL_JTAG_BASE + 0x0000u)
#define USB_JTAG_EP1_CONF_REG         REG32(USB_SERIAL_JTAG_BASE + 0x0004u)
#define USB_JTAG_INT_RAW_REG          REG32(USB_SERIAL_JTAG_BASE + 0x0008u)
#define USB_JTAG_INT_ST_REG           REG32(USB_SERIAL_JTAG_BASE + 0x000Cu)
#define USB_JTAG_INT_ENA_REG          REG32(USB_SERIAL_JTAG_BASE + 0x0010u)
#define USB_JTAG_INT_CLR_REG          REG32(USB_SERIAL_JTAG_BASE + 0x0014u)
#define USB_JTAG_CONF0_REG            REG32(USB_SERIAL_JTAG_BASE + 0x0018u)

/* EP1_CONF_REG bit fields */
#define EP1_CONF_WR_DONE              (1u << 0)  /* Flush/commit IN packet to host */
#define EP1_CONF_SERIAL_IN_FREE       (1u << 1)  /* 1 = IN endpoint buffer has space */
#define EP1_CONF_SERIAL_OUT_AVAIL     (1u << 2)  /* 1 = OUT endpoint has received bytes */

/* Interrupt bits */
#define USB_JTAG_INTR_SERIAL_OUT_RECV (1u << 2)

/* CONF0_REG USB PHY enable bits */
#define CONF0_USB_PAD_ENABLE          (1u << 5)
#define CONF0_DP_PULL_UP              (1u << 6)

#define RX_RING_SIZE                  256u
#define RX_RING_MASK                  (RX_RING_SIZE - 1u)

static volatile uint8_t  s_rx_buf[RX_RING_SIZE];
static volatile uint32_t s_rx_head = 0u;
static volatile uint32_t s_rx_tail = 0u;
static volatile bool     s_rx_irq_active = false;

static inline bool rx_ring_empty(void) {
    return s_rx_head == s_rx_tail;
}

static inline bool rx_ring_full(void) {
    return ((s_rx_head + 1u) & RX_RING_MASK) == s_rx_tail;
}

static void rx_ring_push(uint8_t byte) {
    if (!rx_ring_full()) {
        s_rx_buf[s_rx_head] = byte;
        s_rx_head = (s_rx_head + 1u) & RX_RING_MASK;
    }
}

static int rx_ring_pop(void) {
    if (rx_ring_empty()) {
        return -1;
    }
    uint8_t byte = s_rx_buf[s_rx_tail];
    s_rx_tail = (s_rx_tail + 1u) & RX_RING_MASK;
    return (int)byte;
}

static void drain_hw_fifo_to_ring(void) {
    while ((USB_JTAG_EP1_CONF_REG & EP1_CONF_SERIAL_OUT_AVAIL) != 0u) {
        uint8_t byte = (uint8_t)(USB_JTAG_EP1_REG & 0xFFu);
        rx_ring_push(byte);
    }
}

void usb_jtag_c3_init(void) {
    /* Ensure internal USB PHY and full-speed pull-up on D+ (GPIO19) are active */
    USB_JTAG_CONF0_REG |= (CONF0_USB_PAD_ENABLE | CONF0_DP_PULL_UP);
    USB_JTAG_INT_ENA_REG = 0u;
    USB_JTAG_INT_CLR_REG = 0xFFFFFFFFu;
}

void usb_jtag_c3_flush(void) {
    while ((USB_JTAG_EP1_CONF_REG & EP1_CONF_SERIAL_IN_FREE) == 0u) {
        __asm__ volatile ("nop");
    }
    USB_JTAG_EP1_CONF_REG |= EP1_CONF_WR_DONE;
}

void usb_jtag_c3_putc(char c) {
    while ((USB_JTAG_EP1_CONF_REG & EP1_CONF_SERIAL_IN_FREE) == 0u) {
        __asm__ volatile ("nop");
    }
    USB_JTAG_EP1_REG = (uint8_t)c;
}

void usb_jtag_c3_write(const uint8_t *buf, size_t len) {
    for (size_t i = 0; i < len; i++) {
        usb_jtag_c3_putc((char)buf[i]);
    }
    usb_jtag_c3_flush();
}

void usb_jtag_c3_puts(const char *s) {
    while (*s) {
        if (*s == '\n') {
            usb_jtag_c3_putc('\r');
        }
        usb_jtag_c3_putc(*s++);
    }
    usb_jtag_c3_flush();
}

bool usb_jtag_c3_available(void) {
    if (s_rx_irq_active) {
        return !rx_ring_empty();
    }
    return (USB_JTAG_EP1_CONF_REG & EP1_CONF_SERIAL_OUT_AVAIL) != 0u;
}

int usb_jtag_c3_getc_nonblock(void) {
    if (s_rx_irq_active) {
        return rx_ring_pop();
    }
    if ((USB_JTAG_EP1_CONF_REG & EP1_CONF_SERIAL_OUT_AVAIL) == 0u) {
        return -1;
    }
    return (int)(USB_JTAG_EP1_REG & 0xFFu);
}

uint8_t usb_jtag_c3_getc(void) {
    while (!usb_jtag_c3_available()) {
        __asm__ volatile ("nop");
    }
    int val = usb_jtag_c3_getc_nonblock();
    return (val >= 0) ? (uint8_t)val : 0u;
}

void usb_jtag_c3_enable_rx_irq(bool enable) {
    s_rx_irq_active = enable;
    if (enable) {
        USB_JTAG_INT_CLR_REG = USB_JTAG_INTR_SERIAL_OUT_RECV;
        USB_JTAG_INT_ENA_REG |= USB_JTAG_INTR_SERIAL_OUT_RECV;
    } else {
        USB_JTAG_INT_ENA_REG &= ~USB_JTAG_INTR_SERIAL_OUT_RECV;
    }
}

void usb_jtag_c3_irq_handler(void) {
    uint32_t status = USB_JTAG_INT_ST_REG;
    if ((status & USB_JTAG_INTR_SERIAL_OUT_RECV) != 0u) {
        drain_hw_fifo_to_ring();
        USB_JTAG_INT_CLR_REG = USB_JTAG_INTR_SERIAL_OUT_RECV;
    }
}
