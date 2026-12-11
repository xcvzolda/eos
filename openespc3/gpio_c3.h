#ifndef GPIO_C3_H
#define GPIO_C3_H

#include <stdint.h>
#include <stdbool.h>

#define GPIO_C3_MAX_PIN   21u
#define GPIO_C3_ALL_MASK  0x003FFFFFu

typedef enum {
    GPIO_MODE_INPUT        = 0,
    GPIO_MODE_OUTPUT       = 1,
    GPIO_MODE_INPUT_OUTPUT = 2,
    GPIO_MODE_OD_OUTPUT    = 3  /* Open-drain output via GPIO_PINn_REG bit 2 */
} gpio_c3_mode_t;

typedef enum {
    GPIO_PULL_NONE = 0,
    GPIO_PULL_UP   = 1,
    GPIO_PULL_DOWN = 2
} gpio_c3_pull_t;

typedef enum {
    GPIO_INTR_DISABLE  = 0,
    GPIO_INTR_POSEDGE  = 1,
    GPIO_INTR_NEGEDGE  = 2,
    GPIO_INTR_ANYEDGE  = 3,
    GPIO_INTR_LOWLEVEL = 4,
    GPIO_INTR_HIGHLEVEL = 5
} gpio_c3_intr_t;

typedef void (*gpio_c3_isr_cb_t)(uint32_t pin, void *arg);

/* Single-pin configuration and I/O */
void gpio_c3_config(uint32_t pin, gpio_c3_mode_t mode, gpio_c3_pull_t pull);
void gpio_c3_write(uint32_t pin, bool level);
void gpio_c3_toggle(uint32_t pin);
bool gpio_c3_read(uint32_t pin);

/* Multi-pin atomic bitmask operations (bits 0..21) */
void gpio_c3_set_mask(uint32_t mask);
void gpio_c3_clear_mask(uint32_t mask);
uint32_t gpio_c3_read_mask(void);

/* Pin interrupt setup & dispatch helper */
void gpio_c3_set_intr(uint32_t pin, gpio_c3_intr_t type, gpio_c3_isr_cb_t cb, void *arg);
void gpio_c3_irq_handler(void);

#endif
