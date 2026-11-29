/* Built into temporary test images only; these execute at EL0 via parse_ELF. */
#include "../src/programs/syscall.h"
static volatile unsigned char bss[8193];
#define REQUIRE(c) do { if (!(c)) return __LINE__; } while (0)
int main(void)
{
#if PROBE == 1
    return *(volatile unsigned*)0xffffffff80100000ULL;
#elif PROBE == 2
    *(volatile unsigned*)(uintptr_t)main = 0;
#elif PROBE == 3
    unsigned* code = sys_alloc(4096);
    *code = 0xd65f03c0; /* RET, but the heap must be non-executable. */
    ((void (*)(void))code)();
#elif PROBE == 4
    volatile unsigned* memory = sys_alloc(4096);
    sys_free((void*)memory);
    return *memory;
#elif PROBE == 5
    uint64_t level;
    asm volatile("mrs %0, CurrentEL" : "=r"(level));
    return level;
#else
    for (unsigned i = 0; i < sizeof(bss); i++) REQUIRE(bss[i] == 0);
    bss[8192] = 42;
    sys_yield();
    REQUIRE(sys_add(19, 23) == 42);
    REQUIRE(syscall2(SYS_WRITE, 0xffffffff80100000ULL, 8) == UINT64_MAX);
    REQUIRE(syscall2(SYS_WRITE, 0x7000000, 8) == UINT64_MAX);
    REQUIRE(syscall2(SYS_WRITE, UINT64_MAX - 3, 16) == UINT64_MAX);
    REQUIRE(syscall2(SYS_GFX, (uintptr_t)main, 0) == UINT64_MAX);
    REQUIRE(syscall2(999, 0, 0) == UINT64_MAX);
    for (unsigned iteration = 0; iteration < 64; iteration++) {
        unsigned char* a = sys_alloc(7);
        unsigned char* b = sys_alloc(8191);
        unsigned char* c = sys_alloc(4096);
        REQUIRE(a && b && c && a != (void*)UINT64_MAX);
        a[0] = 11; b[8190] = 22; c[0] = 33;
        sys_free(a);
        unsigned char* replacement = sys_alloc(4096);
        REQUIRE(replacement == a && replacement[0] == 0);
        REQUIRE(b[8190] == 22 && c[0] == 33);
        REQUIRE(syscall2(SYS_WRITE, (uintptr_t)c + 4090, 16) == UINT64_MAX);
        sys_free(b); sys_free(c); sys_free(replacement);
        REQUIRE(syscall2(SYS_WRITE, (uintptr_t)a, 1) == UINT64_MAX);
        sys_free(a); /* Repeated/invalid frees must leave the shell intact. */
    }
    static const char success[] = "ARM64 syscall/BSS/heap checks passed\n";
    sys_write(success, sizeof(success) - 1);
#endif
    return 0;
}
