#ifdef PLATFORM_RPI
#include "emmc.h"
#include "../platform/rpi/rpi.h"
#include "../console.h"

#define EMMC_BASE (RPI_PERIPHERALS + 0x340000)
#define REG(offset) (*rpi_reg(EMMC_BASE + (offset)))
#define BLKSIZECNT 0x04
#define ARG1       0x08
#define CMDTM      0x0c
#define RESP0      0x10
#define DATA       0x20
#define STATUS     0x24
#define CONTROL0   0x28
#define CONTROL1   0x2c
#define INTERRUPT  0x30
#define IRPT_MASK  0x34
#define IRPT_EN    0x38
#define CAP0       0x40
#define RSP_NONE   0u
#define RSP_136    (1u << 16)
#define RSP_48     (2u << 16)
#define RSP_BUSY   (3u << 16)
#define CHECK_CRC  (1u << 19)
#define CHECK_IDX  (1u << 20)
#define CMD_DATA   (1u << 21)
#define MULTI_BLOCK (1u << 5)
#define READ_DATA  (1u << 4)
#define AUTO_CMD12 (1u << 2)
#define BLOCK_COUNT_ENABLE (1u << 1)
#define IRQ_ERROR  0xffff8000u
#define R1_ERRORS  0xfdffe008u

static uint8_t page[4096] __attribute__((aligned(4096)));
static bool ready, high_capacity;
static uint64_t sectors;
static uint32_t base_clock;

static bool wait_register(unsigned offset, uint32_t mask, uint32_t wanted,
                          uint64_t timeout)
{
    uint64_t start = rpi_micros();
    do {
        if ((REG(offset) & mask) == wanted) return true;
        __asm__ volatile("yield");
    } while (rpi_micros() - start < timeout);
    return false;
}

static bool wait_interrupt(uint32_t mask, uint64_t timeout)
{
    uint64_t start = rpi_micros();
    do {
        uint32_t status = REG(INTERRUPT);
        if (status & IRQ_ERROR) return false;
        if (status & mask) {
            REG(INTERRUPT) = mask;
            return true;
        }
    } while (rpi_micros() - start < timeout);
    return false;
}

static bool reset_lines(void)
{
    REG(CONTROL1) |= (3u << 25) | 5u;
    if (!wait_register(CONTROL1, 3u << 25, 0, 100000)) return false;
    REG(INTERRUPT) = 0xffffffffu;
    return true;
}

static bool set_clock(uint32_t frequency)
{
    if (!wait_register(STATUS, 3, 0, 100000)) return false;
    REG(CONTROL1) &= ~4u;
    /* SDHCI v3 divided clock: base / (2 * divisor), ten-bit divisor. */
    uint32_t divisor = (base_clock + 2 * frequency - 1) / (2 * frequency);
    if (!divisor) divisor = 1;
    if (divisor > 1023) return false;
    REG(CONTROL1) = (REG(CONTROL1) & ~0xffe0u) |
                   ((divisor & 0xff) << 8) | ((divisor & 0x300) >> 2) | 1;
    if (!wait_register(CONTROL1, 2, 2, 100000)) return false;
    REG(CONTROL1) |= 4;
    rpi_delay_us(2000);
    return true;
}

static bool command(unsigned index, uint32_t argument, uint32_t flags)
{
    uint32_t inhibit = 1;
    if ((flags & CMD_DATA) || (flags & (3u << 16)) == RSP_BUSY) inhibit |= 2;
    if (!wait_register(STATUS, inhibit, 0, 1000000)) return false;
    REG(INTERRUPT) = 0xffffffffu;
    REG(ARG1) = argument;
    __asm__ volatile("dsb sy" ::: "memory");
    REG(CMDTM) = (index << 24) | flags;
    if (!wait_interrupt(1, 1000000)) return false;
    if ((flags & (3u << 16)) == RSP_BUSY && !wait_interrupt(2, 1000000)) return false;
    return true;
}

static bool r1(unsigned index, uint32_t argument, uint32_t extra)
{
    return command(index, argument, RSP_48 | CHECK_CRC | CHECK_IDX | extra) &&
           !(REG(RESP0) & R1_ERRORS);
}

