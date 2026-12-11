#ifndef PIN_MUX_C3_H
#define PIN_MUX_C3_H

#include <stdint.h>
#include <stdbool.h>

#define PIN_MUX_C3_MAX_PIN   21u
#define PIN_MUX_C3_NONE      0xFFu

typedef enum {
    C3_SIG_I2CEXT0_SCL_IN  = 45u,
    C3_SIG_I2CEXT0_SCL_OUT = 45u,
    C3_SIG_I2CEXT0_SDA_IN  = 46u,
    C3_SIG_I2CEXT0_SDA_OUT = 46u,

    C3_SIG_SPI2_CLK_IN     = 63u,
    C3_SIG_SPI2_CLK_OUT    = 63u,
    C3_SIG_SPI2_D_IN       = 64u, /* MOSI */
    C3_SIG_SPI2_D_OUT      = 64u,
    C3_SIG_SPI2_Q_IN       = 65u, /* MISO */
    C3_SIG_SPI2_Q_OUT      = 65u,
    C3_SIG_SPI2_CS0_IN     = 66u,
    C3_SIG_SPI2_CS0_OUT    = 66u
} c3_matrix_sig_t;

typedef struct {
    uint8_t sda_pin;
    uint8_t scl_pin;
    bool pull_up;
} c3_i2c0_pins_t;

typedef struct {
    uint8_t sclk_pin;
    uint8_t mosi_pin;
    uint8_t miso_pin; /* Set to PIN_MUX_C3_NONE if unused */
    uint8_t cs0_pin;  /* Set to PIN_MUX_C3_NONE if managing CS manually */
    bool pull_up_miso;
} c3_spi2_pins_t;

void pin_mux_c3_route_output(uint8_t pin, uint32_t out_sig_idx, bool open_drain, bool pull_up);
void pin_mux_c3_route_input(uint8_t pin, uint32_t in_sig_idx, bool pull_up);
void pin_mux_c3_route_inout(uint8_t pin,
                            uint32_t out_sig_idx,
                            uint32_t in_sig_idx,
                            bool open_drain,
                            bool pull_up);

void pin_mux_c3_config_i2c0(const c3_i2c0_pins_t *pins);
void pin_mux_c3_config_spi2(const c3_spi2_pins_t *pins);

#endif
