#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "openespc3/spi2_c3.h"

#define EOS_SD_SECTOR_SIZE        512u
#define EOS_SD_INIT_RETRIES       200u
#define EOS_SD_RESP_RETRIES       64u
#define EOS_SD_DATA_RETRIES       65536u
#define EOS_SD_DUMMY_BYTE         0xFFu

/* SD SPI command indices */
#define CMD0_GO_IDLE_STATE        0u
#define CMD8_SEND_IF_COND         8u
#define CMD9_SEND_CSD             9u
#define CMD10_SEND_CID            10u
#define CMD16_SET_BLOCKLEN        16u
#define CMD17_READ_SINGLE_BLOCK   17u
#define CMD24_WRITE_SINGLE_BLOCK  24u
#define CMD55_APP_CMD             55u
#define CMD58_READ_OCR            58u
#define ACMD41_SD_SEND_OP_COND    41u

/* R1 response flags */
#define R1_IN_IDLE_STATE          0x01u
#define R1_ILLEGAL_CMD            0x04u

/* Data tokens */
#define TOKEN_DATA_START_SINGLE   0xFEu
#define TOKEN_DATA_ACCEPT_MASK    0x1Fu
#define TOKEN_DATA_ACCEPTED       0x05u

typedef struct {
    uint32_t apb_clk_hz;
    uint32_t init_clk_hz;
    uint32_t oper_clk_hz;
    bool     sdhc;
    bool     initialized;
} eos_sd_state_t;

typedef struct {
    uint32_t       sector_size;
    uint32_t       sector_count;
    eos_sd_state_t cfg;
} eos_blkdev_t;

static uint8_t sd_xfer_byte(uint8_t tx) {
    uint8_t rx = EOS_SD_DUMMY_BYTE;
    (void)spi2_c3_transfer(&tx, &rx, 1u);
    return rx;
}

static void sd_clock_idle(size_t clocks) {
    for (size_t i = 0u; i < clocks; i++) {
        (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);
    }
}

static uint8_t sd_send_cmd(uint8_t cmd, uint32_t arg, uint8_t crc) {
    sd_clock_idle(2u);

    uint8_t frame[6];
    frame[0] = (uint8_t)(0x40u | (cmd & 0x3Fu));
    frame[1] = (uint8_t)((arg >> 24) & 0xFFu);
    frame[2] = (uint8_t)((arg >> 16) & 0xFFu);
    frame[3] = (uint8_t)((arg >> 8) & 0xFFu);
    frame[4] = (uint8_t)(arg & 0xFFu);
    frame[5] = crc;

    for (size_t i = 0u; i < sizeof(frame); i++) {
        (void)sd_xfer_byte(frame[i]);
    }

    uint8_t r1 = 0xFFu;
    for (uint32_t i = 0u; i < EOS_SD_RESP_RETRIES; i++) {
        r1 = sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        if ((r1 & 0x80u) == 0u) {
            break;
        }
    }
    return r1;
}

static uint8_t sd_send_acmd(uint8_t acmd, uint32_t arg, uint8_t crc) {
    uint8_t r1 = sd_send_cmd(CMD55_APP_CMD, 0u, 0x65u);
    if (r1 > 1u) {
        return r1;
    }
    return sd_send_cmd(acmd, arg, crc);
}

static bool sd_wait_data_token(uint8_t expected_token) {
    for (uint32_t i = 0u; i < EOS_SD_DATA_RETRIES; i++) {
        uint8_t b = sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        if (b != EOS_SD_DUMMY_BYTE) {
            return (b == expected_token);
        }
    }
    return false;
}

