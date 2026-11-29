#ifdef PLATFORM_RPI
#include "rpi.h"
#include "../../paging.h"

static uint64_t data_cache_line(void)
{
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    return 4ULL << ((ctr >> 16) & 15);
}

void rpi_enable_caches(void)
{
    uint64_t control;
    __asm__ volatile("ic iallu; dsb sy; isb; mrs %0, sctlr_el1" : "=r"(control) :: "memory");
    control |= (1ULL << 12) | (1ULL << 2); /* I and C. */
    __asm__ volatile("msr sctlr_el1, %0; isb" :: "r"(control) : "memory");
}

void rpi_sync_code(void* address, uint64_t length)
{
    uint64_t line = data_cache_line();
    uint64_t end = (uint64_t)address + length;
    for (uint64_t va = (uint64_t)address & ~(line - 1); va < end; va += line)
        __asm__ volatile("dc cvau, %0" :: "r"(va) : "memory");
    /* The loader writes through a kernel alias. Invalidate instructions
     * across aliases before any EL0 code can run. */
    __asm__ volatile("dsb ish; ic iallu; dsb ish; isb" ::: "memory");
}

void rpi_dma_map(uint64_t physical)
{
    uint64_t address = HHDM_BASE + physical;
    uint64_t line = data_cache_line();
    /* xHCI polls producer flags in shared rings. Keep only its dedicated
     * pages noncacheable for both CPU and device access. */
    for (uint64_t va = address; va < address + PAGE_SIZE; va += line)
        __asm__ volatile("dc civac, %0" :: "r"(va) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
    mmu_map_4k(address, physical, PAGE_WC | PAGE_RW | PAGE_NX);
}

void rpi_dma_unmap(uint64_t physical)
{
    /* The caller has stopped DMA to the page before returning it to the PMM. */
    __asm__ volatile("dsb sy" ::: "memory");
    mmu_map_4k(HHDM_BASE + physical, physical, PAGE_RW | PAGE_NX);
}
#endif
