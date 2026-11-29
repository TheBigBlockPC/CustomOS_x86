#ifdef __aarch64__
.global _start
.text
_start:
    mov x8, #1
    adr x0, message
    mov x1, #(message_end - message)
    svc #0
    mov x8, #3
    mov x0, #0
    svc #0
    brk #0
message:
    .ascii "hello from ELF file\n"
message_end:
#else
.intel_syntax noprefix
.global _start
.text

_start:
    # ====================================
    # Check initial CPL
    # ====================================

    mov ax, cs
    and eax, 3
    mov r12, rax

    # ====================================
    # SYS_WRITE
    # ====================================

    mov rax, 1

    # RDI = Pointer to message
    lea rdi, [rip + message]

    # RSI = Length of message
    lea rsi, [rip + message_end]
    sub rsi, rdi

    syscall

    # Save SYS_WRITE return value.
    mov r13, rax

    # ====================================
    # exit the program
    # ====================================

    mov rax, 3
    syscall
loop:
    mov rax, 1

    # RDI = Pointer to message
    lea rdi, [rip + message]

    # RSI = Length of message
    lea rsi, [rip + message_end]
    sub rsi, rdi

    syscall
    jmp loop

message:
    .ascii "hello from ELF file\n"
message_end:
#endif
