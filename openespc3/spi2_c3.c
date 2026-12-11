#include "spi2_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/*
 * ESP32-C3 SPI2 (GP-SPI2) Base Address: 0x60024000
 * Confirm exact register offsets & bit positions against your ESP32-C3 TRM.
 */
#define SPI2_BASE_ADDR             0x60024000u

#define SPI2_CMD_REG               REG32(SPI2_BASE_ADDR + 0x0000u)
#define SPI2_CTRL_REG              REG32(SPI2_BASE_ADDR + 0x0008u)
#define SPI2_CLOCK_REG             REG32(SPI2_BASE_ADDR + 0x0014u)
#define SPI2_USER_REG              REG32(SPI2_BASE_ADDR + 0x0018u)
#define SPI2_USER1_REG             REG32(SPI2_BASE_ADDR + 0x001Cu)
#define SPI2_USER2_REG             REG32(SPI2_BASE_ADDR + 0x0020u)
#define SPI2_MISC_REG              REG32(SPI2_BASE_ADDR + 0x0024u)
#define SPI2_W_REG(n)              REG32(SPI2_BASE_ADDR + 0x0098u + (4u * (n)))

/* Common control/command bits (confirm exact bit indices in ESP32-C3 TRM) */
#define SPI2_CMD_USR_BIT           (1u << 24)  /* Trigger user-defined transfer */
#define SPI2_CTRL_WR_BIT_ORDER     (1u << 26)  /* LSB-first TX bit order if set */
#define SPI2_CTRL_RD_BIT_ORDER     (1u << 25)  /* LSB-first RX bit order if set */

#define SPI2_USER_USR_MOSI_BIT     (1u << 28)  /* Enable MOSI phase */
#define SPI2_USER_USR_MISO_BIT     (1u << 27)  /* Enable MISO phase */
#define SPI2_USER_CK_OUT_EDGE_BIT  (1u << 7)   /* Clock edge phase adjustment */
#define SPI2_MISC_CK_IDLE_EDGE_BIT (1u << 9)   /* Clock idle polarity (CPOL) */

#define SPI2_FIFO_MAX_BYTES        64u         /* 16 x 32-bit W registers */

static uint32_t pack_bytes_to_u32(const uint8_t *buf, size_t remaining) {
    uint32_t word = 0u;
    for (size_t i = 0u; i < 4u && i < remaining; i++) {
        word |= ((uint32_t)buf[i]) << (8u * i);
    }
    return word;
}

static void unpack_u32_to_bytes(uint32_t word, uint8_t *buf, size_t remaining) {
    for (size_t i = 0u; i < 4u && i < remaining; i++) {
        buf[i] = (uint8_t)((word >> (8u * i)) & 0xFFu);
    }
}

void spi2_c3_set_clock_div(uint32_t apb_clk_hz, uint32_t sclk_hz) {
    uint32_t apb = (apb_clk_hz != 0u) ? apb_clk_hz : 80000000u;
    uint32_t target = (sclk_hz != 0u) ? sclk_hz : 1000000u;
    if (target > apb) {
        target = apb;
    }

    /* Integer prescaler approximation: div_n >= 1 */
    uint32_t div_n = apb / target;
    if (div_n == 0u) {
        div_n = 1u;
    }
    uint32_t div_pre = 1u;
    uint32_t div_cnt = (div_n > 1u) ? (div_n - 1u) : 1u;
    uint32_t div_h = div_cnt / 2u;

    /* Pack divider fields (verify exact bit shifts in ESP32-C3 TRM) */
    uint32_t clk_reg = ((div_pre - 1u) & 0xFu)
                     | ((div_cnt & 0x3Fu) << 6)
                     | ((div_h & 0x3Fu) << 12);
    SPI2_CLOCK_REG = clk_reg;
}

void spi2_c3_set_mode(spi2_c3_mode_t mode) {
    bool cpol = (mode == SPI2_MODE_2) || (mode == SPI2_MODE_3);
    bool cpha = (mode == SPI2_MODE_1) || (mode == SPI2_MODE_3);

    uint32_t misc = SPI2_MISC_REG;
    if (cpol) {
        misc |= SPI2_MISC_CK_IDLE_EDGE_BIT;
    } else {
        misc &= ~SPI2_MISC_CK_IDLE_EDGE_BIT;
    }
    SPI2_MISC_REG = misc;

    uint32_t user = SPI2_USER_REG;
    if (cpha) {
        user |= SPI2_USER_CK_OUT_EDGE_BIT;
    } else {
        user &= ~SPI2_USER_CK_OUT_EDGE_BIT;
    }
    SPI2_USER_REG = user;
}

