#include "pin_mux_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/* ESP32-C3 GPIO & IO MUX Base Addresses */
#define GPIO_BASE_ADDR               0x60004000u
#define IO_MUX_BASE_ADDR             0x60009000u

#define GPIO_ENABLE_W1TS_REG         REG32(GPIO_BASE_ADDR + 0x0024u)
#define GPIO_FUNC_IN_SEL_CFG_REG(m)  REG32(GPIO_BASE_ADDR + 0x0154u + (4u * (m)))
#define GPIO_PIN_REG(n)              REG32(GPIO_BASE_ADDR + 0x0074u + (4u * (n)))
#define GPIO_FUNC_OUT_SEL_CFG_REG(n) REG32(GPIO_BASE_ADDR + 0x0554u + (4u * (n)))
#define IO_MUX_GPIO_REG(n)           REG32(IO_MUX_BASE_ADDR + 0x0004u + (4u * (n)))

/* IO_MUX_GPIOn_REG fields */
#define IO_MUX_FUN_WPU               (1u << 8)
#define IO_MUX_FUN_IE                (1u << 9)
#define IO_MUX_MCU_SEL_SHIFT         12u
#define IO_MUX_MCU_SEL_MASK          (0x7u << 12)

/* GPIO_PINn_REG open-drain bit */
#define GPIO_PIN_PAD_DRIVER_OD       (1u << 2)

/* GPIO_FUNCm_IN_SEL_CFG_REG fields */
#define GPIO_IN_SEL_PIN_MASK         0x3Fu
#define GPIO_IN_SEL_SIG_IN_SEL_BIT   (1u << 7) /* 1 = route from GPIO Matrix */

/* GPIO_FUNCn_OUT_SEL_CFG_REG fields */
#define GPIO_OUT_SEL_MASK            0xFFu
#define GPIO_OUT_SEL_OEN_SEL_BIT     (1u << 9) /* 1 = use GPIO_ENABLE_REG OE */

static inline bool valid_pin(uint8_t pin) {
    return pin <= PIN_MUX_C3_MAX_PIN;
}

static void prep_iomux_pin(uint8_t pin, bool input_en, bool pull_up) {
    uint32_t mux = IO_MUX_GPIO_REG(pin);
    mux &= ~(IO_MUX_MCU_SEL_MASK | IO_MUX_FUN_IE | IO_MUX_FUN_WPU);
    mux |= (1u << IO_MUX_MCU_SEL_SHIFT); /* Function 1 = GPIO / Matrix */
    if (input_en) {
        mux |= IO_MUX_FUN_IE;
    }
    if (pull_up) {
        mux |= IO_MUX_FUN_WPU;
    }
    IO_MUX_GPIO_REG(pin) = mux;
}

void pin_mux_c3_route_output(uint8_t pin, uint32_t out_sig_idx, bool open_drain, bool pull_up) {
    if (!valid_pin(pin)) {
        return;
    }

    prep_iomux_pin(pin, open_drain, pull_up);

    uint32_t pcfg = GPIO_PIN_REG(pin);
    if (open_drain) {
        pcfg |= GPIO_PIN_PAD_DRIVER_OD;
    } else {
        pcfg &= ~GPIO_PIN_PAD_DRIVER_OD;
    }
    GPIO_PIN_REG(pin) = pcfg;

    GPIO_FUNC_OUT_SEL_CFG_REG(pin) = (out_sig_idx & GPIO_OUT_SEL_MASK);
    GPIO_ENABLE_W1TS_REG = (1u << pin);
}

void pin_mux_c3_route_input(uint8_t pin, uint32_t in_sig_idx, bool pull_up) {
    if (!valid_pin(pin)) {
        return;
    }

    prep_iomux_pin(pin, true, pull_up);
    GPIO_FUNC_IN_SEL_CFG_REG(in_sig_idx) =
        ((uint32_t)pin & GPIO_IN_SEL_PIN_MASK) | GPIO_IN_SEL_SIG_IN_SEL_BIT;
}

void pin_mux_c3_route_inout(uint8_t pin,
                            uint32_t out_sig_idx,
                            uint32_t in_sig_idx,
                            bool open_drain,
                            bool pull_up) {
    if (!valid_pin(pin)) {
        return;
    }

    prep_iomux_pin(pin, true, pull_up);

    uint32_t pcfg = GPIO_PIN_REG(pin);
    if (open_drain) {
        pcfg |= GPIO_PIN_PAD_DRIVER_OD;
    } else {
        pcfg &= ~GPIO_PIN_PAD_DRIVER_OD;
    }
    GPIO_PIN_REG(pin) = pcfg;

    GPIO_FUNC_OUT_SEL_CFG_REG(pin) = (out_sig_idx & GPIO_OUT_SEL_MASK);
    GPIO_FUNC_IN_SEL_CFG_REG(in_sig_idx) =
        ((uint32_t)pin & GPIO_IN_SEL_PIN_MASK) | GPIO_IN_SEL_SIG_IN_SEL_BIT;
    GPIO_ENABLE_W1TS_REG = (1u << pin);
}

void pin_mux_c3_config_i2c0(const c3_i2c0_pins_t *pins) {
    if (pins == 0) {
        return;
    }
    /* I2C SDA and SCL are bidirectional open-drain lines with input loopback enabled */
    pin_mux_c3_route_inout(pins->sda_pin,
                           C3_SIG_I2CEXT0_SDA_OUT,
                           C3_SIG_I2CEXT0_SDA_IN,
                           true,
                           pins->pull_up);
    pin_mux_c3_route_inout(pins->scl_pin,
                           C3_SIG_I2CEXT0_SCL_OUT,
                           C3_SIG_I2CEXT0_SCL_IN,
                           true,
                           pins->pull_up);
}

void pin_mux_c3_config_spi2(const c3_spi2_pins_t *pins) {
    if (pins == 0) {
        return;
    }
    pin_mux_c3_route_output(pins->sclk_pin, C3_SIG_SPI2_CLK_OUT, false, false);
    pin_mux_c3_route_output(pins->mosi_pin, C3_SIG_SPI2_D_OUT, false, false);

    if (valid_pin(pins->miso_pin)) {
        pin_mux_c3_route_input(pins->miso_pin, C3_SIG_SPI2_Q_IN, pins->pull_up_miso);
    }
    if (valid_pin(pins->cs0_pin)) {
        pin_mux_c3_route_output(pins->cs0_pin, C3_SIG_SPI2_CS0_OUT, false, false);
    }
}
