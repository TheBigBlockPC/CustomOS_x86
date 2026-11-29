#ifdef PLATFORM_RPI
#include "../../paging.h"
#include "../../memory.h"
#include "../../panic.h"

#define ADDR_MASK 0x0000fffffffff000ULL
#define DESC_AF (1ULL << 10)
#define DESC_XN ((1ULL << 54) | (1ULL << 53))
static page_table_t root, empty_low;
static page_table_t* low_root = &empty_low;
static bool active;

int get_mmu_active(void) { return active; }

static void invalidate(void)
{
    __asm__ volatile("dsb ishst; tlbi vmalle1; dsb ish; isb" ::: "memory");
}

static void install(uint64_t* entry, uint64_t descriptor)
{
    if (*entry & 1) {
        *entry = 0; /* ARM break-before-make when attributes/type change. */
        invalidate();
    }
    *entry = descriptor;
    invalidate();
}

static page_table_t* table(uint64_t descriptor)
{
    return mem_phys_to_virt(descriptor & ADDR_MASK);
}

static page_table_t* descend(page_table_t* parent, unsigned index)
{
    uint64_t* entry = &parent->entries[index];
    if (!(*entry & 1)) install(entry, mem_alloc_page() | 3);
    if ((*entry & 3) != 3) panic("ARM MMU: unexpected block");
    return table(*entry);
}

static uint64_t attributes(uint64_t flags)
{
    uint64_t bits = DESC_AF | (3ULL << 8) | (2ULL << 2); /* Inner-shareable WB. */
    if (flags & PAGE_PCD) bits = DESC_AF | (1ULL << 2); /* Device-nGnRnE. */
    else if (flags & PAGE_WC) bits = DESC_AF | (3ULL << 8) | (3ULL << 2);
    if (!(flags & PAGE_RW)) bits |= 1ULL << 7; /* AP[2]: read-only. */
    if (flags & PAGE_USER)
        bits |= (1ULL << 6) | (1ULL << 53) | (1ULL << 11); /* EL0, PXN, nG. */
    else
        bits |= 1ULL << 54; /* UXN even on executable kernel text. */
    if (flags & PAGE_NX) bits |= DESC_XN;
    return bits;
}

static void validate(uint64_t va, uint64_t pa, uint64_t size, uint64_t flags)
{
    if ((va | pa) & (size - 1) || pa >= (1ULL << 40) ||
        ((va < HHDM_BASE) && (!(flags & PAGE_USER) || va < PAGE_SIZE_4K || va >= 0x800000000000ULL)) ||
        (va >= HHDM_BASE && (flags & PAGE_USER)))
        panic("ARM MMU: invalid mapping");
}

static page_table_t* directory(uint64_t va)
{
    page_table_t* l1 = descend(va < HHDM_BASE ? low_root : &root, (va >> 39) & 511);
    return descend(l1, (va >> 30) & 511);
}

static page_table_t* page_table(uint64_t va)
{
    page_table_t* l2 = directory(va);
    uint64_t* entry = &l2->entries[(va >> 21) & 511];
    if ((*entry & 3) == 1) {
        uint64_t old = *entry;
        uint64_t phys = mem_alloc_page();
        page_table_t* l3 = mem_phys_to_virt(phys);
        uint64_t base = old & ADDR_MASK;
        for (unsigned i = 0; i < 512; i++)
            l3->entries[i] = (base + i * PAGE_SIZE_4K) | (old & ~ADDR_MASK) | 3;
        install(entry, phys | 3);
    }
    return descend(l2, (va >> 21) & 511);
}

void mmu_map_4k(uint64_t va, uint64_t pa, uint64_t flags)
{
    validate(va, pa, PAGE_SIZE_4K, flags);
    page_table_t* l3 = page_table(va);
    install(&l3->entries[(va >> 12) & 511], pa | attributes(flags) | 3);
}

void mmu_map_2m(uint64_t va, uint64_t pa, uint64_t flags)
{
    validate(va, pa, PAGE_SIZE_2M, flags);
    uint64_t* entry = &directory(va)->entries[(va >> 21) & 511];
    if ((*entry & 3) == 3) panic("ARM MMU: block would overwrite page table");
    install(entry, pa | attributes(flags) | 1);
}

void mmu_unmap_4k(uint64_t va)
{
    page_table_t* l3 = page_table(va);
    install(&l3->entries[(va >> 12) & 511], 0);
}

