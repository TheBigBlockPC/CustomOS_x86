#ifdef PLATFORM_RPI
/* BCM2711's single PCIe root port and its wired Pi 4B USB endpoint (01:00.0).
 * Register definitions: upstream Linux/U-Boot pcie-brcmstb. No ACPI/ECAM on Pi.
 * CPU MMIO 0x600000000 -> PCI 0xc0000000; inbound PCI DMA 0 -> RAM 0.
 * The one-GiB inbound window covers all RAM managed by this initial Pi port. */
#include "rpi.h"
#include "../../pcie.h"
#include "../../paging.h"
#include "../../console.h"
#include "../../util.h"

#define HOST_BASE 0xfd500000ULL
#define MMIO_CPU 0x600000000ULL
#define MMIO_BUS 0xc0000000ULL
#define DMA_BUS 0ULL
#define WINDOW_SIZE 0x40000000ULL
#define ENDPOINT_ID 0x100u
#define CFG_DATA 0x8000
#define CFG_INDEX 0x9000
#define SW_INIT 0x9210
#define MISC_CTRL 0x4008
#define LINK_STATUS 0x4068
#define MMIO_FLAGS (PAGE_RW | PAGE_NX | PAGE_UC)

static bool link_ready;
static uint64_t bar_size;

static uint32_t host_read(uint32_t offset)
{
    uint32_t value = *rpi_reg(HOST_BASE + offset);
    platform_dma_barrier();
    return value;
}

static void host_write(uint32_t offset, uint32_t value)
{
    platform_dma_barrier();
    *rpi_reg(HOST_BASE + offset) = value;
    platform_dma_barrier();
}

static void host_update(uint32_t offset, uint32_t clear, uint32_t set)
{
    host_write(offset, (host_read(offset) & ~clear) | set);
}

static bool link_up(void)
{
    uint32_t status = host_read(LINK_STATUS);
    return status != 0xffffffffu && (status & 0xb0) == 0xb0; /* RC, PHY, DL. */
}

/* Never issue endpoint configuration accesses while the link is down: the
 * BCM2711 otherwise raises a synchronous external abort on the ARM CPU. */
static uint32_t config_read(uint32_t offset)
{
    if (!link_ready || !link_up()) return 0xffffffffu;
    host_write(CFG_INDEX, 1u << 20);
    return host_read(CFG_DATA + offset);
}

static void config_write(uint32_t offset, uint32_t value)
{
    if (!link_ready || !link_up()) return;
    host_write(CFG_INDEX, 1u << 20);
    host_write(CFG_DATA + offset, value);
}

uint64_t pcie_dma_address(uint64_t physical)
{
    return physical < WINDOW_SIZE ? physical + DMA_BUS : UINT64_MAX;
}

uint64_t pcie_dma_to_phys(uint64_t address)
{
    return address - DMA_BUS < WINDOW_SIZE ? address - DMA_BUS : UINT64_MAX;
}

static bool assign_usb_bar(void)
{
    uint32_t command = config_read(4) & 0xffff;
    config_write(4, command & ~7u); /* Stop bus mastering/decoding during sizing. */
    uint32_t low = config_read(0x10), high = config_read(0x14);
    uint32_t type = (low >> 1) & 3;
    if ((low & 1) || (type != 0 && type != 2)) return false;
    config_write(0x10, 0xffffffffu);
    if (type == 2) config_write(0x14, 0xffffffffu);
    uint64_t mask = config_read(0x10) & ~15u;
    mask |= type == 2 ? (uint64_t)config_read(0x14) << 32 : 0xffffffff00000000ULL;
    config_write(0x10, low);
    if (type == 2) config_write(0x14, high);
    bar_size = ~mask + 1;
    if (bar_size < PAGE_SIZE || bar_size > 0x100000 || (bar_size & (bar_size - 1)))
        return false;
    config_write(0x10, (uint32_t)MMIO_BUS | (low & 15));
    if (type == 2) config_write(0x14, 0);
    config_write(4, (command | 6u | (1u << 10)) & ~1u); /* MEM, master, no INTx. */
    return (config_read(0x10) & ~15u) == MMIO_BUS;
}

