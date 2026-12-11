OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{
    /* Usable IRAM/DRAM windows on ESP32-C3 (adjust if reserving cache/ROM space) */
    iram_seg (rx)  : ORIGIN = 0x40384000, LENGTH = 0x3C000
    dram_seg (rwx) : ORIGIN = 0x3FC84000, LENGTH = 0x3C000
}

SECTIONS
{
    .text : ALIGN(4)
    {
        _text_start = .;
        KEEP(*(.text.entry))
        *(.text .text.*)
        *(.rodata .rodata* .srodata .srodata.*)
        _text_end = .;
    } > iram_seg

    /* Initialized read-write data: stored after .text, copied to dram_seg at boot */
    .data : ALIGN(16)
    {
        _data_start = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        _data_end = .;
    } > dram_seg AT > iram_seg

    _data_load_start = LOADADDR(.data);

    /* Uninitialized data: zeroed at boot */
    .bss (NOLOAD) : ALIGN(16)
    {
        _bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        _bss_end = .;
    } > dram_seg

    /* 16-byte aligned stack at top of DRAM segment */
    .stack (NOLOAD) : ALIGN(16)
    {
        _stack_bottom = .;
        . += 0x2000; /* 8 KB stack */
        _stack_top = .;
    } > dram_seg

    __global_pointer$ = _data_start + 0x800;
    _heap_start = ALIGN(16);
}
