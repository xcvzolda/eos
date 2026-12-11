# ESP32-C3 Pure C Bare-Metal Drivers Reference

This guide covers all pure C hardware drivers and bare-metal startup files for the **ESP32-C3** (`RV32IMC` RISC-V) when all source and header files sit together in one flat working directory without a `Makefile` or the Arduino IDE.

> **Hardware & TRM Note:** Drivers use direct `volatile uint32_t *` memory-mapped I/O. Confirm exact register offsets, bit positions, and GPIO Matrix signal IDs against your **ESP32-C3 Technical Reference Manual (TRM)** and board schematic before flashing.

---

## Direct Build Commands

Compile all `.c` files in your flat directory directly with `riscv32-esp-elf-gcc` and `esp32c3_baremetal.ld`, then package and flash with `esptool`.

```sh
riscv32-esp-elf-gcc \
  -march=rv32imc_zicsr_zifencei \
  -mabi=ilp32 \
  -O2 \
  -Wall -Wextra -Werror \
  -ffreestanding \
  -fno-builtin \
  -fno-common \
  -fdata-sections \
  -ffunction-sections \
  -I. \
  -nostdlib \
  -Wl,--gc-sections \
  -T esp32c3_baremetal.ld \
  startup_c3.c \
  wdt_c3.c \
  gpio_c3.c \
  timer_c3.c \
  pin_mux_c3.c \
  uart0_c3.c \
  usb_jtag_c3.c \
  spi2_c3.c \
  i2c0_c3.c \
  network_c3.c \
  -o firmware.elf

esptool --chip esp32c3 elf2image \
  --flash-mode dio \
  --flash-freq 80m \
  --flash-size 4MB \
  -o firmware.bin \
  firmware.elf

esptool --chip esp32c3 --port /dev/ttyACM0 --baud 921600 \
  write-flash 0x10000 firmware.bin

```

---

## Startup & Linker (`esp32c3_baremetal.ld` & `startup_c3.c`)

### What It Provides

* **Linker regions & symbols:** `iram_seg`, `dram_seg`, `.text`, `.data` (LMA/VMA), `.bss`, `.stack`, `_text_start`, `_text_end`, `_data_start`, `_data_end`, `_data_load_start`, `_bss_start`, `_bss_end`, `_stack_bottom`, `_stack_top`, `__global_pointer$`, `_heap_start`.
* **Startup routines:** `void _start(void)` (sets `gp` and 16-byte-aligned `sp`, calls `c3_runtime_init()`, jumps to `main()`, halts on `wfi` if `main()` returns) and `void c3_runtime_init(void)` (copies `.data` and zeroes `.bss`).

```c
#include <stdint.h>

extern uint8_t _stack_top[];
extern uint8_t _heap_start[];

void startup_symbols_example(void) {
    uintptr_t top  = (uintptr_t)_stack_top;
    uintptr_t heap = (uintptr_t)_heap_start;
    (void)top;
    (void)heap;
}

```

---

## Watchdogs (`wdt_c3.h` & `wdt_c3.c`)

### What It Provides

* **Functions:** `wdt_c3_disable_all`, `rtc_wdt_c3_disable`, `rtc_wdt_c3_feed`, `rtc_wdt_c3_enable_reset`, `mwdt0_c3_disable`, `mwdt0_c3_feed`, `mwdt0_c3_enable_reset`.

```c
#include "wdt_c3.h"

void wdt_example(void) {
    wdt_c3_disable_all();

    rtc_wdt_c3_enable_reset(1000000u);
    mwdt0_c3_enable_reset(1000000u);

    rtc_wdt_c3_feed();
    mwdt0_c3_feed();
}

```

---

## GPIO (`gpio_c3.h` & `gpio_c3.c`)

### What It Provides

* **Types & enums:** `gpio_c3_mode_t`, `gpio_c3_pull_t`, `gpio_c3_intr_t`, `gpio_c3_isr_fn`.
* **Functions:** `gpio_c3_config`, `gpio_c3_set_direction`, `gpio_c3_set_pull`, `gpio_c3_write`, `gpio_c3_toggle`, `gpio_c3_read`, `gpio_c3_write_mask`, `gpio_c3_read_mask`, `gpio_c3_set_intr`, `gpio_c3_clear_intr`, `gpio_c3_irq_handler`.

