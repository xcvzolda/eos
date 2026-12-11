#include "i2c0_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define I2C0_BASE_ADDR            0x60013000u

#define I2C0_SCL_LOW_PERIOD_REG  REG32(I2C0_BASE_ADDR + 0x0000u)
#define I2C0_CTR_REG              REG32(I2C0_BASE_ADDR + 0x0004u)
#define I2C0_SR_REG               REG32(I2C0_BASE_ADDR + 0x0008u)
#define I2C0_TO_REG               REG32(I2C0_BASE_ADDR + 0x000Cu)
#define I2C0_DATA_REG             REG32(I2C0_BASE_ADDR + 0x001Cu)
#define I2C0_SCL_HIGH_PERIOD_REG  REG32(I2C0_BASE_ADDR + 0x0038u)
#define I2C0_SCL_START_HOLD_REG   REG32(I2C0_BASE_ADDR + 0x0040u)
#define I2C0_SCL_RSTART_SETUP_REG REG32(I2C0_BASE_ADDR + 0x0044u)
#define I2C0_SCL_STOP_HOLD_REG    REG32(I2C0_BASE_ADDR + 0x0048u)
#define I2C0_SCL_STOP_SETUP_REG   REG32(I2C0_BASE_ADDR + 0x004Cu)
#define I2C0_SDA_HOLD_REG         REG32(I2C0_BASE_ADDR + 0x0030u)
#define I2C0_SDA_SAMPLE_REG       REG32(I2C0_BASE_ADDR + 0x0034u)
#define I2C0_COMD_REG(idx)        REG32(I2C0_BASE_ADDR + 0x0058u + (4u * (idx)))

/* CTR_REG bit fields (confirm exact bit indices in ESP32-C3 TRM) */
#define I2C_CTR_SDA_FORCE_OD      (1u << 0)   /* Open-drain SDA output */
#define I2C_CTR_SCL_FORCE_OD      (1u << 1)   /* Open-drain SCL output */
#define I2C_CTR_MS_MODE           (1u << 4)   /* 1 = Master mode, 0 = Slave */
#define I2C_CTR_TRANS_START       (1u << 5)   /* Trigger command queue execution */
#define I2C_CTR_TX_LSB_FIRST      (1u << 6)   /* 0 = MSB first */
#define I2C_CTR_RX_LSB_FIRST      (1u << 7)   /* 0 = MSB first */
#define I2C_CTR_CLK_EN            (1u << 8)   /* Enable I2C clock gate */

/* SR_REG status bits (confirm exact bit indices in ESP32-C3 TRM) */
#define I2C_SR_BUS_BUSY           (1u << 4)
#define I2C_SR_ARB_LOST           (1u << 3)
#define I2C_SR_TIME_OUT           (1u << 7)

/* Command opcode values for I2C_COMD_REG(0..7) */
#define I2C_CMD_OP_RSTART         0u          /* START / repeated START */
#define I2C_CMD_OP_WRITE          1u          /* Write N bytes from FIFO */
#define I2C_CMD_OP_READ           2u          /* Read N bytes into FIFO */
#define I2C_CMD_OP_STOP           3u          /* STOP condition */

#define I2C_COMD_DONE_BIT         (1u << 31)  /* Hardware clears/sets on completion */
#define I2C_COMD_ACK_EXP_BIT      (1u << 8)   /* Expected ACK bit from slave (0 = ACK) */
#define I2C_COMD_ACK_EN_BIT       (1u << 7)   /* Check slave ACK on write */
#define I2C_COMD_ACK_VAL_BIT      (1u << 3)   /* Master sends 0=ACK, 1=NACK on read */

#define I2C_FIFO_BYTES            32u
#define I2C_MAX_CMDS              8u

static uint32_t encode_cmd(uint8_t op_code,
                           uint8_t byte_num,
                           bool ack_en,
                           bool ack_exp,
                           bool ack_val_nack) {
    uint32_t cmd = ((uint32_t)(op_code & 0x7u) << 11);
    if (ack_exp) {
        cmd |= I2C_COMD_ACK_EXP_BIT;
    }
    if (ack_en) {
        cmd |= I2C_COMD_ACK_EN_BIT;
    }
    if (ack_val_nack) {
        cmd |= I2C_COMD_ACK_VAL_BIT;
    }
    cmd |= ((uint32_t)byte_num & 0xFFu);
    return cmd;
}

