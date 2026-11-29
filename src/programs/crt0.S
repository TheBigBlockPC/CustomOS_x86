#ifdef __aarch64__
.section .text
.global _start
_start:
    mov x29, xzr
    bl main
    mov x8, #3
    svc #0
    brk #0
#else
.intel_syntax noprefix

.section .text
.global _start
.extern main

_start:
    xor ebp, ebp

    # System V ABI stack alignment
    and rsp, -16

    # Call the C application
    call main

    # Pass main's return value to SYS_EXIT
    mov edi, eax
    mov eax, 3
    syscall
loop:
    jmp loop
    # SYS_EXIT should never return
    ud2
#endif