void mmu_map_hhdm_4k(uint64_t pa, uint64_t flags)
{
    validate(HHDM_BASE + pa, pa, PAGE_SIZE_4K, flags);
    if (pa >= HHDM_SIZE) panic("ARM MMU: HHDM overflow");
    mmu_map_4k(HHDM_BASE + pa, pa, flags);
}

void mmu_map_hhdm_2m(uint64_t pa, uint64_t flags)
{
    if (pa >= HHDM_SIZE) panic("ARM MMU: HHDM overflow");
    mmu_map_2m(HHDM_BASE + pa, pa, flags);
}

void mmu_map_hhdm_range(uint64_t pa, uint64_t length, uint64_t flags)
{
    if (!length) return;
    if (pa >= HHDM_SIZE || length > HHDM_SIZE - pa) panic("ARM MMU: HHDM overflow");
    uint64_t end = (pa + length - 1) & ~4095ULL;
    for (uint64_t page = pa & ~4095ULL;; page += PAGE_SIZE_4K) {
        mmu_map_hhdm_4k(page, flags);
        if (page == end) break;
    }
}

bool virt_to_phys(uint64_t va, uint64_t* pa)
{
    if (va >= 0x800000000000ULL && va < HHDM_BASE) return false;
    page_table_t* current = va < HHDM_BASE ? low_root : &root;
    for (int shift = 39; shift >= 12; shift -= 9) {
        uint64_t entry = current->entries[(va >> shift) & 511];
        if (!(entry & 1)) return false;
        if (shift == 12 || (entry & 3) == 1) {
            uint64_t mask = (1ULL << shift) - 1;
            *pa = (entry & ADDR_MASK & ~mask) | (va & mask);
            return true;
        }
        current = table(entry);
    }
    return false;
}

void set_mmu(void)
{
    uint64_t high = mem_kernel_to_phys(&root);
    uint64_t low = mem_kernel_to_phys(&empty_low);
    __asm__ volatile("dsb sy; msr ttbr1_el1, %0; msr ttbr0_el1, %1; isb; "
                     "tlbi vmalle1; dsb sy; isb" :: "r"(high), "r"(low) : "memory");
    active = true; /* No low/identity mappings remain. */
}

void prefill_PML4(void) { }

bool rpi_user_translate(uint64_t va, bool write, uint64_t* pa)
{
    if (!va || va >= 0x800000000000ULL) return false;
    page_table_t* current = low_root;
    for (int shift = 39; shift >= 12; shift -= 9) {
        uint64_t entry = current->entries[(va >> shift) & 511];
        if (!(entry & 1)) return false;
        if (shift == 12) {
            if ((entry & 3) != 3 || !(entry & (1ULL << 6)) ||
                (write && (entry & (1ULL << 7)))) return false;
            *pa = (entry & ADDR_MASK) | (va & 4095);
            return true;
        }
        if ((entry & 3) != 3) return false; /* intermediate: must be a table */
        current = table(entry);
    }
    return false;
}

static void free_user_tables(page_table_t* current, int level)
{
    for (unsigned i = 0; i < 512; i++) {
        uint64_t entry = current->entries[i];
        if (level < 3 && (entry & 3) == 3) {
            free_user_tables(table(entry), level + 1);
            mem_free_page(entry & ADDR_MASK);
        }
        current->entries[i] = 0; /* Leaf RAM is owned by the program's VMM regions. */
    }
}

page_table_t* mmu_get_default_address_space(void) { return &empty_low; }

page_table_t* mmu_create_address_space(void)
{
    return mem_phys_to_virt(mem_alloc_page());
}

void mmu_set_address_space(page_table_t* address_space)
{
    if (address_space == low_root) return;
    uint64_t low = address_space == &empty_low ? mem_kernel_to_phys(&empty_low) :
                   (uint64_t)address_space - HHDM_BASE;
    low_root = address_space;
    __asm__ volatile("dsb ishst; msr ttbr0_el1, %0; isb; "
                     "tlbi aside1, xzr; dsb ish; isb" :: "r"(low) : "memory");
}

void mmu_destroy_adress_spece(page_table_t* address_space)
{
    if (address_space == &empty_low) return;
    if (low_root == address_space) mmu_set_address_space(&empty_low);
    free_user_tables(address_space, 0);
    mem_free_page((uint64_t)address_space - HHDM_BASE);
}
#endif
