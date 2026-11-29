ENTRY(_start)
KERNEL_BASE = 0xffffffff80000000;
SECTIONS
{
    . = 0x80000;
    .boot : { KEEP(*(.boot)) }
    ASSERT(. <= 0x100000, "Pi bootstrap exceeds reserved space")
    . = KERNEL_BASE + 0x100000;
    __text_start = .;
    .text : AT(ADDR(.text) - KERNEL_BASE) { *(.text.start) *(.text*) }
    . = ALIGN(4096);
    __text_end = .;
    __rodata_start = .;
    .rodata : AT(ADDR(.rodata) - KERNEL_BASE) { *(.rodata*) }
    . = ALIGN(4096);
    __rodata_end = .;
    __data_start = .;
    .data : AT(ADDR(.data) - KERNEL_BASE) { *(.data*) }
    . = ALIGN(16);
    __bss_start = .;
    .bss (NOLOAD) : AT(ADDR(.bss) - KERNEL_BASE) { *(.bss*) *(COMMON) }
    . = ALIGN(16);
    __bss_end = .;
    . = ALIGN(4096);
    __kernel_end = .;
    ASSERT(. < KERNEL_BASE + 0x1000000, "Pi kernel exceeds reserved low 16 MiB")
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