static bool initialize(void)
{
    ready = false;
    sectors = 0;
    high_capacity = false;
    base_clock = rpi_clock_rate(12); /* Firmware EMMC2 clock ID. */
    if (!base_clock) base_clock = ((REG(CAP0) >> 8) & 0xff) * 1000000;
    if (!base_clock) return false;
    REG(CONTROL1) = 1u << 24;
    if (!wait_register(CONTROL1, 7u << 24, 0, 100000)) return false;
    REG(IRPT_EN) = 0; /* Poll status, never signal the CPU. */
    REG(IRPT_MASK) = 0xffffffffu;
    REG(INTERRUPT) = 0xffffffffu;
    REG(CONTROL0) = 0x0f00; /* 3.3V power, one-bit, no high-speed mode. */
    REG(CONTROL1) = 0xeu << 16; /* Data timeout. */
    if (!set_clock(400000)) return false;
    rpi_delay_us(10000);
    if (!command(0, 0, RSP_NONE)) return false;
    rpi_delay_us(2000);
    bool v2 = command(8, 0x1aa, RSP_48 | CHECK_CRC | CHECK_IDX);
    if (v2) {
        if ((REG(RESP0) & 0xfff) != 0x1aa) return false;
    } else if (!reset_lines()) return false; /* Legacy SDSC has no CMD8. */
    uint64_t start = rpi_micros();
    uint32_t ocr;
    do {
        if (!r1(55, 0, 0) ||
            !command(41, 0x00ff8000u | (v2 ? 1u << 30 : 0), RSP_48)) return false;
        ocr = REG(RESP0);
        if (ocr & (1u << 31)) break;
        rpi_delay_us(10000);
    } while (rpi_micros() - start < 3000000);
    if (!(ocr & (1u << 31))) return false;
    high_capacity = v2 && (ocr & (1u << 30));
    if (!command(2, 0, RSP_136 | CHECK_CRC) ||
        !command(3, 0, RSP_48 | CHECK_CRC | CHECK_IDX)) return false;
    uint32_t rca = REG(RESP0) & 0xffff0000u;
    if (!rca || (REG(RESP0) & 0xe000)) return false;
    if (!command(9, rca, RSP_136 | CHECK_CRC)) return false;
    /* SDHCI strips CRC/end bits from a 136-bit response; restore bit positions. */
    uint32_t csd0 = (REG(RESP0 + 12) << 8) | (REG(RESP0 + 8) >> 24);
    uint32_t csd1 = (REG(RESP0 + 8) << 8) | (REG(RESP0 + 4) >> 24);
    uint32_t csd2 = (REG(RESP0 + 4) << 8) | (REG(RESP0) >> 24);
    if ((csd0 >> 30) == 1 && high_capacity) {
        uint32_t size = ((csd1 & 0x3f) << 16) | (csd2 >> 16);
        sectors = ((uint64_t)size + 1) * 1024;
    } else if ((csd0 >> 30) == 0 && !high_capacity) {
        uint32_t size = ((csd1 & 0x3ff) << 2) | (csd2 >> 30);
        unsigned shift = ((csd2 >> 15) & 7) + 2 + ((csd1 >> 16) & 15);
        sectors = ((uint64_t)size + 1) << shift;
        sectors /= 512;
    } else return false;
    if (sectors < 8 || !command(7, rca, RSP_BUSY | CHECK_CRC | CHECK_IDX) ||
        (REG(RESP0) & R1_ERRORS)) return false;
    if (!high_capacity && !r1(16, 512, 0)) return false;
    /* Change the card first, then configure the host for four-bit transfers. */
    if (!r1(55, rca, 0) || !r1(6, 2, 0)) return false;
    REG(CONTROL0) |= 1u << 1;
    /* Use the default 3.3V signalling and speed grade. */
    if (!set_clock(25000000)) return false;
    ready = true;
    return true;
}

void emmc_driver_init(void)
{
    if (initialize()) con_write("EMMC2 SD ready\n", 0x02);
    else con_write("EMMC2 SD initialization failed\n", 0x04);
}

uint8_t* emmc_read_block(uint8_t drive_index, uint64_t lba)
{
    if (drive_index || !ready || lba >= sectors || sectors - lba < 8 ||
        (high_capacity ? lba + 7 > 0xffffffffULL : lba + 7 > 0xffffffffULL / 512)) return 0;
    REG(BLKSIZECNT) = (8u << 16) | 512;
    uint32_t argument = high_capacity ? lba : lba * 512;
    if (!r1(18, argument, CMD_DATA | READ_DATA | MULTI_BLOCK |
             BLOCK_COUNT_ENABLE | AUTO_CMD12)) goto failed;
    for (unsigned sector = 0; sector < 8; sector++) {
        if (!wait_interrupt(1u << 5, 1000000)) goto failed;
        uint32_t* destination = (uint32_t*)(page + sector * 512);
        for (unsigned word = 0; word < 128; word++) destination[word] = REG(DATA);
    }
    if (!wait_interrupt(2, 1000000)) goto failed;
    __asm__ volatile("dsb sy" ::: "memory");
    return page;
failed:
    reset_lines();
    ready = false; /* Do not return stale data or reuse a failed transfer. */
    con_write("EMMC2 SD read failed\n", 0x04);
    return 0;
}
#endif