static uint32_t sd_parse_csd_sectors(const uint8_t csd[16]) {
    uint8_t csd_struct = (uint8_t)((csd[0] >> 6) & 0x03u);

    if (csd_struct == 1u) {
        /* CSD v2.0 (SDHC / SDXC): capacity = (C_SIZE + 1) * 512 KiB = (C_SIZE + 1) * 1024 sectors */
        uint32_t c_size = (((uint32_t)csd[7] & 0x3Fu) << 16)
                        | ((uint32_t)csd[8] << 8)
                        | (uint32_t)csd[9];
        return (c_size + 1u) * 1024u;
    }

    /* CSD v1.0 (SDSC) */
    uint32_t read_bl_len = (uint32_t)(csd[5] & 0x0Fu);
    uint32_t c_size = (((uint32_t)csd[6] & 0x03u) << 10)
                    | ((uint32_t)csd[7] << 2)
                    | (((uint32_t)csd[8] >> 6) & 0x03u);
    uint32_t c_size_mult = (uint32_t)(((csd[9] & 0x03u) << 1) | ((csd[10] >> 7) & 0x01u));
    uint32_t block_len = 1u << read_bl_len;
    uint32_t mult = 1u << (c_size_mult + 2u);
    uint64_t total_bytes = (uint64_t)(c_size + 1u) * (uint64_t)mult * (uint64_t)block_len;
    return (uint32_t)(total_bytes / EOS_SD_SECTOR_SIZE);
}

int eos_blkdev_init(eos_blkdev_t *dev, uint32_t apb_clk_hz, uint32_t oper_clk_hz) {
    if (dev == NULL) {
        return -1;
    }

    dev->sector_size = EOS_SD_SECTOR_SIZE;
    dev->sector_count = 0u;
    dev->cfg.apb_clk_hz = (apb_clk_hz != 0u) ? apb_clk_hz : 80000000u;
    dev->cfg.init_clk_hz = 400000u;
    dev->cfg.oper_clk_hz = (oper_clk_hz != 0u) ? oper_clk_hz : 10000000u;
    dev->cfg.sdhc = false;
    dev->cfg.initialized = false;

    spi2_c3_config_t spi_cfg = {
        .apb_clk_hz = dev->cfg.apb_clk_hz,
        .sclk_hz = dev->cfg.init_clk_hz,
        .mode = SPI2_MODE_0,
        .lsb_first = false
    };
    spi2_c3_init(&spi_cfg);
    spi2_c3_set_clock_div(dev->cfg.apb_clk_hz, 400000u);

    /* At least 74 clock cycles with DI/MOSI high before CMD0 */
    sd_clock_idle(12u);

    uint8_t r1 = 0xFFu;
    for (uint32_t attempt = 0u; attempt < EOS_SD_INIT_RETRIES; attempt++) {
        r1 = sd_send_cmd(CMD0_GO_IDLE_STATE, 0u, 0x95u);
        if (r1 == R1_IN_IDLE_STATE) {
            break;
        }
    }
    if (r1 != R1_IN_IDLE_STATE) {
        return -2;
    }

    bool v2 = false;
    r1 = sd_send_cmd(CMD8_SEND_IF_COND, 0x000001AAu, 0x87u);
    if ((r1 & R1_ILLEGAL_CMD) == 0u) {
        uint8_t r7[4];
        for (size_t i = 0u; i < 4u; i++) {
            r7[i] = sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        }
        if (r7[3] == 0xAAu) {
            v2 = true;
        }
    }

    uint32_t acmd41_arg = v2 ? 0x40000000u : 0x00000000u;
    bool ready = false;
    for (uint32_t i = 0u; i < EOS_SD_INIT_RETRIES * 10u; i++) {
        r1 = sd_send_acmd(ACMD41_SD_SEND_OP_COND, acmd41_arg, 0xFFu);
        if (r1 == 0x00u) {
            ready = true;
            break;
        }
        if ((r1 & ~R1_IN_IDLE_STATE) != 0u) {
            return -3;
        }
        sd_clock_idle(4u);
    }
    if (!ready) {
        return -4;
    }

    if (v2) {
        r1 = sd_send_cmd(CMD58_READ_OCR, 0u, 0xFDu);
        if (r1 != 0x00u) {
            return -5;
        }
        uint8_t ocr[4];
        for (size_t i = 0u; i < 4u; i++) {
            ocr[i] = sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        }
        dev->cfg.sdhc = ((ocr[0] & 0x40u) != 0u);
    }

    if (!dev->cfg.sdhc) {
        r1 = sd_send_cmd(CMD16_SET_BLOCKLEN, EOS_SD_SECTOR_SIZE, 0xFFu);
        if (r1 != 0x00u) {
            return -6;
        }
    }

    r1 = sd_send_cmd(CMD9_SEND_CSD, 0u, 0xFFu);
    if (r1 != 0x00u || !sd_wait_data_token(TOKEN_DATA_START_SINGLE)) {
        return -7;
    }
    uint8_t csd[16];
    for (size_t i = 0u; i < sizeof(csd); i++) {
        csd[i] = sd_xfer_byte(EOS_SD_DUMMY_BYTE);
    }
    /* Discard 2-byte CRC */
    (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);
    (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);

    dev->sector_count = sd_parse_csd_sectors(csd);
    spi2_c3_set_clock_div(dev->cfg.apb_clk_hz, dev->cfg.oper_clk_hz);
    sd_clock_idle(4u);

    dev->cfg.initialized = true;
    return 0;
}