```c
#include <stdbool.h>
#include <stdint.h>
#include "gpio_c3.h"

static void on_button_edge(uint32_t pin, void *arg) {
    (void)pin;
    (void)arg;
    gpio_c3_toggle(3u);
}

void gpio_example(void) {
    gpio_c3_config(3u, GPIO_MODE_OUTPUT, GPIO_PULL_NONE);
    gpio_c3_write(3u, true);

    gpio_c3_config(9u, GPIO_MODE_INPUT, GPIO_PULL_UP);
    gpio_c3_set_intr(9u, GPIO_INTR_NEGEDGE, on_button_edge, 0);

    bool level = gpio_c3_read(9u);
    uint32_t mask = gpio_c3_read_mask();
    (void)level;
    (void)mask;
}

```

---

## Hardware Timer (`timer_c3.h` & `timer_c3.c`)

### What It Provides

* **Functions:** `timer0_c3_init_us`, `timer0_c3_read_raw`, `timer0_c3_micros`, `timer0_c3_millis`, `delay_us`, `delay_ms`.

```c
#include <stdint.h>
#include "timer_c3.h"

void timer_example(void) {
    timer0_c3_init_us(80000000u);

    uint64_t t0 = timer0_c3_micros();
    delay_us(250u);
    delay_ms(100u);

    uint64_t elapsed_us = timer0_c3_micros() - t0;
    uint64_t now_ms     = timer0_c3_millis();
    (void)elapsed_us;
    (void)now_ms;
}

```

---

## Pin Mux & GPIO Matrix (`pin_mux_c3.h` & `pin_mux_c3.c`)

### What It Provides

* **Macros, enums & structs:** `PIN_MUX_C3_MAX_PIN`, `PIN_MUX_C3_NONE`, `c3_matrix_sig_t`, `c3_i2c0_pins_t`, `c3_spi2_pins_t`.
* **Functions:** `pin_mux_c3_route_output`, `pin_mux_c3_route_input`, `pin_mux_c3_route_inout`, `pin_mux_c3_config_i2c0`, `pin_mux_c3_config_spi2`.

```c
#include "pin_mux_c3.h"

void pin_mux_example(void) {
    c3_i2c0_pins_t i2c_pins = {
        .sda_pin = 4u,
        .scl_pin = 5u,
        .pull_up = true
    };
    pin_mux_c3_config_i2c0(&i2c_pins);

    c3_spi2_pins_t spi_pins = {
        .sclk_pin     = 6u,
        .mosi_pin     = 7u,
        .miso_pin     = 2u,
        .cs0_pin      = PIN_MUX_C3_NONE,
        .pull_up_miso = false
    };
    pin_mux_c3_config_spi2(&spi_pins);
}

```

---

## UART0 & USB Serial/JTAG (`uart0_c3.h`/`c` & `usb_jtag_c3.h`/`c`)

### What It Provides

* **UART0 functions:** `uart0_c3_init`, `uart0_c3_putc`, `uart0_c3_write`, `uart0_c3_puts`, `uart0_c3_rx_available`, `uart0_c3_getc`, `uart0_c3_read`, `uart0_c3_enable_rx_irq`, `uart0_c3_irq_handler`.
* **USB Serial/JTAG functions:** `usb_jtag_c3_init`, `usb_jtag_c3_putc`, `usb_jtag_c3_flush`, `usb_jtag_c3_write`, `usb_jtag_c3_puts`, `usb_jtag_c3_rx_available`, `usb_jtag_c3_getc`, `usb_jtag_c3_enable_rx_irq`, `usb_jtag_c3_irq_handler`.

```c
#include <stdint.h>
#include <stddef.h>
#include "uart0_c3.h"
#include "usb_jtag_c3.h"

void console_example(void) {
    uart0_c3_init(80000000u, 115200u);
    uart0_c3_puts("UART0 online\r\n");
    uart0_c3_enable_rx_irq(true);

    usb_jtag_c3_init();
    usb_jtag_c3_puts("USB Serial/JTAG online\r\n");
    usb_jtag_c3_putc('#');
    usb_jtag_c3_flush();
}

```

---

