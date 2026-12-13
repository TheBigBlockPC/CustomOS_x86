#include "core.h"

enum {
    GENET = 0xfd580000,
    SYS_PORT = 0x004,
    RX_FLUSH = 0x008,
    RGMII = 0x08c,
    UMAC_CMD = 0x808,
    MAC_HI = 0x80c,
    MAC_LO = 0x810,
    UMAC_MAX_FRAME = 0x814,
    TX_FLUSH = 0xb34,
    MDIO = 0xe14,
    RX_DMA_CTL = 0x3044,
    TX_DESC = 0x4000,
    TX_RING = 0x5000,
    TX_CONS = TX_RING + 8,
    TX_PROD = TX_RING + 12,
    TX_RING_CFG = 0x5040,
    TX_DMA_CTL = 0x5044,
    TX_BURST = 0x504c,
    TX_DESCRIPTORS = 256,
    WIDTH = 640,
    HEIGHT = 480,
    CHUNK = 1440,
    HEADER = 36,
    TX_BATCH = 32,
    FRAME_BYTES = WIDTH * HEIGHT * 3,
};

#define REG(address) (*(volatile uint32_t *)(uintptr_t)(address))
#define MAC(offset) REG(GENET + (offset))

volatile struct debug_scanout debug_scanout;
static uint8_t snapshot[FRAME_BYTES] __attribute__((aligned(64)));
struct tx_header {
    uint8_t bytes[HEADER];
} __attribute__((aligned(64)));

static volatile struct tx_header headers[TX_BATCH];
static uint8_t header[HEADER];
static bool reset_armed;

_Static_assert(FRAME_BYTES % CHUNK == 0, "frame must have whole Ethernet chunks");
_Static_assert(2 * TX_BATCH < TX_DESCRIPTORS, "DMA batch must fit in the ring");

static uint32_t micros(void)
{
    return REG(0xfe003004); /* BCM system timer low word. */
}

static void poll_reset(void)
{
    if (!(REG(0xfe200034) & (1u << 17))) {
        reset_armed = true;
        return;
    }
    if (!reset_armed) return;

    REG(0xfe100024) = 0x5a00000a; /* PM_WDOG */
    REG(0xfe10001c) = (REG(0xfe10001c) & 0x00ffffcf) | 0x5a000020;
    __asm__ volatile("dsb sy" ::: "memory");
    for (;;) __asm__ volatile("wfe");
}

static void delay(uint32_t duration)
{
    uint32_t start = micros();
    while (micros() - start < duration) poll_reset();
}

static int phy_read(unsigned reg)
{
    uint32_t request = (2u << 26) | (1u << 21) | (reg << 16);
    MAC(MDIO) = request;
    MAC(MDIO) = request | (1u << 29);
    uint32_t start = micros();
    uint32_t value;
    do {
        poll_reset();
        value = MAC(MDIO);
        if (micros() - start >= 2000) return -1;
    } while (value & (1u << 29));
    return value & (1u << 28) ? -1 : (int)(value & 0xffff);
}

static bool configure_mac_link(void)
{
    phy_read(1);                  /* Link status is latched low. */
    int status = phy_read(1);
    int control = phy_read(0);
    if (status < 0 || control < 0 || !(status & 4)) return false;

    unsigned speed = (control & 0x40) ? 2 : (control & 0x2000) ? 1 : 0;
    bool full = control & 0x100;
    if (control & 0x1000) {
        if (!(status & 0x20)) return false;
        int gigabit = phy_read(9);
        int partner_gigabit = phy_read(10);
        int advertise = phy_read(4);
        int partner = phy_read(5);
        if (gigabit < 0 || partner_gigabit < 0 || advertise < 0 || partner < 0)
            return false;
        unsigned common = (unsigned)advertise & (unsigned)partner;
        unsigned gigabit_common = ((unsigned)gigabit << 2) & (unsigned)partner_gigabit;
        speed = gigabit_common & 0xc00 ? 2 : common & 0x180 ? 1 : 0;
        full = speed == 2 ? (gigabit_common & 0x800) :
               speed == 1 ? (common & 0x100) : (common & 0x40);
    }

    /* Pi 4's BCM54213PE provides RX skew (rgmii-rxid). */
    MAC(RGMII) = (MAC(RGMII) & ~(1u << 5)) | (1u << 16) | (1u << 6) | (1u << 4);
    MAC(UMAC_CMD) = (speed << 2) | (full ? 0 : (1u << 10)) | 1;
    return true;
}

