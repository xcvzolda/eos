#include "blkdev_spi2.h"

/* SPI NOR Flash standard opcodes */
#define FLASH_CMD_WREN      0x06u
#define FLASH_CMD_RDSR1     0x05u
#define FLASH_CMD_READ      0x03u
#define FLASH_CMD_PP        0x02u
#define FLASH_CMD_SE_4K     0x20u
#define FLASH_CMD_JEDEC_ID  0x9Fu
#define FLASH_SR1_WIP       0x01u

/* SD/MMC SPI mode commands */
#define SD_CMD0_GO_IDLE     0x40u
#define SD_CMD1_SEND_OP     0x41u
#define SD_CMD8_IF_COND     0x48u
#define SD_CMD16_SET_BLKLEN 0x50u
#define SD_CMD17_READ_BLK   0x51u
#define SD_CMD24_WRITE_BLK  0x58u
#define SD_CMD32_ERASE_WR_S 0x60u
#define SD_CMD33_ERASE_WR_E 0x61u
#define SD_CMD38_ERASE      0x66u
#define SD_CMD55_APP_CMD    0x77u
#define SD_CMD58_READ_OCR   0x7Au
#define SD_ACMD41_OP_COND   0x69u

#define SD_DATA_TOKEN_READ  0xFEu
#define SD_DATA_TOKEN_WRITE 0xFEu

static uint8_t *flash_buf_ptr(blkdev_spi2_t *dev) {
    return dev->cfg.flash_sec_buf ? dev->cfg.flash_sec_buf : dev->static_sec_buf;
}

/* --- SPI NOR Flash helpers --- */

static void flash_cs_low(blkdev_spi2_t *dev) {
    if (dev->cfg.cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_write((uint32_t)dev->cfg.cs_pin, false);
    }
}

static void flash_cs_high(blkdev_spi2_t *dev) {
    if (dev->cfg.cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_write((uint32_t)dev->cfg.cs_pin, true);
    }
}

static int flash_read_jedec(blkdev_spi2_t *dev) {
    const uint8_t tx[4] = { FLASH_CMD_JEDEC_ID, 0x00u, 0x00u, 0x00u };
    uint8_t rx[4] = { 0u, 0u, 0u, 0u };

    flash_cs_low(dev);
    spi2_c3_transfer(tx, rx, sizeof(tx));
    flash_cs_high(dev);

    dev->jedec_id[0] = rx[1];
    dev->jedec_id[1] = rx[2];
    dev->jedec_id[2] = rx[3];
    if ((rx[1] == 0x00u && rx[2] == 0x00u && rx[3] == 0x00u) ||
        (rx[1] == 0xFFu && rx[2] == 0xFFu && rx[3] == 0xFFu)) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    return 0;
}

static int flash_write_enable(blkdev_spi2_t *dev) {
    const uint8_t cmd = FLASH_CMD_WREN;
    flash_cs_low(dev);
    spi2_c3_transfer(&cmd, 0, 1u);
    flash_cs_high(dev);
    return 0;
}

static int flash_wait_wip_clear(blkdev_spi2_t *dev, uint32_t max_iters) {
    const uint8_t tx[2] = { FLASH_CMD_RDSR1, 0x00u };
    uint8_t rx[2] = { 0u, FLASH_SR1_WIP };

    for (uint32_t i = 0u; i < max_iters; i++) {
        flash_cs_low(dev);
        spi2_c3_transfer(tx, rx, sizeof(tx));
        flash_cs_high(dev);
        if ((rx[1] & FLASH_SR1_WIP) == 0u) {
            return 0;
        }
        elib_delay_ms(1u);
    }
    elib_set_errno(ELIB_EIO);
    return -1;
}

static int flash_read_bytes(blkdev_spi2_t *dev, uint32_t addr, uint8_t *dst, size_t len) {
    uint8_t hdr[4] = {
        FLASH_CMD_READ,
        (uint8_t)((addr >> 16) & 0xFFu),
        (uint8_t)((addr >> 8) & 0xFFu),
        (uint8_t)(addr & 0xFFu)
    };
    flash_cs_low(dev);
    spi2_c3_transfer(hdr, 0, sizeof(hdr));
    spi2_c3_transfer(0, dst, len);
    flash_cs_high(dev);
    return 0;
}