## SPI2 Master & I2C0 Master (`spi2_c3.h`/`c` & `i2c0_c3.h`/`c`)

### What It Provides

* **SPI2:** `spi2_c3_mode_t`, `spi2_c3_config_t`, `spi2_c3_set_clock`, `spi2_c3_set_mode`, `spi2_c3_init`, `spi2_c3_transfer`.
* **I2C0:** `i2c0_status_t`, `i2c0_c3_config_t`, `i2c0_c3_set_timing`, `i2c0_c3_init`, `i2c0_c3_write`, `i2c0_c3_read`, `i2c0_c3_write_read`.

```c
#include <stdint.h>
#include "spi2_c3.h"
#include "i2c0_c3.h"
#include "gpio_c3.h"

void bus_example(void) {
    gpio_c3_config(10u, GPIO_MODE_OUTPUT, GPIO_PULL_NONE);
    gpio_c3_write(10u, true);

    spi2_c3_config_t spi_cfg = {
        .apb_clk_hz = 80000000u,
        .sclk_hz    = 1000000u,
        .mode       = SPI2_MODE_0,
        .lsb_first  = false
    };
    spi2_c3_init(&spi_cfg);

    const uint8_t tx[2] = { 0x9Fu, 0x00u };
    uint8_t rx[2] = { 0u };
    gpio_c3_write(10u, false);
    spi2_c3_transfer(tx, rx, sizeof(tx));
    gpio_c3_write(10u, true);

    i2c0_c3_config_t i2c_cfg = {
        .src_clk_hz = 40000000u,
        .scl_hz     = 100000u,
        .timeout_sp = 0x1FFFFu
    };
    i2c0_c3_init(&i2c_cfg);

    uint8_t reg = 0x75u;
    uint8_t val = 0u;
    int rc = i2c0_c3_write_read(0x68u, &reg, 1u, &val, 1u, 1000000u);
    (void)rx;
    (void)val;
    (void)rc;
}

```

---

## Network Layer (`network_c3.h` & `network_c3.c`)

### What It Provides

* **Constants, enums & structs:** `NET_C3_MAC_LEN`, `NET_C3_HCI_MAX_PAYLOAD`, `NET_C3_HCI_H4_MAX_LEN`, `net_wifi_state_t`, `net_hci_pkt_type_t`, `net_wifi_dma_desc_t`, `net_hci_frame_t`, `net_c3_backends_t`.
* **Functions:** `net_c3_init`, `net_c3_poll`, `net_c3_wifi_set_power`, `net_c3_wifi_set_mac`, `net_c3_wifi_get_mac`, `net_c3_wifi_set_rx_dma`, `net_c3_wifi_send_desc`, `net_c3_wifi_set_state`, `net_c3_wifi_get_state`, `net_c3_ble_queue_cmd`, `net_c3_ble_queue_acl`, `net_c3_ble_pop_event`, `net_c3_ble_feed_rx_byte`, `net_c3_ble_encode_h4`.

```c
#include <stdint.h>
#include <stddef.h>
#include "network_c3.h"
#include "usb_jtag_c3.h"

static int hci_tx_hook(const uint8_t *h4_bytes, size_t h4_len, void *arg) {
    (void)arg;
    usb_jtag_c3_write(h4_bytes, h4_len);
    usb_jtag_c3_flush();
    return (int)h4_len;
}

static void wifi_rx_hook(const uint8_t *frame, size_t len, void *arg) {
    (void)frame;
    (void)len;
    (void)arg;
}

void network_example(void) {
    const uint8_t mac[NET_C3_MAC_LEN] = { 0x02u, 0x00u, 0x00u, 0x11u, 0x22u, 0x33u };
    net_c3_backends_t backends = {
        .wifi_tx_fn  = 0,
        .wifi_tx_arg = 0,
        .hci_tx_fn   = hci_tx_hook,
        .hci_tx_arg  = 0
    };

    net_c3_init(mac, &backends);
    net_c3_wifi_set_power(true);
    net_c3_ble_queue_cmd(0x0C03u, 0, 0u);
    net_c3_poll(wifi_rx_hook, 0);

    net_hci_frame_t evt;
    while (net_c3_ble_pop_event(&evt)) {
        (void)evt;
    }
}

```
