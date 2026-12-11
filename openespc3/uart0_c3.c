#include "uart0_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define UART0_BASE_ADDR           0x60000000u

#define UART0_FIFO_REG            REG32(UART0_BASE_ADDR + 0x0000u)
#define UART0_INT_RAW_REG         REG32(UART0_BASE_ADDR + 0x0004u)
#define UART0_INT_ST_REG          REG32(UART0_BASE_ADDR + 0x0008u)
#define UART0_INT_ENA_REG         REG32(UART0_BASE_ADDR + 0x000Cu)
#define UART0_INT_CLR_REG         REG32(UART0_BASE_ADDR + 0x0010u)
#define UART0_CLKDIV_REG          REG32(UART0_BASE_ADDR + 0x0014u)
#define UART0_STATUS_REG          REG32(UART0_BASE_ADDR + 0x001Cu)

/* CLKDIV_REG fields: 20-bit integer divider + 4-bit fractional divider (1/16) */
#define UART_CLKDIV_INT_MASK      0x000FFFFFu
#define UART_CLKDIV_FRAG_SHIFT    20u
#define UART_CLKDIV_FRAG_MASK     (0xFu << UART_CLKDIV_FRAG_SHIFT)

/* STATUS_REG fields */
#define UART_RXFIFO_CNT_MASK      0x3FFu
#define UART_TXFIFO_CNT_SHIFT     16u
#define UART_TXFIFO_CNT_MASK      (0x3FFu << UART_TXFIFO_CNT_SHIFT)
#define UART_FIFO_DEPTH           128u

/* Common interrupt bits (verify exact positions in ESP32-C3 TRM) */
#define UART_INTR_RXFIFO_FULL     (1u << 0)
#define UART_INTR_RXFIFO_OVF      (1u << 4)
#define UART_INTR_RXFIFO_TOUT     (1u << 8)
#define UART_RX_IRQ_MASK          (UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_OVF | UART_INTR_RXFIFO_TOUT)

/* Ring buffer for interrupt-driven RX */
#define RX_RING_SIZE              256u
#define RX_RING_MASK              (RX_RING_SIZE - 1u)

static volatile uint8_t  s_rx_ring[RX_RING_SIZE];
static volatile uint32_t s_rx_head = 0u;
static volatile uint32_t s_rx_tail = 0u;
static volatile bool     s_rx_irq_enabled = false;

static inline uint32_t tx_fifo_count(void) {
    return (UART0_STATUS_REG & UART_TXFIFO_CNT_MASK) >> UART_TXFIFO_CNT_SHIFT;
}

static inline uint32_t rx_fifo_count(void) {
    return (UART0_STATUS_REG & UART_RXFIFO_CNT_MASK);
}

static inline bool rx_ring_empty(void) {
    return s_rx_head == s_rx_tail;
}

static inline bool rx_ring_full(void) {
    return ((s_rx_head + 1u) & RX_RING_MASK) == s_rx_tail;
}

static void rx_ring_push(uint8_t byte) {
    if (!rx_ring_full()) {
        s_rx_ring[s_rx_head] = byte;
        s_rx_head = (s_rx_head + 1u) & RX_RING_MASK;
    }
}

static int rx_ring_pop(void) {
    if (rx_ring_empty()) {
        return -1;
    }
    uint8_t byte = s_rx_ring[s_rx_tail];
    s_rx_tail = (s_rx_tail + 1u) & RX_RING_MASK;
    return (int)byte;
}

static void drain_rx_fifo_to_ring(void) {
    while (rx_fifo_count() > 0u) {
        uint8_t b = (uint8_t)(UART0_FIFO_REG & 0xFFu);
        rx_ring_push(b);
    }
}

