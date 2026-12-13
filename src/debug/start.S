.section .boot.debug, "ax"
.global debug_release
debug_release:
    // Configure GPIO17 before core 0 configures UART in the same register.
    ldr x1, =0xfe200000
    ldr w2, [x1, #4]
    bic w2, w2, #(7 << 21)
    str w2, [x1, #4]
    ldr w2, [x1, #0xe8]
    bic w2, w2, #(3 << 2)
    orr w2, w2, #(2 << 2)
    str w2, [x1, #0xe8]
    ldr x1, =debug_scanout
    str wzr, [x1]
    mov x1, #0xf0                // Core 3 firmware spin table.
    adr x2, debug_entry
    str x2, [x1]
    dsb sy
    sev
    ret

debug_entry:
    msr daifset, #15
    msr spsel, #1
    ldr x0, =debug_stack_top
    mov sp, x0
    b debug_main
.ltorg

.section .debug.storage, "aw", %nobits
.balign 16
.skip 4096
debug_stack_top:
