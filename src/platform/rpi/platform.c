#ifdef PLATFORM_RPI
#include "rpi.h"
#include "../../debug/core.h"
#include "../../boot.h"
#include "../../kernel.h"
#include "../../paging.h"
#include "../../display_mgr.h"
#include "../../console.h"
#include "../../util.h"
#include "../../panic.h"

/* Dedicated noncacheable mailbox page shared with VideoCore. */
static uint32_t message[1024] __attribute__((section(".data.mailbox"), aligned(PAGE_SIZE)));
static uint64_t framebuffer_phys, framebuffer_bytes;

uint64_t rpi_micros(void)
{
    uint64_t ticks, frequency;
    __asm__ volatile("mrs %0, cntpct_el0; mrs %1, cntfrq_el0"
                     : "=r"(ticks), "=r"(frequency));
    return ticks / frequency * 1000000 + ticks % frequency * 1000000 / frequency;
}

void rpi_delay_us(uint64_t us)
{
    uint64_t start = rpi_micros();
    while (rpi_micros() - start < us) __asm__ volatile("yield");
}

bool rpi_property(uint32_t* buffer)
{
    uint64_t physical = (uint64_t)buffer - KERNEL_BASE;
    if (buffer != message || physical >= 0x40000000) return false;
    uint32_t request = (uint32_t)physical | 0xc0000008u;
    uint64_t start = rpi_micros();
    while (*rpi_reg(RPI_PERIPHERALS + 0xb898) & 0x80000000u)
        if (rpi_micros() - start > 1000000) return false;
    __asm__ volatile("dsb sy" ::: "memory");
    *rpi_reg(RPI_PERIPHERALS + 0xb8a0) = request;
    while (rpi_micros() - start < 1000000) {
        if (*rpi_reg(RPI_PERIPHERALS + 0xb898) & 0x40000000u) continue;
        if (*rpi_reg(RPI_PERIPHERALS + 0xb880) != request) continue;
        __asm__ volatile("dsb sy" ::: "memory");
        return buffer[1] == 0x80000000u;
    }
    return false;
}

static uint32_t clock_property(uint32_t tag, uint32_t clock)
{
    memory_zero(message, sizeof(message));
    message[0] = 8 * 4;
    message[2] = tag;
    message[3] = 8;
    message[4] = 4;
    message[5] = clock;
    return rpi_property(message) && (message[4] & 0x80000000u) ? message[6] : 0;
}

uint32_t rpi_clock_rate(uint32_t clock) { return clock_property(0x30002, clock); }
uint32_t rpi_clock_max_rate(uint32_t clock) { return clock_property(0x30004, clock); }

bool rpi_xhci_firmware_init(void)
{
    memory_zero(message, sizeof(message));
    message[0] = 7 * 4;
    message[2] = 0x30058; /* NOTIFY_XHCI_RESET: load VL805 firmware after PERST#. */
    message[3] = message[4] = 4;
    message[5] = 1u << 20; /* Bus 1, device 0, function 0 (firmware BDF format). */
    if (!rpi_property(message) || !(message[4] & 0x80000000u)) return false;
    rpi_delay_us(1000);
    return true;
}

void rpi_uart_init(void)
{
    /* ALT0 routes PL011 to GPIO14/15; Pi 4 has dedicated pull registers. */
    volatile uint32_t* gpio = rpi_reg(RPI_PERIPHERALS + 0x200004);
    *gpio = (*gpio & ~((7u << 12) | (7u << 15))) | (4u << 12) | (4u << 15);
    *rpi_reg(RPI_PERIPHERALS + 0x2000e4) &= ~((3u << 28) | (3u << 30));
    uint64_t uart = RPI_PERIPHERALS + 0x201000;
    *rpi_reg(uart + 0x30) = 0;
    *rpi_reg(uart + 0x44) = 0x7ff;
    uint32_t rate = rpi_clock_rate(2);
    if (!rate) rate = 48000000; /* config.txt pins init_uart_clock to 48 MHz. */
    uint32_t divisor = (rate * 4ULL + 57600) / 115200;
    *rpi_reg(uart + 0x24) = divisor / 64;
    *rpi_reg(uart + 0x28) = divisor % 64;
    *rpi_reg(uart + 0x2c) = (3u << 5) | (1u << 4);
    *rpi_reg(uart + 0x38) = 0;
    *rpi_reg(uart + 0x30) = 0x301;
}

void rpi_uart_write(char c)
{
    if (c == '\n') rpi_uart_write('\r');
    while (*rpi_reg(RPI_PERIPHERALS + 0x201018) & (1u << 5)) __asm__ volatile("yield");
    *rpi_reg(RPI_PERIPHERALS + 0x201000) = (uint8_t)c;
}

int rpi_uart_read(void)
{
    if (*rpi_reg(RPI_PERIPHERALS + 0x201018) & (1u << 4)) return -1;
    uint32_t value = *rpi_reg(RPI_PERIPHERALS + 0x201000);
    if (value & 0xf00) return -1;
    return value & 0xff;
}

