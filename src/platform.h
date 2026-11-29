#ifndef PLATFORM_H
#define PLATFORM_H

/* The existing PC build remains the default. Pi builds pass -DPLATFORM_RPI. */
#if defined(PLATFORM_RPI) && !defined(__aarch64__)
#error PLATFORM_RPI requires an AArch64 compiler target
#endif

static inline void platform_cpu_relax(void)
{
#ifdef PLATFORM_RPI
    __asm__ volatile("yield");
#else
    __asm__ volatile("pause");
#endif
}

/* Pi maps its dedicated DMA pages noncacheable. Descriptor writes must reach the PCIe
 * fabric before a doorbell, and DMA reads must follow the completion flag. */
static inline void platform_dma_barrier(void)
{
#ifdef PLATFORM_RPI
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __sync_synchronize();
#endif
}

#endif
