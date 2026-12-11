#ifndef SPI2_C3_H
#define SPI2_C3_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef enum {
    SPI2_MODE_0 = 0, /* CPOL = 0, CPHA = 0 */
    SPI2_MODE_1 = 1, /* CPOL = 0, CPHA = 1 */
    SPI2_MODE_2 = 2, /* CPOL = 1, CPHA = 0 */
    SPI2_MODE_3 = 3  /* CPOL = 1, CPHA = 1 */
} spi2_c3_mode_t;

typedef struct {
    uint32_t apb_clk_hz;   /* Source clock in Hz (e.g., 80000000) */
    uint32_t sclk_hz;      /* Desired SCK frequency in Hz */
    spi2_c3_mode_t mode;   /* CPOL / CPHA mode 0..3 */
    bool lsb_first;        /* false = MSB first (standard), true = LSB first */
} spi2_c3_config_t;

void spi2_c3_init(const spi2_c3_config_t *cfg);
void spi2_c3_set_mode(spi2_c3_mode_t mode);
void spi2_c3_set_clock_div(uint32_t apb_clk_hz, uint32_t sclk_hz);

/* Full-duplex / half-duplex buffer transfer (up to 64 bytes per FIFO chunk) */
int spi2_c3_transfer(const uint8_t *tx_buf, uint8_t *rx_buf, size_t len);
int spi2_c3_write(const uint8_t *tx_buf, size_t len);
int spi2_c3_read(uint8_t *rx_buf, size_t len);

#endif
