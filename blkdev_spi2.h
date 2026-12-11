#ifndef BLKDEV_SPI2_H
#define BLKDEV_SPI2_H

#include "elib.h"

#define BLKDEV_SPI2_BLOCK_SIZE      512u
#define BLKDEV_SPI2_FLASH_SECTOR_SZ 4096u
#define BLKDEV_SPI2_FLASH_PAGE_SZ   256u

typedef enum blkdev_spi2_kind {
    BLKDEV_SPI2_KIND_FLASH = 1,
    BLKDEV_SPI2_KIND_SD    = 2
} blkdev_spi2_kind_t;

typedef struct blkdev_spi2_cfg {
    blkdev_spi2_kind_t kind;
    uint8_t            cs_pin;
    uint32_t           base_lba;       /* Partition start LBA (512B units) */
    uint32_t           block_count;    /* Total 512B blocks exposed */
    uint32_t           apb_clk_hz;     /* Needed if SD init lowers/raises clock */
    uint32_t           sd_fast_hz;     /* e.g. 10000000u or 20000000u */
    uint8_t           *flash_sec_buf;  /* Optional 4096B scratch buffer for NOR flash */
} blkdev_spi2_cfg_t;

typedef struct blkdev_spi2 {
    blkdev_spi2_cfg_t cfg;
    bool              initialized;
    bool              sd_block_addr;  /* true = SDHC/SDXC (LBA), false = SDSC (byte addr) */
    uint8_t           jedec_id[3];
    uint8_t           static_sec_buf[BLKDEV_SPI2_FLASH_SECTOR_SZ];
} blkdev_spi2_t;

typedef struct blkdev_spi2_fd_ctx {
    blkdev_spi2_t *dev;
    uint32_t       cursor_lba;
    uint32_t       cursor_offset;  /* Byte offset within current 512B block */
} blkdev_spi2_fd_ctx_t;

int blkdev_spi2_init(blkdev_spi2_t *dev, const blkdev_spi2_cfg_t *cfg);
int blkdev_spi2_read_blocks(blkdev_spi2_t *dev, uint32_t lba, uint32_t count, uint8_t *dst);
int blkdev_spi2_write_blocks(blkdev_spi2_t *dev, uint32_t lba, uint32_t count, const uint8_t *src);
int blkdev_spi2_erase_blocks(blkdev_spi2_t *dev, uint32_t lba, uint32_t count);
int blkdev_spi2_sync(blkdev_spi2_t *dev);

/* Registers a block device handle into elib's POSIX-style FD table (returns fd >= 3 or -1) */
int blkdev_spi2_open_fd(blkdev_spi2_t *dev, blkdev_spi2_fd_ctx_t *fd_ctx, uint32_t open_flags);

#endif /* BLKDEV_SPI2_H */
