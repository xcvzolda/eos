#include <stdint.h>

/* Linker-provided boundary symbols */
extern uint8_t _data_load_start[];
extern uint8_t _data_start[];
extern uint8_t _data_end[];
extern uint8_t _bss_start[];
extern uint8_t _bss_end[];
extern uint8_t _stack_top[];
extern uint8_t __global_pointer$[];

extern int main(void);

/* Set stack pointer (sp) and global pointer (gp) before entering C frame */
__attribute__((naked, section(".text.entry"), noreturn))
void _start(void) {
    __asm__ volatile (
        ".option push\n"
        ".option norelax\n"
        "la gp, __global_pointer$\n"
        ".option pop\n"
        "la sp, _stack_top\n"
        "andi sp, sp, -16\n"
        "jal ra, c3_runtime_init\n"
        "call main\n"
        "1: wfi\n"
        "j 1b\n"
        :
        :
        : "memory"
    );
}

void c3_runtime_init(void) {
    /* Copy .data from load address to runtime DRAM */
    uint8_t *src = _data_load_start;
    uint8_t *dst = _data_start;
    while (dst < _data_end) {
        *dst++ = *src++;
    }

    /* Zero-initialize .bss */
    uint8_t *bss = _bss_start;
    while (bss < _bss_end) {
        *bss++ = 0u;
    }
}