void uart0_c3_set_baudrate(uint32_t clk_hz, uint32_t baud) {
    if (baud == 0u) {
        return;
    }
    uint32_t src_clk = (clk_hz != 0u) ? clk_hz : 80000000u;

    /* Scale numerator by 16 to compute integer + 1/16 fractional divider */
    uint64_t scaled = ((uint64_t)src_clk * 16ULL) / (uint64_t)baud;
    uint32_t div_int = (uint32_t)(scaled / 16ULL);
    uint32_t div_frag = (uint32_t)(scaled % 16ULL);

    if (div_int > UART_CLKDIV_INT_MASK) {
        div_int = UART_CLKDIV_INT_MASK;
    }

    uint32_t reg = UART0_CLKDIV_REG;
    reg &= ~(UART_CLKDIV_INT_MASK | UART_CLKDIV_FRAG_MASK);
    reg |= (div_int & UART_CLKDIV_INT_MASK);
    reg |= ((div_frag << UART_CLKDIV_FRAG_SHIFT) & UART_CLKDIV_FRAG_MASK);
    UART0_CLKDIV_REG = reg;
}

void uart0_c3_init(uint32_t clk_hz, uint32_t baud) {
    UART0_INT_ENA_REG = 0u;
    UART0_INT_CLR_REG = 0xFFFFFFFFu;
    uart0_c3_set_baudrate(clk_hz, baud);
}

bool uart0_c3_tx_ready(void) {
    return tx_fifo_count() < UART_FIFO_DEPTH;
}

void uart0_c3_putc(char c) {
    while (!uart0_c3_tx_ready()) {
        __asm__ volatile ("nop");
    }
    UART0_FIFO_REG = (uint8_t)c;
}

void uart0_c3_puts(const char *s) {
    if (s == 0) {
        return;
    }
    while (*s) {
        if (*s == '\n') {
            uart0_c3_putc('\r');
        }
        uart0_c3_putc(*s++);
    }
}

size_t uart0_c3_write_nonblock(const uint8_t *buf, size_t len) {
    if (buf == 0 || len == 0u) {
        return 0u;
    }
    size_t count = tx_fifo_count();
    size_t avail = (count < UART_FIFO_DEPTH) ? (UART_FIFO_DEPTH - count) : 0u;
    size_t to_send = (len < avail) ? len : avail;

    for (size_t i = 0u; i < to_send; i++) {
        UART0_FIFO_REG = buf[i];
    }
    return to_send;
}

void uart0_c3_write(const uint8_t *buf, size_t len) {
    if (buf == 0) {
        return;
    }
    size_t sent = 0u;
    while (sent < len) {
        sent += uart0_c3_write_nonblock(buf + sent, len - sent);
        if (sent < len) {
            __asm__ volatile ("nop");
        }
    }
}

void uart0_c3_flush_tx(void) {
    while (tx_fifo_count() > 0u) {
        __asm__ volatile ("nop");
    }
}

bool uart0_c3_available(void) {
    if (s_rx_irq_enabled) {
        return !rx_ring_empty();
    }
    return rx_fifo_count() > 0u;
}

int uart0_c3_getc_nonblock(void) {
    if (s_rx_irq_enabled) {
        return rx_ring_pop();
    }
    if (rx_fifo_count() == 0u) {
        return -1;
    }
    return (int)(UART0_FIFO_REG & 0xFFu);
}

uint8_t uart0_c3_getc(void) {
    while (!uart0_c3_available()) {
        __asm__ volatile ("nop");
    }
    int ch = uart0_c3_getc_nonblock();
    return (ch >= 0) ? (uint8_t)ch : 0u;
}

size_t uart0_c3_read(uint8_t *buf, size_t max_len) {
    if (buf == 0 || max_len == 0u) {
        return 0u;
    }
    size_t n = 0u;
    while (n < max_len) {
        int ch = uart0_c3_getc_nonblock();
        if (ch < 0) {
            break;
        }
        buf[n++] = (uint8_t)ch;
    }
    return n;
}

void uart0_c3_enable_rx_irq(bool enable) {
    s_rx_irq_enabled = enable;
    if (enable) {
        UART0_INT_CLR_REG = UART_RX_IRQ_MASK;
        UART0_INT_ENA_REG |= UART_RX_IRQ_MASK;
    } else {
        UART0_INT_ENA_REG &= ~UART_RX_IRQ_MASK;
    }
}

void uart0_c3_irq_handler(void) {
    uint32_t status = UART0_INT_ST_REG;
    if ((status & UART_RX_IRQ_MASK) != 0u) {
        drain_rx_fifo_to_ring();
        UART0_INT_CLR_REG = (status & UART_RX_IRQ_MASK);
    }
}