static int flash_erase_4k(blkdev_spi2_t *dev, uint32_t sector_addr) {
    uint8_t cmd[4] = {
        FLASH_CMD_SE_4K,
        (uint8_t)((sector_addr >> 16) & 0xFFu),
        (uint8_t)((sector_addr >> 8) & 0xFFu),
        (uint8_t)(sector_addr & 0xFFu)
    };
    flash_write_enable(dev);
    flash_cs_low(dev);
    spi2_c3_transfer(cmd, 0, sizeof(cmd));
    flash_cs_high(dev);
    return flash_wait_wip_clear(dev, 400u);
}

static int flash_program_page(blkdev_spi2_t *dev, uint32_t page_addr, const uint8_t *src, size_t len) {
    if (len == 0u || len > BLKDEV_SPI2_FLASH_PAGE_SZ) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    uint8_t hdr[4] = {
        FLASH_CMD_PP,
        (uint8_t)((page_addr >> 16) & 0xFFu),
        (uint8_t)((page_addr >> 8) & 0xFFu),
        (uint8_t)(page_addr & 0xFFu)
    };
    flash_write_enable(dev);
    flash_cs_low(dev);
    spi2_c3_transfer(hdr, 0, sizeof(hdr));
    spi2_c3_transfer(src, 0, len);
    flash_cs_high(dev);
    return flash_wait_wip_clear(dev, 50u);
}

static int flash_write_512_block(blkdev_spi2_t *dev, uint32_t phys_lba, const uint8_t *src) {
    uint32_t byte_addr   = phys_lba * BLKDEV_SPI2_BLOCK_SIZE;
    uint32_t sector_base = byte_addr & ~(BLKDEV_SPI2_FLASH_SECTOR_SZ - 1u);
    uint32_t sub_offset  = byte_addr - sector_base;
    uint8_t *sec_buf     = flash_buf_ptr(dev);

    if (flash_read_bytes(dev, sector_base, sec_buf, BLKDEV_SPI2_FLASH_SECTOR_SZ) != 0) {
        return -1;
    }
    elib_memcpy(sec_buf + sub_offset, src, BLKDEV_SPI2_BLOCK_SIZE);

    if (flash_erase_4k(dev, sector_base) != 0) {
        return -1;
    }
    for (uint32_t off = 0u; off < BLKDEV_SPI2_FLASH_SECTOR_SZ; off += BLKDEV_SPI2_FLASH_PAGE_SZ) {
        if (flash_program_page(dev, sector_base + off, sec_buf + off, BLKDEV_SPI2_FLASH_PAGE_SZ) != 0) {
            return -1;
        }
    }
    return 0;
}

/* --- SD/MMC SPI helpers --- */

static void sd_cs_low(blkdev_spi2_t *dev) {
    if (dev->cfg.cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_write((uint32_t)dev->cfg.cs_pin, false);
    }
}

static void sd_cs_high(blkdev_spi2_t *dev) {
    uint8_t dummy = 0xFFu;
    if (dev->cfg.cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_write((uint32_t)dev->cfg.cs_pin, true);
    }
    spi2_c3_transfer(&dummy, 0, 1u);
}

static uint8_t sd_xfer_byte(uint8_t out) {
    uint8_t in = 0xFFu;
    spi2_c3_transfer(&out, &in, 1u);
    return in;
}

static uint8_t sd_send_cmd(blkdev_spi2_t *dev, uint8_t cmd, uint32_t arg, uint8_t crc) {
    sd_cs_high(dev);
    sd_cs_low(dev);

    uint8_t pkt[6] = {
        cmd,
        (uint8_t)((arg >> 24) & 0xFFu),
        (uint8_t)((arg >> 16) & 0xFFu),
        (uint8_t)((arg >> 8) & 0xFFu),
        (uint8_t)(arg & 0xFFu),
        crc
    };
    spi2_c3_transfer(pkt, 0, sizeof(pkt));

    for (uint32_t i = 0u; i < 16u; i++) {
        uint8_t r1 = sd_xfer_byte(0xFFu);
        if ((r1 & 0x80u) == 0u) {
            return r1;
        }
    }
    return 0xFFu;
}

