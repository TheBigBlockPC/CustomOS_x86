ENTRY(_start)
KERNEL_BASE = 0xffffffff80000000;
SECTIONS
{
    . = 0x80000;
    .boot : {
        KEEP(*(.boot))
        KEEP(*(.boot.debug))
        *debug_core.o(.text* .rodata*)
    }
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
    .data : AT(ADDR(.data) - KERNEL_BASE) { *(EXCLUDE_FILE (*debug_core.o) .data*) }
    . = ALIGN(16);
    __bss_start = .;
    .bss (NOLOAD) : AT(ADDR(.bss) - KERNEL_BASE) { *(EXCLUDE_FILE (*debug_core.o) .bss*) *(COMMON) }
    . = ALIGN(16);
    __bss_end = .;
    . = ALIGN(4096);
    __kernel_end = .;
    ASSERT(. <= KERNEL_BASE + 0x800000, "Pi kernel overlaps debug memory")
    .debug_storage 0x800000 (NOLOAD) : AT(0x800000) {
        KEEP(*(.debug.storage))
        *debug_core.o(.bss* .data*)
    }
    ASSERT(ADDR(.debug_storage) + SIZEOF(.debug_storage) <= 0x1000000,
           "Pi debug core exceeds reserved low 16 MiB")
    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
}
