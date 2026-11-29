#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>

#define SYS_WRITE   1
#define SYS_ADD     2
#define SYS_EXIT    3
#define SYS_GFX     4
#define SYS_ALLOC   5
#define SYS_FREE    6
#define SYS_YIELD   7
//#define SYS_PRESENT 5

static inline uint64_t syscall2(
    uint64_t number,
    uint64_t arg0,
    uint64_t arg1
) {
    uint64_t result;
#ifdef __aarch64__
    register uint64_t x0 asm("x0") = arg0;
    register uint64_t x1 asm("x1") = arg1;
    register uint64_t x8 asm("x8") = number;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x8) : "memory", "cc");
    result = x0;
#else
    asm volatile(
        "syscall"
        : "=a"(result)
        : "a"(number),
          "D"(arg0),
          "S"(arg1)
        : "rcx", "r11", "memory"
    );
#endif

    return result;
}

static inline uint64_t sys_add(
    uint64_t a,
    uint64_t b
) {
    return syscall2(SYS_ADD, a, b);
}

static inline void sys_write(
    const char* text,
    uint64_t length
) {
    syscall2(
        SYS_WRITE,
        (uint64_t)text,
        length
    );
}

typedef struct {
    uint16_t w;
    uint16_t h;
    uint32_t* fb;
} fb_t;

static inline void sys_gfx(
    fb_t* fb_desc
) {
    syscall2(
        SYS_GFX,
        (uint64_t)fb_desc,
        0
    );
}
static inline void* sys_alloc(
    uint64_t size
) {
    return (void*)syscall2(
        SYS_ALLOC,
        size,
        0
    );
}
static inline void sys_yield(void) { syscall2(SYS_YIELD, 0, 0); }

static inline void sys_free(
    void* addr
) {
    syscall2(
        SYS_FREE,
        (uint64_t)addr,
        0
    );
}
/*
static inline void sys_present(
) {
    syscall2(
        SYS_PRESENT,
        0,
        0
    );
}*/
#endif