static void init_transmitter(void)
{
    uint32_t mac_hi = MAC(MAC_HI), mac_lo = MAC(MAC_LO);
    if (!mac_hi && !mac_lo) {
        mac_hi = 0x02434f53;      /* Local source address if firmware left none. */
        mac_lo = 3;
    }
    for (unsigned i = 0; i < 6; i++) header[i] = 0xff;
    for (unsigned i = 0; i < 4; i++) header[6 + i] = mac_hi >> (24 - 8 * i);
    header[10] = mac_lo >> 8;
    header[11] = mac_lo;

    MAC(TX_DMA_CTL) = 0;
    MAC(RX_DMA_CTL) = 0;
    MAC(TX_FLUSH) = 1;
    delay(10);
    MAC(TX_FLUSH) = 0;
    MAC(RX_FLUSH) = 2;
    delay(10);
    MAC(RX_FLUSH) = 0;
    delay(10);
    MAC(UMAC_CMD) = (1u << 13) | (1u << 15);
    delay(2);
    MAC(UMAC_CMD) = 0;
    MAC(UMAC_MAX_FRAME) = 1536;
    MAC(MAC_HI) = mac_hi;
    MAC(MAC_LO) = mac_lo;
    MAC(SYS_PORT) = 3;           /* External gigabit PHY. */
    MAC(TX_BURST) = 8;
    MAC(TX_RING + 0x14) = 0;      /* Descriptor ring start, in words. */
    MAC(TX_RING + 0x18) = 0;
    MAC(TX_RING + 0x1c) = TX_DESCRIPTORS * 3 - 1;
    MAC(TX_RING + 0x20) = 0;
    unsigned consumer = MAC(TX_CONS) & 0xffff;
    unsigned pointer = (consumer % TX_DESCRIPTORS) * 3;
    MAC(TX_RING) = pointer;       /* Read pointer. */
    MAC(TX_RING + 4) = 0;
    MAC(TX_RING + 0x2c) = pointer; /* Write pointer. */
    MAC(TX_RING + 0x30) = 0;
    MAC(TX_PROD) = consumer;
    MAC(TX_RING + 0x24) = 1;      /* Completion threshold. */
    MAC(TX_RING + 0x28) = 0;      /* Flow period. */
    MAC(TX_RING + 0x10) = (TX_DESCRIPTORS << 16) | 2048;
    MAC(TX_RING_CFG) = 1u << 16;
    MAC(TX_DMA_CTL) = (1u << 17) | 1;
}

static void put16(volatile uint8_t *bytes, unsigned offset, unsigned value)
{
    bytes[offset] = value >> 8;
    bytes[offset + 1] = value;
}

static void put32(volatile uint8_t *bytes, unsigned offset, uint32_t value)
{
    put16(bytes, offset, value >> 16);
    put16(bytes, offset + 2, value);
}

static void write_descriptor(unsigned producer, uintptr_t address, unsigned size, unsigned flags)
{
    unsigned descriptor = TX_DESC + (producer % TX_DESCRIPTORS) * 12;
    MAC(descriptor + 4) = address;
    MAC(descriptor + 8) = 0;
    MAC(descriptor) = (size << 16) | (0x3fu << 7) | 0x40 | flags;
}

static bool transmit_frame(void)
{
    unsigned producer = MAC(TX_PROD) & 0xffff;
    for (unsigned offset = 0; offset < FRAME_BYTES;) {
        unsigned count = 0;
        while (count < TX_BATCH && offset < FRAME_BYTES) {
            volatile uint8_t *bytes = headers[count++].bytes;
            for (unsigned i = 0; i < HEADER; i++) bytes[i] = header[i];
            put32(bytes, 30, offset);
            // GENET joins the header and snapshot slice into one Ethernet packet.
            write_descriptor(producer++, (uintptr_t)bytes, HEADER, 0x2000);
            write_descriptor(producer++, (uintptr_t)&snapshot[offset], CHUNK, 0x4000);
            producer &= 0xffff;
            offset += CHUNK;
            poll_reset();
        }

        /* Publish the batch together. Reuse its buffers only after DMA consumes it. */
        __asm__ volatile("dsb sy" ::: "memory");
        MAC(TX_PROD) = producer;
        uint32_t start = micros();
        while ((MAC(TX_CONS) & 0xffff) != producer) {
            poll_reset();
            if (micros() - start >= 100000) return false;
        }
    }
    return true;
}

static inline void capture_pixel(uint8_t *out, uint32_t pixel, unsigned red)
{
    out[0] = pixel >> red;
    out[1] = pixel >> 8;
    out[2] = pixel >> (16 - red);
}

static void capture(uint32_t address)
{
    uint32_t stride = debug_scanout.stride;
    unsigned red = debug_scanout.red_low ? 0 : 16;
    uint8_t *out = snapshot;
    bool aligned = !((address | stride) & 7);
    for (unsigned y = 0; y < HEIGHT; y++) {
        uintptr_t row = address + y * stride;
        if (aligned) {
            const volatile uint64_t *pairs = (const volatile uint64_t *)row;
            for (unsigned x = 0; x < WIDTH / 2; x++, out += 6) {
                uint64_t pair = pairs[x];
                capture_pixel(out, pair, red);
                capture_pixel(out + 3, pair >> 32, red);
            }
        } else {
            const volatile uint32_t *pixels = (const volatile uint32_t *)row;
            for (unsigned x = 0; x < WIDTH; x++, out += 3)
                capture_pixel(out, pixels[x], red);
        }
        poll_reset();
    }
}

__attribute__((noreturn)) void debug_main(void)
{
    reset_armed = false;
    while (!debug_scanout.address) poll_reset();
    __asm__ volatile("dmb sy" ::: "memory");

    init_transmitter();
    put16(header, 12, 0x88b5);            /* IEEE local experimental EtherType. */
    put32(header, 14, 0x434f5331);        /* COS1 */
    put32(header, 18, micros());         /* Stream ID changes across boots. */
    put16(header, 26, WIDTH);
    put16(header, 28, HEIGHT);
    put16(header, 34, CHUNK);

    uint32_t frame = 0;
    for (;;) {
        if (!configure_mac_link()) {
            delay(100000);
            continue;
        }

        capture(debug_scanout.address);
        put32(header, 22, ++frame);
        if (!transmit_frame()) init_transmitter();
    }
}