void pci_init(void)
{
    link_ready = false;
    bar_size = 0;
    mmu_map_hhdm_range(HOST_BASE, 0xa000, MMIO_FLAGS);
    /* Firmware can leave the bridge in reset on SD boot. Configuration-space
     * reads (including the vendor ID) are not a valid presence probe yet. */
    con_write("Pi PCIe: resetting bridge\n", 0x07);
    host_update(SW_INIT, 0, 3);
    rpi_delay_us(100);
    host_update(SW_INIT, 2, 0);
    host_update(0x4204, 1u << 27, 0); /* Power the SerDes. */
    rpi_delay_us(100);
    host_update(MISC_CTRL, 0xf8300000u, 0x3000u | (15u << 27));
    host_write(0x4034, (uint32_t)DMA_BUS | 15u); /* BAR2: 1 GiB inbound. */
    host_write(0x4038, 0);
    host_update(0x402c, 31, 0); /* Disable inbound BAR1/BAR3. */
    host_update(0x403c, 31, 0);
    host_write(0x4510, 0xffffffffu); /* Mask MSI; xHCI runs by polling. */
    host_write(0x4508, 0xffffffffu);
    host_update(0x00bc, 15, 2); /* Advertise/target Gen2 (Pi 4 maximum). */
    host_update(0x00dc, 15, 2);

    /* One outbound window; CPU base/limit fields are in units of one MiB. */
    host_write(0x400c, (uint32_t)MMIO_BUS);
    host_write(0x4010, 0);
    host_write(0x4070, 0x3ff00000);
    host_write(0x4080, 6);
    host_write(0x4084, 6);
    for (unsigned i = 1; i < 4; i++) {
        host_write(0x4070 + i * 4, 0x0000fff0); /* base > limit: disabled. */
        host_write(0x4080 + i * 8, 0);
        host_write(0x4084 + i * 8, 0);
    }
    con_write("Pi PCIe: training link\n", 0x07);
    host_update(SW_INIT, 1, 0); /* Release PERST#. */
    rpi_delay_us(100000);
    uint64_t start = rpi_micros();
    while (!link_up()) {
        if (rpi_micros() - start >= 1000000) {
            con_write("Pi PCIe link down; status=", 0x04);
            print_uint64(host_read(LINK_STATUS));
            con_write("\n", 0x04);
            return;
        }
        rpi_delay_us(1000);
    }
    uint32_t host_id = host_read(0);
    if ((host_id & 0xffff) != 0x14e4) {
        con_write("Pi PCIe host unavailable after reset; ID=", 0x04);
        print_uint64(host_id);
        con_write("\n", 0x04);
        return;
    }
    con_write("Pi PCIe: configuring USB endpoint\n", 0x07);
    host_update(0x0188, 12, 0); /* Little-endian inbound accesses. */
    host_update(0x043c, 0xffffff, 0x060400); /* PCI-to-PCI bridge class. */
    host_update(0x04dc, 0xc00, 0); /* No ASPM/CLKREQ power management. */
    host_write(0x18, 0x00010100); /* Primary 0, secondary/subordinate 1. */
    host_write(0x20, 0xc000c000); /* Non-prefetchable PCI memory: c0000000-c00fffff. */
    host_write(0x24, 0x0000fff0); /* Disable prefetchable window. */
    host_write(0x28, 0);
    host_write(0x2c, 0);
    host_write(4, (host_read(4) & 0xffff) | 6u | (1u << 10));
    link_ready = true;
    uint32_t vendor_device = config_read(0);
    if (vendor_device == 0xffffffffu || (config_read(8) >> 8) != 0x0c0330 ||
        !assign_usb_bar()) {
        link_ready = false;
        con_write("Pi PCIe: no usable xHCI endpoint\n", 0x04);
        return;
    }
    if (vendor_device == 0x34831106 && !rpi_xhci_firmware_init()) {
        link_ready = false;
        con_write("Pi VL805 firmware initialization failed\n", 0x04);
        return;
    }
    con_write("Pi PCIe USB host ready\n", 0x02);
}

uint32_t pcie_find_device(uint8_t class_code, uint8_t subclass, uint8_t prog_if,
                          uint32_t after)
{
    if (!link_ready || !bar_size ||
        (after != PCIE_NO_DEVICE && after >= ENDPOINT_ID)) return PCIE_NO_DEVICE;
    uint32_t requested = (uint32_t)class_code << 16 | (uint32_t)subclass << 8 | prog_if;
    return (config_read(8) >> 8) == requested ? ENDPOINT_ID : PCIE_NO_DEVICE;
}

uint64_t pcie_get_device_bar(uint32_t id, uint8_t bar)
{
    if (!link_ready || id != ENDPOINT_ID || bar || !bar_size || !link_up()) return 0;
    if ((config_read(0x10) & ~15u) != MMIO_BUS) return 0;
    mmu_map_hhdm_range(MMIO_CPU, bar_size, MMIO_FLAGS);
    return MMIO_CPU;
}
#endif
