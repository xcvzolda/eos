#include "elib.h"
#include "blkdev_spi2.h"
#include "rawfs_c3.h"
#include "netstack_c3.h"
#include "sh_c3.h"

#define C3_CPU_CLK_HZ 80000000u
#define C3_UART_BAUD   115200u
#define C3_SPI_CS_PIN  10u

static blkdev_spi2_t g_blk;
static rawfs_c3_t    g_fs;
static sh_c3_state_t g_sh;

int main(void) {
    elib_sys_init(C3_CPU_CLK_HZ, C3_UART_BAUD);

    c3_spi2_pins_t spi_pins = {
        .sclk_pin     = 6u,
        .mosi_pin     = 7u,
        .miso_pin     = 2u,
        .cs0_pin      = PIN_MUX_C3_NONE,
        .pull_up_miso = true
    };
    pin_mux_c3_config_spi2(&spi_pins);

    spi2_c3_config_t spi_cfg = {
        .apb_clk_hz = C3_CPU_CLK_HZ,
        .sclk_hz    = 4000000u,
        .mode       = SPI2_MODE_0,
        .lsb_first  = false
    };
    spi2_c3_init(&spi_cfg);

    blkdev_spi2_cfg_t blk_cfg = {
        .kind          = BLKDEV_SPI2_KIND_FLASH,
        .cs_pin        = C3_SPI_CS_PIN,
        .base_lba      = 0u,
        .block_count   = 256u, /* 128 KB rawfs region */
        .apb_clk_hz    = C3_CPU_CLK_HZ,
        .sd_fast_hz    = 10000000u,
        .flash_sec_buf = 0
    };

    if (blkdev_spi2_init(&g_blk, &blk_cfg) == 0) {
        if (rawfs_c3_mount(&g_fs, &g_blk) != 0) {
            elib_puts("Formatting fresh rawfs partition...\n");
            if (rawfs_c3_format(&g_blk, 64u) == 0) {
                (void)rawfs_c3_mount(&g_fs, &g_blk);
            }
        }
    }

    const uint8_t mac[6] = { 0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u };
    netstack_c3_init(mac, 0);

    sh_c3_init(&g_sh, &g_fs);
    sh_c3_run(&g_sh);
    return 0;
}
