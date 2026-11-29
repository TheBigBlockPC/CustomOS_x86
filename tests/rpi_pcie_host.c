/* Host model for the actual Pi PCIe setup. Only MMIO and time are substituted.
 * Root config is inaccessible until bridge reset/SerDes bring-up completes;
 * endpoint config is inaccessible until the link is up. */
#include "types.h"
extern int printf(const char*, ...);
extern void exit(int) __attribute__((noreturn));
static int checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static uint32_t host_read(uint32_t offset);
static void host_write(uint32_t offset, uint32_t value);
#include "rpi_pcie_model.inc"

static uint32_t registers[0xa000 / 4], config[1024];
static uint64_t clock_us;
static uint64_t serdes_ready_at;
static unsigned config_accesses, notifications, mappings;
static bool can_link, firmware_ok, probe_low, probe_high;
static uint32_t sizing_mask;

static void check_root_config(uint32_t offset)
{
    if (offset >= 0x1000) return;
    CHECK(!(registers[SW_INIT / 4] & 2));
    CHECK(!(registers[0x4204 / 4] & (1u << 27)));
    CHECK(clock_us >= serdes_ready_at);
}

static uint32_t host_read(uint32_t offset)
{
    CHECK(!(offset & 3) && offset < 0xa000);
    check_root_config(offset);
    if (offset == 0) CHECK((registers[LINK_STATUS / 4] & 0xb0) == 0xb0);
    if (offset >= CFG_DATA && offset < CFG_DATA + 4096) {
        CHECK((registers[LINK_STATUS / 4] & 0x30) == 0x30);
        CHECK(registers[CFG_INDEX / 4] == 0x100000);
        config_accesses++;
        unsigned index = (offset - CFG_DATA) / 4;
        if (index == 4 && probe_low) return sizing_mask;
        if (index == 5 && probe_high) return 0xffffffffu;
        return config[index];
    }
    return registers[offset / 4];
}

static void host_write(uint32_t offset, uint32_t value)
{
    CHECK(!(offset & 3) && offset < 0xa000);
    check_root_config(offset);
    if (offset >= CFG_DATA && offset < CFG_DATA + 4096) {
        CHECK((registers[LINK_STATUS / 4] & 0x30) == 0x30);
        CHECK(registers[CFG_INDEX / 4] == 0x100000);
        config_accesses++;
        unsigned index = (offset - CFG_DATA) / 4;
        if (index == 4) { probe_low = value == 0xffffffffu; if (probe_low) return; }
        if (index == 5) { probe_high = value == 0xffffffffu; if (probe_high) return; }
        config[index] = value;
        return;
    }
    if (offset == 0x4204 && (registers[offset / 4] & (1u << 27)) &&
        !(value & (1u << 27))) serdes_ready_at = clock_us + 100;
    registers[offset / 4] = value;
    if (offset == SW_INIT)
        registers[LINK_STATUS / 4] = 0x80 | (!(value & 1) && can_link ? 0x30 : 0);
}

void rpi_delay_us(uint64_t us) { clock_us += us; }
uint64_t rpi_micros(void) { return clock_us++; }
void con_write(char* text, uint8_t color) { (void)text; (void)color; }
void print_uint64(uint64_t value) { (void)value; }
void mmu_map_hhdm_range(uint64_t physical, uint64_t length, uint64_t flags)
{
    CHECK(physical == HOST_BASE || physical == MMIO_CPU);
    CHECK(length > 0 && length <= 0x10000);
    CHECK(flags == (PAGE_RW | PAGE_NX | PAGE_UC));
    mappings++;
}
bool rpi_xhci_firmware_init(void)
{
    CHECK(config[4] == 0xc0000004);
    CHECK((config[1] & 6) == 6);
    CHECK(registers[0x18 / 4] == 0x10100);
    notifications++;
    return firmware_ok;
}

