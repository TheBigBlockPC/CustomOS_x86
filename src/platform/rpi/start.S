#ifdef PLATFORM_RPI
.arch armv8-a+simd
.section .boot, "ax"
.global _start
_start:
    msr daifset, #15
    mrs x1, mpidr_el1
    and x1, x1, #3
    cbnz x1, .Lpark
    mov x20, x0                     // Preserve firmware DTB.
    mrs x1, CurrentEL
    cmp x1, #0x8
    b.ne .Lel1
    mov x1, #(1 << 31)              // EL1 in AArch64.
    msr hcr_el2, x1
    mov x1, #3
    msr cnthctl_el2, x1
    msr cntvoff_el2, xzr
    msr cptr_el2, xzr
    mov x1, #0x3c5                 // EL1h, interrupts masked.
    msr spsr_el2, x1
    adr x1, .Lel1
    msr elr_el2, x1
    eret
.Lel1:
    cmp x1, #0xc                    // Unsupported EL3 entry.
    b.eq .Lpark
    msr spsel, #1
    ldr x1, =0x30d00800             // MMU and caches off, RES1 bits.
    msr sctlr_el1, x1
    isb

    bl debug_release

    adr x1, boot_tables
    adr x2, boot_tables_end
.Lzero:
    stp xzr, xzr, [x1], #16
    cmp x1, x2
    b.lo .Lzero
    adr x1, boot_l0
    adr x2, boot_l1
    orr x3, x2, #3
    str x3, [x1]
    adr x4, boot_high_l0
    str x3, [x4, #2048]            // HHDM: ffff800000000000.
    adr x5, boot_high_l1
    orr x6, x5, #3
    str x6, [x4, #4088]
    mov x6, #0x701                 // AF, inner shareable, normal NC.
    str x6, [x2]
    str x6, [x5, #4080]            // Kernel: ffffffff80000000 -> 0.
    mov x7, #0x40000000
    orr x6, x6, x7
    str x6, [x2, #8]
    mov x7, #0x80000000
    mov x6, #0x701
    orr x6, x6, x7
    str x6, [x2, #16]
    mov x7, #0xc0000000
    mov x6, #0x405                 // Device, AF, non-shareable.
    orr x6, x6, x7
    str x6, [x2, #24]
    ldr x6, =0x44ff0044            // Normal NC, Device-nGnRnE, Normal WB, Normal NC.
    msr mair_el1, x6
    ldr x6, =0x00000002b5103510     // 48-bit VA, 4K, 40-bit PA.
    msr tcr_el1, x6
    msr ttbr0_el1, x1
    msr ttbr1_el1, x4
    dsb sy
    isb
    tlbi vmalle1
    dsb sy
    isb
    mrs x6, sctlr_el1
    orr x6, x6, #1
    msr sctlr_el1, x6
    isb
    ldr x1, =rpi_high_entry
    br x1

.Lpark:
    wfe
    b .Lpark
.ltorg
.balign 4096
boot_tables:
boot_l0:      .skip 4096
boot_l1:      .skip 4096
boot_high_l0: .skip 4096
boot_high_l1: .skip 4096
boot_tables_end:
.section .text.start, "ax"
rpi_high_entry:
    ldr x1, =__bss_start
    ldr x2, =__bss_end
.Lbss:
    cmp x1, x2
    b.hs .Lbss_done
    stp xzr, xzr, [x1], #16
    b .Lbss
.Lbss_done:
    ldr x1, =rpi_stack_top
    mov sp, x1
    ldr x1, =rpi_vectors
    msr vbar_el1, x1
    mov x1, #(3 << 20)
    msr cpacr_el1, x1
    msr cntkctl_el1, xzr
    msr tpidrro_el0, xzr
    isb
    mov x0, x20
    bl rpi_boot
    b .

// VBAR_EL1 has sixteen 128-byte slots ordered by entry mode and exception.
.macro vector destination
    b \destination
    .balign 128
.endm
.balign 2048
rpi_vectors:
    vector rpi_sync            // EL1 with SP_EL0 (unused).
    vector rpi_irq
    vector rpi_sync
    vector rpi_sync
    vector rpi_sync            // EL1 with SP_EL1.
    vector rpi_irq
    vector rpi_sync
    vector rpi_sync
    vector rpi_sync            // EL0 in AArch64.
    vector rpi_irq
    vector rpi_sync
    vector rpi_sync
    vector rpi_sync            // AArch32 is not enabled.
    vector rpi_irq
    vector rpi_sync
    vector rpi_sync

// Keep this layout in sync with exception_frame_t. C returns the frame
// to resume, which may be on a different process's kernel stack.
.macro save_frame
    sub sp, sp, #560
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
    str x\n, [sp, #(\n * 8)]
    .endr
    mrs x0, sp_el0
    mrs x1, elr_el1
    mrs x2, spsr_el1
    mrs x3, fpcr
    mrs x4, fpsr
    mrs x5, tpidr_el0
    stp x0, x1, [sp, #248]
    stp x2, x3, [sp, #264]
    stp x4, x5, [sp, #280]
    // The kernel is compiled with general registers only. EL1 interrupts
    // cannot change the SIMD state, and they never preempt a kernel task.
    tst x2, #15
    b.ne 1f
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    str q\n, [sp, #(304 + \n * 16)]
    .endr
1:
    mov x0, sp
.endm

rpi_sync:
    save_frame
    bl rpi_sync_handler
    b rpi_restore_frame
rpi_irq:
    save_frame
    bl rpi_irq_handler
rpi_restore_frame:
    mov sp, x0
    ldp x0, x1, [sp, #248]
    ldp x2, x3, [sp, #264]
    ldp x4, x5, [sp, #280]
    msr sp_el0, x0
    msr elr_el1, x1
    msr spsr_el1, x2
    msr fpcr, x3
    msr fpsr, x4
    msr tpidr_el0, x5
    tst x2, #15
    b.ne 1f
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    ldr q\n, [sp, #(304 + \n * 16)]
    .endr
1:
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
    ldr x\n, [sp, #(\n * 8)]
    .endr
    add sp, sp, #560
    eret

.section .bss.stack, "aw", %nobits
.balign 16
    .skip 65536
rpi_stack_top:
#endif
