#include "gpio_c3.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/* ESP32-C3 GPIO & IO MUX Base Addresses */
#define GPIO_BASE                  0x60004000u
#define IO_MUX_BASE                0x60009000u

/* Output & Enable Registers */
#define GPIO_OUT_REG               REG32(GPIO_BASE + 0x0004u)
#define GPIO_OUT_W1TS_REG          REG32(GPIO_BASE + 0x0008u)
#define GPIO_OUT_W1TC_REG          REG32(GPIO_BASE + 0x000Cu)
#define GPIO_ENABLE_REG            REG32(GPIO_BASE + 0x0020u)
#define GPIO_ENABLE_W1TS_REG       REG32(GPIO_BASE + 0x0024u)
#define GPIO_ENABLE_W1TC_REG       REG32(GPIO_BASE + 0x0028u)

/* Input & Interrupt Status Registers */
#define GPIO_IN_REG                REG32(GPIO_BASE + 0x003Cu)
#define GPIO_STATUS_REG            REG32(GPIO_BASE + 0x0044u)
#define GPIO_STATUS_W1TS_REG       REG32(GPIO_BASE + 0x0048u)
#define GPIO_STATUS_W1TC_REG       REG32(GPIO_BASE + 0x004Cu)

/* Per-pin Control & Matrix Routing */
#define GPIO_PIN(n)                REG32(GPIO_BASE + 0x0074u + (4u * (n)))
#define GPIO_FUNC_OUT_SEL_CFG(n)   REG32(GPIO_BASE + 0x0554u + (4u * (n)))
#define IO_MUX_GPIO(n)             REG32(IO_MUX_BASE + 0x0004u + (4u * (n)))

/* GPIO_PINn_REG fields */
#define GPIO_PIN_PAD_DRIVER_OD     (1u << 2)
#define GPIO_PIN_INT_TYPE_SHIFT    7u
#define GPIO_PIN_INT_TYPE_MASK     (0x7u << 7)
#define GPIO_PIN_INT_ENA_CPU       (1u << 13)

/* IO_MUX_GPIOn_REG fields */
#define IO_MUX_FUN_WPD             (1u << 7)
#define IO_MUX_FUN_WPU             (1u << 8)
#define IO_MUX_FUN_IE              (1u << 9)
#define IO_MUX_MCU_SEL_SHIFT       12u
#define IO_MUX_MCU_SEL_MASK        (0x7u << 12)

/* Simple GPIO output signal index in GPIO Matrix */
#define GPIO_MATRIX_SIMPLE_OUT     0x80u

typedef struct {
    gpio_c3_isr_cb_t cb;
    void *arg;
} gpio_isr_slot_t;

static gpio_isr_slot_t s_isr_table[GPIO_C3_MAX_PIN + 1u];

static inline bool pin_valid(uint32_t pin) {
    return pin <= GPIO_C3_MAX_PIN;
}

void gpio_c3_config(uint32_t pin, gpio_c3_mode_t mode, gpio_c3_pull_t pull) {
    if (!pin_valid(pin)) {
        return;
    }

    uint32_t mux = IO_MUX_GPIO(pin);
    mux &= ~(IO_MUX_MCU_SEL_MASK | IO_MUX_FUN_IE | IO_MUX_FUN_WPU | IO_MUX_FUN_WPD);
    mux |= (1u << IO_MUX_MCU_SEL_SHIFT);

    if (mode == GPIO_MODE_INPUT || mode == GPIO_MODE_INPUT_OUTPUT || mode == GPIO_MODE_OD_OUTPUT) {
        mux |= IO_MUX_FUN_IE;
    }
    if (pull == GPIO_PULL_UP) {
        mux |= IO_MUX_FUN_WPU;
    } else if (pull == GPIO_PULL_DOWN) {
        mux |= IO_MUX_FUN_WPD;
    }
    IO_MUX_GPIO(pin) = mux;

    GPIO_FUNC_OUT_SEL_CFG(pin) = GPIO_MATRIX_SIMPLE_OUT;

    uint32_t pin_cfg = GPIO_PIN(pin);
    if (mode == GPIO_MODE_OD_OUTPUT) {
        pin_cfg |= GPIO_PIN_PAD_DRIVER_OD;
    } else {
        pin_cfg &= ~GPIO_PIN_PAD_DRIVER_OD;
    }
    GPIO_PIN(pin) = pin_cfg;

    uint32_t mask = (1u << pin);
    if (mode == GPIO_MODE_OUTPUT || mode == GPIO_MODE_INPUT_OUTPUT || mode == GPIO_MODE_OD_OUTPUT) {
        GPIO_ENABLE_W1TS_REG = mask;
    } else {
        GPIO_ENABLE_W1TC_REG = mask;
    }
}

void gpio_c3_write(uint32_t pin, bool level) {
    if (!pin_valid(pin)) {
        return;
    }
    uint32_t mask = (1u << pin);
    if (level) {
        GPIO_OUT_W1TS_REG = mask;
    } else {
        GPIO_OUT_W1TC_REG = mask;
    }
}

void gpio_c3_toggle(uint32_t pin) {
    if (!pin_valid(pin)) {
        return;
    }
    uint32_t mask = (1u << pin);
    if (GPIO_OUT_REG & mask) {
        GPIO_OUT_W1TC_REG = mask;
    } else {
        GPIO_OUT_W1TS_REG = mask;
    }
}

bool gpio_c3_read(uint32_t pin) {
    if (!pin_valid(pin)) {
        return false;
    }
    return (GPIO_IN_REG & (1u << pin)) != 0u;
}

void gpio_c3_set_mask(uint32_t mask) {
    mask &= GPIO_C3_ALL_MASK;
    if (mask != 0u) {
        GPIO_OUT_W1TS_REG = mask;
    }
}

void gpio_c3_clear_mask(uint32_t mask) {
    mask &= GPIO_C3_ALL_MASK;
    if (mask != 0u) {
        GPIO_OUT_W1TC_REG = mask;
    }
}

uint32_t gpio_c3_read_mask(void) {
    return GPIO_IN_REG & GPIO_C3_ALL_MASK;
}

void gpio_c3_set_intr(uint32_t pin, gpio_c3_intr_t type, gpio_c3_isr_cb_t cb, void *arg) {
    if (!pin_valid(pin)) {
        return;
    }

    uint32_t mask = (1u << pin);
    uint32_t pin_cfg = GPIO_PIN(pin);

    /* Mask interrupt while reconfiguring */
    pin_cfg &= ~(GPIO_PIN_INT_TYPE_MASK | GPIO_PIN_INT_ENA_CPU);
    GPIO_PIN(pin) = pin_cfg;
    GPIO_STATUS_W1TC_REG = mask;

    s_isr_table[pin].cb = cb;
    s_isr_table[pin].arg = arg;

    if (type != GPIO_INTR_DISABLE && cb != 0) {
        pin_cfg |= ((uint32_t)type << GPIO_PIN_INT_TYPE_SHIFT) & GPIO_PIN_INT_TYPE_MASK;
        pin_cfg |= GPIO_PIN_INT_ENA_CPU;
        GPIO_PIN(pin) = pin_cfg;
    }
}

void gpio_c3_irq_handler(void) {
    uint32_t pending = GPIO_STATUS_REG & GPIO_C3_ALL_MASK;

    while (pending != 0u) {
        uint32_t lsb = pending & (~pending + 1u);
        uint32_t pin = (uint32_t)__builtin_ctz(lsb);

        /* Clear latched status bit before invoking callback */
        GPIO_STATUS_W1TC_REG = lsb;

        if (pin <= GPIO_C3_MAX_PIN && s_isr_table[pin].cb != 0) {
            s_isr_table[pin].cb(pin, s_isr_table[pin].arg);
        }

        pending ^= lsb;
    }
}
