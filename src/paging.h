#ifndef PAGING_H
#define PAGING_H

#include "types.h"

#define PAGE_SIZE_4K 0x1000ULL
#define PAGE_SIZE_2M 0x200000ULL
#define PAGE_PRESENT (1ULL << 0)
#define PAGE_RW      (1ULL << 1)
#define PAGE_USER    (1ULL << 2)
#define PAGE_PWT     (1ULL << 3)
#define PAGE_PCD     (1ULL << 4)
#define PAGE_ACCESSED (1ULL << 5)
#define PAGE_DIRTY   (1ULL << 6)
#define PAGE_PS      (1ULL << 7)
#define PAGE_NX      (1ULL << 63)
#define PAGE_WC PAGE_PWT
#define PAGE_UC (PAGE_PCD | PAGE_PWT)
#define PAGE_WB 0ULL
#define PAGE_HUGE PAGE_PS

typedef struct { uint64_t entries[512]; } __attribute__((aligned(4096))) page_table_t;
/* PRESENT/PS are supplied internally; flags=0 means supervisor, read-only,
 * executable. Changes invalidate translations on this CPU only. No SMP yet.
 * 4K mapping splits existing 2M leaves; 2M mapping never discards a 4K table. */
void mmu_map_4k(uint64_t virtual_addr, uint64_t physical_addr, uint64_t flags);
void mmu_map_2m(uint64_t virtual_addr, uint64_t physical_addr, uint64_t flags);
void mmu_map_hhdm_4k(uint64_t physical_addr, uint64_t flags);
void mmu_map_hhdm_2m(uint64_t physical_addr, uint64_t flags);
/* Map physical RAM/MMIO at HHDM_BASE + physical, never at a low address.
 * Arbitrary byte range rounded out to 4K pages; length=0 is a no-op. */
void mmu_map_hhdm_range(uint64_t address, uint64_t length, uint64_t flags);
void set_mmu(void);
int get_mmu_active(void);
bool virt_to_phys(uint64_t va, uint64_t *pa);
bool mmu_user_access(uint64_t va, bool write);
void mmu_unmap_4k(uint64_t virtual_addr);
void prefill_PML4();
page_table_t* mmu_get_default_address_space();
void mmu_set_address_space(page_table_t* PML4_ptr);
page_table_t* mmu_create_address_space(void);
void mmu_destroy_adress_spece(page_table_t* PML4_ptr);
#endif