static void framebuffer_init(void)
{
    uint32_t request[] = {
        30 * 4, 0,
        0x48003, 8, 8, 640, 480, /* Physical size. */
        0x48004, 8, 8, 640, 480, /* Virtual size. */
        0x48005, 4, 4, 32,
        0x48006, 4, 4, 1,        /* RGB pixel order. */
        0x40001, 8, 4, 4096, 0,  /* Allocate framebuffer. */
        0x40008, 4, 0, 0,        /* Pitch. */
        0
    };
    request[0] = sizeof(request);
    memory_copy(message, request, sizeof(request));
    if (!rpi_property(message) || message[15] != 32 || message[19] > 1 || !message[23] ||
        message[5] != 640 || message[6] != 480 ||
        message[28] < 640 * 4 || message[28] / 4 > 65535 ||
        message[24] < (uint64_t)message[28] * 480)
        panic("Pi firmware framebuffer unavailable");
    framebuffer_phys = message[23] & 0x3fffffff;
    framebuffer_bytes = message[24];
    dp_set_FB((void*)(HHDM_BASE + framebuffer_phys), message[28] / 4, 480, 640);
    dp_set_pixel_order(message[19] == 1);
    // This handoff is in reserved physical RAM, identity mapped during boot.
    debug_scanout.stride = message[28];
    debug_scanout.red_low = message[19] == 1;
    __asm__ volatile("dmb sy" ::: "memory");
    debug_scanout.address = framebuffer_phys;
}

static uint32_t be32(const uint8_t* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void map_section(char* begin, char* end, uint64_t flags)
{
    for (uint64_t va = (uint64_t)begin; va < (uint64_t)end; va += PAGE_SIZE)
        mmu_map_4k(va, va - KERNEL_BASE, flags);
}

extern char __text_start[], __text_end[], __rodata_start[], __rodata_end[];
extern char __data_start[], __kernel_end[];

__attribute__((noreturn)) void rpi_boot(uint64_t dtb)
{
    mem_set_kernel_image(0, (uint64_t)__kernel_end - KERNEL_BASE);
    rpi_uart_init();
    framebuffer_init();
    con_write("CustomOS Raspberry Pi 4 ARM64\n", 0x02);
    memory_zero(message, sizeof(message));
    message[0] = 8 * 4;
    message[2] = 0x10005; /* GET_ARM_MEMORY. */
    message[3] = 8;
    if (!rpi_property(message) || !(message[4] & 0x80000000u) || message[5])
        panic("Pi ARM memory query failed");
    /* Initial port manages a conservative low RAM window. The first 16 MiB
     * contain the image/stack/firmware scratch; GPU RAM is outside ARM memory.
     * Keep the firmware's DTB reserved even if it lands in this window. */
    uint64_t end = get_min(message[6], 0x40000000ULL) & ~4095ULL;
    /* Keep GPU framebuffer memory out of the physical allocator. */
    if (framebuffer_phys < end) end = framebuffer_phys & ~4095ULL;
    uint64_t start = 16ULL * 1024 * 1024;
    if (end <= start) panic("Pi: insufficient low ARM RAM");
    if (dtb && dtb < 0x40000000) {
        const uint8_t* header = (const void*)(HHDM_BASE + dtb);
        if (be32(header) == 0xd00dfeed) {
            uint64_t dtb_end = (dtb + be32(header + 4) + 4095) & ~4095ULL;
            uint64_t dtb_start = dtb & ~4095ULL;
            if (dtb_start < end && dtb_end > start) {
                if (dtb_start > start) mem_add_free_pages(start, (dtb_start - start) / PAGE_SIZE);
                start = get_min(dtb_end, end);
            }
        }
    }
    if (start < end) mem_add_free_pages(start, (end - start) / PAGE_SIZE);
    init_memory_subsystem();
    map_section(__text_start, __text_end, 0);
    map_section(__rodata_start, __rodata_end, PAGE_NX);
    map_section(__data_start, __kernel_end, PAGE_RW | PAGE_NX);
    mmu_map_4k((uint64_t)message, (uint64_t)message - KERNEL_BASE, PAGE_RW | PAGE_NX | PAGE_WC);
    for (uint64_t pa = RPI_PERIPHERALS; pa < 0xff800000; pa += PAGE_SIZE_2M)
        mmu_map_hhdm_2m(pa, PAGE_RW | PAGE_NX | PAGE_UC);
    mmu_map_hhdm_range(RPI_GICD, 0x3000, PAGE_RW | PAGE_NX | PAGE_UC);
    mmu_map_hhdm_range(framebuffer_phys, framebuffer_bytes, PAGE_RW | PAGE_NX | PAGE_WC);
    k_main();
    panic("Pi kernel returned");
}

void rpi_platform_init(void)
{
    setup_hhdm();
    set_mmu();
    rpi_enable_caches();
    con_write("ARM64 HHDM active; low addresses unmapped\n", 0x02);
    con_write("ARM64 instruction and data caches enabled\n", 0x02);
}

uint64_t hpet_millis(void) { return rpi_micros() / 1000; }
void sleep(uint64_t ms) { rpi_delay_us(ms * 1000); }
__attribute__((noreturn)) void panic(char* message_text)
{
    __asm__ volatile("msr daifset, #15" ::: "memory");
    con_write("\nPANIC: ", 0x01);
    con_write(message_text, 0x07);
    con_write("\n", 0x07);
    present();
    for (;;) __asm__ volatile("wfe");
}

__attribute__((noreturn)) void rpi_exception_panic(uint64_t esr, uint64_t elr, uint64_t far)
{
    con_write("ARM exception ESR/ELR/FAR: ", 0x04);
    print_uint64(esr); print_uint64(elr); print_uint64(far);
    panic("Unhandled ARM exception");
}
#endif