int eos_blkdev_read_blocks(eos_blkdev_t *dev, uint32_t lba, uint32_t count, uint8_t *buf) {
    if (dev == NULL || buf == NULL || !dev->cfg.initialized || count == 0u) {
        return -1;
    }
    if ((uint64_t)lba + (uint64_t)count > (uint64_t)dev->sector_count) {
        return -2;
    }

    for (uint32_t b = 0u; b < count; b++) {
        uint32_t sector = lba + b;
        uint32_t addr = dev->cfg.sdhc ? sector : (sector * EOS_SD_SECTOR_SIZE);
        uint8_t *dst = buf + ((size_t)b * EOS_SD_SECTOR_SIZE);

        uint8_t r1 = sd_send_cmd(CMD17_READ_SINGLE_BLOCK, addr, 0xFFu);
        if (r1 != 0x00u || !sd_wait_data_token(TOKEN_DATA_START_SINGLE)) {
            return -3;
        }

        int rc = spi2_c3_read(dst, EOS_SD_SECTOR_SIZE);
        if (rc != (int)EOS_SD_SECTOR_SIZE) {
            return -4;
        }

        /* Discard 2-byte CRC + 1 turnaround byte */
        (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);
    }

    return 0;
}

int eos_blkdev_write_blocks(eos_blkdev_t *dev, uint32_t lba, uint32_t count, const uint8_t *buf) {
    if (dev == NULL || buf == NULL || !dev->cfg.initialized || count == 0u) {
        return -1;
    }
    if ((uint64_t)lba + (uint64_t)count > (uint64_t)dev->sector_count) {
        return -2;
    }

    for (uint32_t b = 0u; b < count; b++) {
        uint32_t sector = lba + b;
        uint32_t addr = dev->cfg.sdhc ? sector : (sector * EOS_SD_SECTOR_SIZE);
        const uint8_t *src = buf + ((size_t)b * EOS_SD_SECTOR_SIZE);

        uint8_t r1 = sd_send_cmd(CMD24_WRITE_SINGLE_BLOCK, addr, 0xFFu);
        if (r1 != 0x00u) {
            return -3;
        }

        (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        (void)sd_xfer_byte(TOKEN_DATA_START_SINGLE);

        int rc = spi2_c3_write(src, EOS_SD_SECTOR_SIZE);
        if (rc != (int)EOS_SD_SECTOR_SIZE) {
            return -4;
        }

        /* Dummy 16-bit CRC */
        (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        (void)sd_xfer_byte(EOS_SD_DUMMY_BYTE);

        uint8_t resp = sd_xfer_byte(EOS_SD_DUMMY_BYTE);
        if ((resp & TOKEN_DATA_ACCEPT_MASK) != TOKEN_DATA_ACCEPTED) {
            return -5;
        }

        /* Wait while card holds DO low (busy) */
        for (uint32_t i = 0u; i < EOS_SD_DATA_RETRIES * 16u; i++) {
            if (sd_xfer_byte(EOS_SD_DUMMY_BYTE) != 0x00u) {
                break;
            }
        }
    }

    return 0;
}