void spi2_c3_init(const spi2_c3_config_t *cfg) {
    if (cfg == 0) {
        return;
    }

    /* Disable extra command/address phases for raw byte-stream transfers */
    SPI2_USER1_REG = 0u;
    SPI2_USER2_REG = 0u;

    uint32_t ctrl = SPI2_CTRL_REG;
    ctrl &= ~(SPI2_CTRL_WR_BIT_ORDER | SPI2_CTRL_RD_BIT_ORDER);
    if (cfg->lsb_first) {
        ctrl |= (SPI2_CTRL_WR_BIT_ORDER | SPI2_CTRL_RD_BIT_ORDER);
    }
    SPI2_CTRL_REG = ctrl;

    spi2_c3_set_clock_div(cfg->apb_clk_hz, cfg->sclk_hz);
    spi2_c3_set_mode(cfg->mode);
}

static int spi2_transfer_chunk(const uint8_t *tx_chunk, uint8_t *rx_chunk, size_t chunk_len) {
    if (chunk_len == 0u || chunk_len > SPI2_FIFO_MAX_BYTES) {
        return -1;
    }

    size_t words = (chunk_len + 3u) / 4u;
    if (tx_chunk != 0) {
        for (size_t w = 0u; w < words; w++) {
            size_t offset = w * 4u;
            SPI2_W_REG(w) = pack_bytes_to_u32(tx_chunk + offset, chunk_len - offset);
        }
    }

    uint32_t bit_len = (uint32_t)(chunk_len * 8u);
    /* Set MOSI/MISO bit lengths in USER1_REG (verify exact field shifts in TRM) */
    SPI2_USER1_REG = ((bit_len - 1u) << 26) | ((bit_len - 1u) << 17);

    uint32_t user = SPI2_USER_REG;
    user &= ~(SPI2_USER_USR_MOSI_BIT | SPI2_USER_USR_MISO_BIT);
    if (tx_chunk != 0) {
        user |= SPI2_USER_USR_MOSI_BIT;
    }
    if (rx_chunk != 0) {
        user |= SPI2_USER_USR_MISO_BIT;
    }
    SPI2_USER_REG = user;

    /* Start transaction and wait until hardware clears USR bit */
    SPI2_CMD_REG |= SPI2_CMD_USR_BIT;
    while ((SPI2_CMD_REG & SPI2_CMD_USR_BIT) != 0u) {
        __asm__ volatile ("nop");
    }

    if (rx_chunk != 0) {
        for (size_t w = 0u; w < words; w++) {
            size_t offset = w * 4u;
            unpack_u32_to_bytes(SPI2_W_REG(w), rx_chunk + offset, chunk_len - offset);
        }
    }

    return (int)chunk_len;
}

int spi2_c3_transfer(const uint8_t *tx_buf, uint8_t *rx_buf, size_t len) {
    if (len == 0u || (tx_buf == 0 && rx_buf == 0)) {
        return -1;
    }

    size_t sent = 0u;
    while (sent < len) {
        size_t chunk = len - sent;
        if (chunk > SPI2_FIFO_MAX_BYTES) {
            chunk = SPI2_FIFO_MAX_BYTES;
        }
        const uint8_t *tx_ptr = (tx_buf != 0) ? (tx_buf + sent) : 0;
        uint8_t *rx_ptr = (rx_buf != 0) ? (rx_buf + sent) : 0;

        int rc = spi2_transfer_chunk(tx_ptr, rx_ptr, chunk);
        if (rc < 0) {
            return rc;
        }
        sent += (size_t)rc;
    }

    return (int)sent;
}

int spi2_c3_write(const uint8_t *tx_buf, size_t len) {
    return spi2_c3_transfer(tx_buf, 0, len);
}

int spi2_c3_read(uint8_t *rx_buf, size_t len) {
    return spi2_c3_transfer(0, rx_buf, len);
}