static void clear_cmd_queue(void) {
    for (uint32_t i = 0u; i < I2C_MAX_CMDS; i++) {
        I2C0_COMD_REG(i) = 0u;
    }
}

void i2c0_c3_set_timing(uint32_t src_clk_hz, uint32_t scl_hz) {
    uint32_t clk = (src_clk_hz != 0u) ? src_clk_hz : 40000000u;
    uint32_t freq = (scl_hz != 0u) ? scl_hz : 100000u;
    if (freq > 400000u) {
        freq = 400000u;
    }

    uint32_t half_period = clk / (2u * freq);
    if (half_period < 2u) {
        half_period = 2u;
    }

    /* Configure SCL high/low periods and setup/hold windows in source clock cycles */
    I2C0_SCL_LOW_PERIOD_REG  = half_period & 0x3FFFu;
    I2C0_SCL_HIGH_PERIOD_REG = half_period & 0x3FFFu;

    uint32_t edge_cycles = half_period / 2u;
    if (edge_cycles < 2u) {
        edge_cycles = 2u;
    }

    I2C0_SCL_START_HOLD_REG   = edge_cycles & 0x3FFu;
    I2C0_SCL_RSTART_SETUP_REG = edge_cycles & 0x3FFu;
    I2C0_SCL_STOP_HOLD_REG    = edge_cycles & 0x3FFu;
    I2C0_SCL_STOP_SETUP_REG   = edge_cycles & 0x3FFu;
    I2C0_SDA_HOLD_REG         = (edge_cycles / 2u) & 0x3FFu;
    I2C0_SDA_SAMPLE_REG       = (edge_cycles / 2u) & 0x3FFu;
}

void i2c0_c3_init(const i2c0_c3_config_t *cfg) {
    uint32_t clk = (cfg != 0 && cfg->src_clk_hz != 0u) ? cfg->src_clk_hz : 40000000u;
    uint32_t scl = (cfg != 0 && cfg->scl_hz != 0u) ? cfg->scl_hz : 100000u;
    uint32_t to  = (cfg != 0 && cfg->timeout_sp != 0u) ? cfg->timeout_sp : 0x1FFFFu;

    uint32_t ctr = I2C0_CTR_REG;
    ctr &= ~(I2C_CTR_TX_LSB_FIRST | I2C_CTR_RX_LSB_FIRST);
    ctr |= (I2C_CTR_CLK_EN | I2C_CTR_MS_MODE | I2C_CTR_SDA_FORCE_OD | I2C_CTR_SCL_FORCE_OD);
    I2C0_CTR_REG = ctr;

    I2C0_TO_REG = to;
    i2c0_c3_set_timing(clk, scl);
    clear_cmd_queue();
}

static int run_cmd_queue(uint32_t cmd_count, uint32_t spin_limit) {
    if (cmd_count == 0u || cmd_count > I2C_MAX_CMDS) {
        return I2C0_ERR_ARG;
    }

    uint32_t limit = (spin_limit != 0u) ? spin_limit : 1000000u;

    /* Arm execution */
    I2C0_CTR_REG |= I2C_CTR_TRANS_START;

    for (uint32_t spin = 0u; spin < limit; spin++) {
        uint32_t last_cmd = I2C0_COMD_REG(cmd_count - 1u);
        if ((last_cmd & I2C_COMD_DONE_BIT) != 0u) {
            uint32_t sr = I2C0_SR_REG;
            if ((sr & I2C_SR_TIME_OUT) != 0u) {
                return I2C0_ERR_TIMEOUT;
            }
            if ((sr & I2C_SR_ARB_LOST) != 0u) {
                return I2C0_ERR_NACK;
            }
            return I2C0_OK;
        }
        __asm__ volatile ("nop");
    }

    return I2C0_ERR_TIMEOUT;
}