static void reset(void)
{
    for (unsigned i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) registers[i] = 0;
    for (unsigned i = 0; i < 1024; i++) config[i] = 0;
    registers[0] = 0x271114e4;
    registers[SW_INIT / 4] = 3;
    registers[0x4204 / 4] = 1u << 27;
    registers[LINK_STATUS / 4] = 0x80;
    config[0] = 0x34831106;
    config[2] = 0x0c033001;
    config[4] = 4; /* 64-bit MMIO BAR. */
    sizing_mask = 0xffff0004;
    can_link = firmware_ok = true;
    probe_low = probe_high = false;
    clock_us = config_accesses = notifications = mappings = 0;
    serdes_ready_at = UINT64_MAX;
}

int main(void)
{
    reset();
    pci_init();
    CHECK(link_ready && notifications == 1);
    CHECK(registers[0x4034 / 4] == 15); /* 1 GiB DMA window at bus/CPU zero. */
    CHECK(registers[0x400c / 4] == 0xc0000000);
    CHECK(registers[0x4070 / 4] == 0x3ff00000);
    CHECK(registers[0x4080 / 4] == 6 && registers[0x4084 / 4] == 6);
    CHECK(registers[0x20 / 4] == 0xc000c000);
    CHECK((config[1] & 0x407) == 0x406); /* MEM/master, INTx disabled, I/O disabled. */
    CHECK(pcie_find_device(12, 3, 48, PCIE_NO_DEVICE) == 0x100);
    CHECK(pcie_find_device(12, 3, 48, 0x100) == PCIE_NO_DEVICE);
    CHECK(pcie_find_device(1, 8, 2, PCIE_NO_DEVICE) == PCIE_NO_DEVICE);
    CHECK(pcie_get_device_bar(0x100, 0) == 0x600000000ULL);
    CHECK(pcie_get_device_bar(0x100, 1) == 0);
    CHECK(pcie_get_device_bar(PCIE_NO_DEVICE, 0) == 0);
    CHECK(pcie_dma_address(0x01000000) == 0x01000000);
    CHECK(pcie_dma_address(0x3fffffff) == 0x3fffffff);
    CHECK(pcie_dma_address(0x40000000) == UINT64_MAX);
    CHECK(pcie_dma_to_phys(0x01000000) == 0x01000000);
    CHECK(pcie_dma_to_phys(0xc0000000) == UINT64_MAX);
    registers[LINK_STATUS / 4] = 0x80;
    unsigned before = config_accesses;
    CHECK(pcie_get_device_bar(0x100, 0) == 0);
    CHECK(pcie_find_device(12, 3, 48, PCIE_NO_DEVICE) == PCIE_NO_DEVICE);
    CHECK(config_accesses == before);

    /* Firmware may also hand over an already powered, trained bridge. */
    reset();
    registers[SW_INIT / 4] = 0;
    registers[0x4204 / 4] = 0;
    registers[LINK_STATUS / 4] = 0xb0;
    serdes_ready_at = 0;
    pci_init();
    CHECK(link_ready && notifications == 1);

    reset(); can_link = false;
    pci_init();
    CHECK(!link_ready && !config_accesses && !notifications);
    CHECK(clock_us >= 1100000 && clock_us < 1200000);
    reset(); firmware_ok = false;
    pci_init();
    CHECK(!link_ready && notifications == 1);
    reset(); config[2] = 0x01080201;
    pci_init();
    CHECK(!link_ready && !notifications);
    reset(); sizing_mask = 0xfffff804;
    pci_init();
    CHECK(!link_ready && !notifications);
    reset(); registers[0] = 0xffffffffu;
    pci_init();
    CHECK(!link_ready && !config_accesses);
    reset(); config[0] = 0x000d1b36; /* Generic xHCI needs no VL805 firmware load. */
    pci_init();
    CHECK(link_ready && !notifications);
    printf("PASS: %d Pi PCIe window, BAR, DMA, firmware and link-failure checks\n", checks);
    return 0;
}