static int sd_init(blkdev_spi2_t *dev) {
    dev->sd_block_addr = false;

    if (dev->cfg.apb_clk_hz > 0u) {
        spi2_c3_set_clock(dev->cfg.apb_clk_hz, 400000u);
    }

    if (dev->cfg.cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_write((uint32_t)dev->cfg.cs_pin, true);
    }
    elib_delay_ms(2u);

    /* At least 74 clock pulses with CS high */
    uint8_t idle_clks[10];
    elib_memset(idle_clks, 0xFFu, sizeof(idle_clks));
    spi2_c3_transfer(idle_clks, 0, sizeof(idle_clks));

    if (sd_send_cmd(dev, SD_CMD0_GO_IDLE, 0u, 0x95u) != 0x01u) {
        sd_cs_high(dev);
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    bool is_sd_v2 = false;
    uint8_t r1 = sd_send_cmd(dev, SD_CMD8_IF_COND, 0x000001AAu, 0x87u);
    if (r1 == 0x01u) {
        uint8_t echo[4] = {
            sd_xfer_byte(0xFFu),
            sd_xfer_byte(0xFFu),
            sd_xfer_byte(0xFFu),
            sd_xfer_byte(0xFFu)
        };
        if (echo[2] == 0x01u && echo[3] == 0xAAu) {
            is_sd_v2 = true;
        }
    }

    bool ready = false;
    for (uint32_t attempt = 0u; attempt < 200u; attempt++) {
        if (is_sd_v2) {
            (void)sd_send_cmd(dev, SD_CMD55_APP_CMD, 0u, 0x65u);
            r1 = sd_send_cmd(dev, SD_ACMD41_OP_COND, 0x40000000u, 0x77u);
        } else {
            r1 = sd_send_cmd(dev, SD_CMD1_SEND_OP, 0u, 0xF9u);
        }
        if (r1 == 0x00u) {
            ready = true;
            break;
        }
        elib_delay_ms(5u);
    }

    if (!ready) {
        sd_cs_high(dev);
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    if (is_sd_v2) {
        r1 = sd_send_cmd(dev, SD_CMD58_READ_OCR, 0u, 0xFDu);
        if (r1 == 0x00u) {
            uint8_t ocr[4] = {
                sd_xfer_byte(0xFFu),
                sd_xfer_byte(0xFFu),
                sd_xfer_byte(0xFFu),
                sd_xfer_byte(0xFFu)
            };
            if ((ocr[0] & 0x40u) != 0u) {
                dev->sd_block_addr = true;
            }
        }
    }

    if (!dev->sd_block_addr) {
        (void)sd_send_cmd(dev, SD_CMD16_SET_BLKLEN, BLKDEV_SPI2_BLOCK_SIZE, 0x15u);
    }

    sd_cs_high(dev);

    if (dev->cfg.apb_clk_hz > 0u && dev->cfg.sd_fast_hz > 0u) {
        spi2_c3_set_clock(dev->cfg.apb_clk_hz, dev->cfg.sd_fast_hz);
    }
    return 0;
}

static uint32_t sd_phys_arg(const blkdev_spi2_t *dev, uint32_t phys_lba) {
    return dev->sd_block_addr ? phys_lba : (phys_lba * BLKDEV_SPI2_BLOCK_SIZE);
}

static int sd_read_single_block(blkdev_spi2_t *dev, uint32_t phys_lba, uint8_t *dst) {
    uint8_t r1 = sd_send_cmd(dev, SD_CMD17_READ_BLK, sd_phys_arg(dev, phys_lba), 0xFFu);
    if (r1 != 0x00u) {
        sd_cs_high(dev);
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    uint8_t token = 0xFFu;
    bool got_token = false;
    for (uint32_t i = 0u; i < 40000u; i++) {
        token = sd_xfer_byte(0xFFu);
        if (token == SD_DATA_TOKEN_READ) {
            got_token = true;
            break;
        }
        if (token != 0xFFu) {
            break;
        }
    }

    if (!got_token) {
        sd_cs_high(dev);
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    spi2_c3_transfer(0, dst, BLKDEV_SPI2_BLOCK_SIZE);
    (void)sd_xfer_byte(0xFFu); /* CRC byte 0 */
    (void)sd_xfer_byte(0xFFu); /* CRC byte 1 */
    sd_cs_high(dev);
    return 0;
}

static int sd_write_single_block(blkdev_spi2_t *dev, uint32_t phys_lba, const uint8_t *src) {
    uint8_t r1 = sd_send_cmd(dev, SD_CMD24_WRITE_BLK, sd_phys_arg(dev, phys_lba), 0xFFu);
    if (r1 != 0x00u) {
        sd_cs_high(dev);
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    (void)sd_xfer_byte(0xFFu);
    (void)sd_xfer_byte(SD_DATA_TOKEN_WRITE);
    spi2_c3_transfer(src, 0, BLKDEV_SPI2_BLOCK_SIZE);
    (void)sd_xfer_byte(0xFFu); /* dummy CRC */
    (void)sd_xfer_byte(0xFFu);

    uint8_t resp = sd_xfer_byte(0xFFu);
    if ((resp & 0x1Fu) != 0x05u) {
        sd_cs_high(dev);
        elib_set_errno(ELIB_EIO);
        return -1;
    }

    /* Wait while card pulls DO low during internal write */
    bool busy_done = false;
    for (uint32_t i = 0u; i < 200000u; i++) {
        if (sd_xfer_byte(0xFFu) == 0xFFu) {
            busy_done = true;
            break;
        }
    }

    sd_cs_high(dev);
    if (!busy_done) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    return 0;
}

/* --- Public block device API --- */

int blkdev_spi2_init(blkdev_spi2_t *dev, const blkdev_spi2_cfg_t *cfg) {
    if (!dev || !cfg || cfg->block_count == 0u) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    elib_memset(dev, 0, sizeof(*dev));
    dev->cfg = *cfg;

    if (dev->cfg.cs_pin != PIN_MUX_C3_NONE) {
        gpio_c3_config((uint32_t)dev->cfg.cs_pin, GPIO_MODE_OUTPUT, GPIO_PULL_NONE);
        gpio_c3_write((uint32_t)dev->cfg.cs_pin, true);
    }

    if (dev->cfg.kind == BLKDEV_SPI2_KIND_FLASH) {
        if (flash_read_jedec(dev) != 0) {
            return -1;
        }
        dev->initialized = true;
        return 0;
    }

    if (dev->cfg.kind == BLKDEV_SPI2_KIND_SD) {
        if (sd_init(dev) != 0) {
            return -1;
        }
        dev->initialized = true;
        return 0;
    }

    elib_set_errno(ELIB_EINVAL);
    return -1;
}

static int check_range(const blkdev_spi2_t *dev, uint32_t lba, uint32_t count) {
    if (!dev || !dev->initialized || count == 0u) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    if (lba >= dev->cfg.block_count || count > (dev->cfg.block_count - lba)) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    return 0;
}

int blkdev_spi2_read_blocks(blkdev_spi2_t *dev, uint32_t lba, uint32_t count, uint8_t *dst) {
    if (!dst || check_range(dev, lba, count) != 0) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    for (uint32_t i = 0u; i < count; i++) {
        uint32_t phys_lba = dev->cfg.base_lba + lba + i;
        uint8_t *block_dst = dst + (i * BLKDEV_SPI2_BLOCK_SIZE);

        if (dev->cfg.kind == BLKDEV_SPI2_KIND_FLASH) {
            if (flash_read_bytes(dev, phys_lba * BLKDEV_SPI2_BLOCK_SIZE,
                                 block_dst, BLKDEV_SPI2_BLOCK_SIZE) != 0) {
                return -1;
            }
        } else {
            if (sd_read_single_block(dev, phys_lba, block_dst) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

int blkdev_spi2_write_blocks(blkdev_spi2_t *dev, uint32_t lba, uint32_t count, const uint8_t *src) {
    if (!src || check_range(dev, lba, count) != 0) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    for (uint32_t i = 0u; i < count; i++) {
        uint32_t phys_lba = dev->cfg.base_lba + lba + i;
        const uint8_t *block_src = src + (i * BLKDEV_SPI2_BLOCK_SIZE);

        if (dev->cfg.kind == BLKDEV_SPI2_KIND_FLASH) {
            if (flash_write_512_block(dev, phys_lba, block_src) != 0) {
                return -1;
            }
        } else {
            if (sd_write_single_block(dev, phys_lba, block_src) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

int blkdev_spi2_erase_blocks(blkdev_spi2_t *dev, uint32_t lba, uint32_t count) {
    if (check_range(dev, lba, count) != 0) {
        return -1;
    }

    if (dev->cfg.kind == BLKDEV_SPI2_KIND_FLASH) {
        uint32_t start_phys = dev->cfg.base_lba + lba;
        uint32_t end_phys   = start_phys + count;
        uint32_t sec_blocks = BLKDEV_SPI2_FLASH_SECTOR_SZ / BLKDEV_SPI2_BLOCK_SIZE;
        uint32_t sec_lba    = start_phys & ~(sec_blocks - 1u);

        while (sec_lba < end_phys) {
            if (flash_erase_4k(dev, sec_lba * BLKDEV_SPI2_BLOCK_SIZE) != 0) {
                return -1;
            }
            sec_lba += sec_blocks;
        }
        return 0;
    }

    /* SD erase: zero-fill blocks if CMD32/33/38 timing is not needed */
    uint8_t zeros[BLKDEV_SPI2_BLOCK_SIZE];
    elib_memset(zeros, 0, sizeof(zeros));
    return blkdev_spi2_write_blocks(dev, lba, count, zeros);
}

int blkdev_spi2_sync(blkdev_spi2_t *dev) {
    if (!dev || !dev->initialized) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    if (dev->cfg.kind == BLKDEV_SPI2_KIND_FLASH) {
        return flash_wait_wip_clear(dev, 400u);
    }
    sd_cs_low(dev);
    bool ok = (sd_xfer_byte(0xFFu) == 0xFFu);
    sd_cs_high(dev);
    if (!ok) {
        elib_set_errno(ELIB_EIO);
        return -1;
    }
    return 0;
}

/* --- POSIX FD integration via elib_fd_alloc --- */

static elib_ssize_t spi2_fd_read(void *ctx, void *buf, size_t count) {
    blkdev_spi2_fd_ctx_t *h = (blkdev_spi2_fd_ctx_t *)ctx;
    uint8_t *out = (uint8_t *)buf;
    uint8_t blk[BLKDEV_SPI2_BLOCK_SIZE];
    size_t total = 0u;

    if (!h || !h->dev || !buf) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    while (total < count) {
        if (h->cursor_lba >= h->dev->cfg.block_count) {
            break;
        }
        if (h->cursor_offset == 0u && (count - total) >= BLKDEV_SPI2_BLOCK_SIZE) {
            uint32_t avail_blks = h->dev->cfg.block_count - h->cursor_lba;
            uint32_t want_blks  = (uint32_t)((count - total) / BLKDEV_SPI2_BLOCK_SIZE);
            uint32_t n_blks     = (want_blks < avail_blks) ? want_blks : avail_blks;
            if (blkdev_spi2_read_blocks(h->dev, h->cursor_lba, n_blks, out + total) != 0) {
                return (total > 0u) ? (elib_ssize_t)total : -1;
            }
            total += (size_t)n_blks * BLKDEV_SPI2_BLOCK_SIZE;
            h->cursor_lba += n_blks;
        } else {
            if (blkdev_spi2_read_blocks(h->dev, h->cursor_lba, 1u, blk) != 0) {
                return (total > 0u) ? (elib_ssize_t)total : -1;
            }
            size_t space = BLKDEV_SPI2_BLOCK_SIZE - h->cursor_offset;
            size_t chunk = (count - total < space) ? (count - total) : space;
            elib_memcpy(out + total, blk + h->cursor_offset, chunk);
            total += chunk;
            h->cursor_offset += (uint32_t)chunk;
            if (h->cursor_offset >= BLKDEV_SPI2_BLOCK_SIZE) {
                h->cursor_offset = 0u;
                h->cursor_lba++;
            }
        }
    }
    return (elib_ssize_t)total;
}

static elib_ssize_t spi2_fd_write(void *ctx, const void *buf, size_t count) {
    blkdev_spi2_fd_ctx_t *h = (blkdev_spi2_fd_ctx_t *)ctx;
    const uint8_t *in = (const uint8_t *)buf;
    uint8_t blk[BLKDEV_SPI2_BLOCK_SIZE];
    size_t total = 0u;

    if (!h || !h->dev || !buf) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    while (total < count) {
        if (h->cursor_lba >= h->dev->cfg.block_count) {
            elib_set_errno(ELIB_ENOSPC);
            return (total > 0u) ? (elib_ssize_t)total : -1;
        }
        if (h->cursor_offset == 0u && (count - total) >= BLKDEV_SPI2_BLOCK_SIZE) {
            uint32_t avail_blks = h->dev->cfg.block_count - h->cursor_lba;
            uint32_t want_blks  = (uint32_t)((count - total) / BLKDEV_SPI2_BLOCK_SIZE);
            uint32_t n_blks     = (want_blks < avail_blks) ? want_blks : avail_blks;
            if (blkdev_spi2_write_blocks(h->dev, h->cursor_lba, n_blks, in + total) != 0) {
                return (total > 0u) ? (elib_ssize_t)total : -1;
            }
            total += (size_t)n_blks * BLKDEV_SPI2_BLOCK_SIZE;
            h->cursor_lba += n_blks;
        } else {
            if (blkdev_spi2_read_blocks(h->dev, h->cursor_lba, 1u, blk) != 0) {
                return (total > 0u) ? (elib_ssize_t)total : -1;
            }
            size_t space = BLKDEV_SPI2_BLOCK_SIZE - h->cursor_offset;
            size_t chunk = (count - total < space) ? (count - total) : space;
            elib_memcpy(blk + h->cursor_offset, in + total, chunk);
            if (blkdev_spi2_write_blocks(h->dev, h->cursor_lba, 1u, blk) != 0) {
                return (total > 0u) ? (elib_ssize_t)total : -1;
            }
            total += chunk;
            h->cursor_offset += (uint32_t)chunk;
            if (h->cursor_offset >= BLKDEV_SPI2_BLOCK_SIZE) {
                h->cursor_offset = 0u;
                h->cursor_lba++;
            }
        }
    }
    return (elib_ssize_t)total;
}

static elib_off_t spi2_fd_lseek(void *ctx, elib_off_t offset, int whence) {
    blkdev_spi2_fd_ctx_t *h = (blkdev_spi2_fd_ctx_t *)ctx;
    int64_t total_bytes;
    int64_t base;
    int64_t target;

    if (!h || !h->dev) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }

    total_bytes = (int64_t)h->dev->cfg.block_count * (int64_t)BLKDEV_SPI2_BLOCK_SIZE;
    base = (int64_t)h->cursor_lba * (int64_t)BLKDEV_SPI2_BLOCK_SIZE + (int64_t)h->cursor_offset;

    if (whence == ELIB_SEEK_SET) {
        target = (int64_t)offset;
    } else if (whence == ELIB_SEEK_CUR) {
        target = base + (int64_t)offset;
    } else if (whence == ELIB_SEEK_END) {
        target = total_bytes + (int64_t)offset;
    } else {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    if (target < 0 || target > total_bytes) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    h->cursor_lba    = (uint32_t)((uint64_t)target / BLKDEV_SPI2_BLOCK_SIZE);
    h->cursor_offset = (uint32_t)((uint64_t)target % BLKDEV_SPI2_BLOCK_SIZE);
    return (elib_off_t)target;
}

static int spi2_fd_close(void *ctx) {
    blkdev_spi2_fd_ctx_t *h = (blkdev_spi2_fd_ctx_t *)ctx;
    if (!h) {
        return 0;
    }
    return blkdev_spi2_sync(h->dev);
}

static int spi2_fd_flush(void *ctx) {
    blkdev_spi2_fd_ctx_t *h = (blkdev_spi2_fd_ctx_t *)ctx;
    if (!h) {
        elib_set_errno(ELIB_EBADF);
        return -1;
    }
    return blkdev_spi2_sync(h->dev);
}

static const elib_file_ops_t g_spi2_blk_ops = {
    .read  = spi2_fd_read,
    .write = spi2_fd_write,
    .lseek = spi2_fd_lseek,
    .close = spi2_fd_close,
    .flush = spi2_fd_flush
};

int blkdev_spi2_open_fd(blkdev_spi2_t *dev, blkdev_spi2_fd_ctx_t *fd_ctx, uint32_t open_flags) {
    if (!dev || !dev->initialized || !fd_ctx) {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }
    fd_ctx->dev           = dev;
    fd_ctx->cursor_lba    = 0u;
    fd_ctx->cursor_offset = 0u;
    return elib_fd_alloc(&g_spi2_blk_ops, fd_ctx, open_flags);
}