int i2c0_c3_write(uint8_t addr7, const uint8_t *tx_buf, size_t len, uint32_t spin_limit) {
    if (addr7 > 0x7Fu || (len > 0u && tx_buf == 0)) {
        return I2C0_ERR_ARG;
    }
    /* Reserve 1 byte in 32-byte FIFO for SLA+W address byte */
    if ((len + 1u) > I2C_FIFO_BYTES) {
        return I2C0_ERR_BUF_SIZE;
    }

    clear_cmd_queue();

    I2C0_DATA_REG = (uint32_t)((addr7 << 1) | 0u);
    for (size_t i = 0u; i < len; i++) {
        I2C0_DATA_REG = (uint32_t)tx_buf[i];
    }

    uint32_t idx = 0u;
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_RSTART, 0u, false, false, false);
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_WRITE, (uint8_t)(len + 1u), true, false, false);
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_STOP, 0u, false, false, false);

    int rc = run_cmd_queue(idx, spin_limit);
    return (rc == I2C0_OK) ? (int)len : rc;
}

int i2c0_c3_read(uint8_t addr7, uint8_t *rx_buf, size_t len, uint32_t spin_limit) {
    if (addr7 > 0x7Fu || len == 0u || rx_buf == 0) {
        return I2C0_ERR_ARG;
    }
    if (len > I2C_FIFO_BYTES) {
        return I2C0_ERR_BUF_SIZE;
    }

    clear_cmd_queue();

    /* Push SLA+R byte into TX FIFO */
    I2C0_DATA_REG = (uint32_t)((addr7 << 1) | 1u);

    uint32_t idx = 0u;
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_RSTART, 0u, false, false, false);
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_WRITE, 1u, true, false, false);

    if (len > 1u) {
        /* Read first (len - 1) bytes and ACK each */
        I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_READ, (uint8_t)(len - 1u), false, false, false);
    }
    /* Read final byte and send NACK (1) */
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_READ, 1u, false, false, true);
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_STOP, 0u, false, false, false);

    int rc = run_cmd_queue(idx, spin_limit);
    if (rc != I2C0_OK) {
        return rc;
    }

    for (size_t i = 0u; i < len; i++) {
        rx_buf[i] = (uint8_t)(I2C0_DATA_REG & 0xFFu);
    }

    return (int)len;
}

int i2c0_c3_write_read(uint8_t addr7,
                       const uint8_t *tx_buf, size_t tx_len,
                       uint8_t *rx_buf, size_t rx_len,
                       uint32_t spin_limit) {
    if (addr7 > 0x7Fu || tx_len == 0u || tx_buf == 0 || rx_len == 0u || rx_buf == 0) {
        return I2C0_ERR_ARG;
    }
    /* SLA+W + tx_buf + SLA+R must fit within the 32-byte FIFO window */
    if ((tx_len + 2u) > I2C_FIFO_BYTES || rx_len > I2C_FIFO_BYTES) {
        return I2C0_ERR_BUF_SIZE;
    }

    clear_cmd_queue();

    I2C0_DATA_REG = (uint32_t)((addr7 << 1) | 0u);
    for (size_t i = 0u; i < tx_len; i++) {
        I2C0_DATA_REG = (uint32_t)tx_buf[i];
    }
    I2C0_DATA_REG = (uint32_t)((addr7 << 1) | 1u);

    uint32_t idx = 0u;
    /* Write phase (e.g., register pointer) */
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_RSTART, 0u, false, false, false);
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_WRITE, (uint8_t)(tx_len + 1u), true, false, false);

    /* Repeated START + SLA+R + Read phase */
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_RSTART, 0u, false, false, false);
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_WRITE, 1u, true, false, false);

    if (rx_len > 1u) {
        I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_READ, (uint8_t)(rx_len - 1u), false, false, false);
    }
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_READ, 1u, false, false, true);
    I2C0_COMD_REG(idx++) = encode_cmd(I2C_CMD_OP_STOP, 0u, false, false, false);

    int rc = run_cmd_queue(idx, spin_limit);
    if (rc != I2C0_OK) {
        return rc;
    }

    for (size_t i = 0u; i < rx_len; i++) {
        rx_buf[i] = (uint8_t)(I2C0_DATA_REG & 0xFFu);
    }

    return (int)rx_len;
}
