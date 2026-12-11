#ifndef I2C0_C3_H
#define I2C0_C3_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef enum {
    I2C0_OK           =  0,
    I2C0_ERR_ARG      = -1,
    I2C0_ERR_NACK     = -2,
    I2C0_ERR_TIMEOUT  = -3,
    I2C0_ERR_BUF_SIZE = -4
} i2c0_status_t;

typedef struct {
    uint32_t src_clk_hz;  /* Source clock driving I2C (e.g., 40000000 XTAL or 80000000 APB) */
    uint32_t scl_hz;      /* Target SCL clock in Hz (<= 400000) */
    uint32_t timeout_sp;  /* Bus timeout in clock cycles / stretch window */
} i2c0_c3_config_t;

void i2c0_c3_set_timing(uint32_t src_clk_hz, uint32_t scl_hz);
void i2c0_c3_init(const i2c0_c3_config_t *cfg);

/* Master transactions (7-bit slave address without R/W bit) */
int i2c0_c3_write(uint8_t addr7, const uint8_t *tx_buf, size_t len, uint32_t spin_limit);
int i2c0_c3_read(uint8_t addr7, uint8_t *rx_buf, size_t len, uint32_t spin_limit);
int i2c0_c3_write_read(uint8_t addr7,
                       const uint8_t *tx_buf, size_t tx_len,
                       uint8_t *rx_buf, size_t rx_len,
                       uint32_t spin_limit);

#endif
