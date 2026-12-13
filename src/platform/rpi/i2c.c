#include "i2c.h"
#include "rpi.h"

#define BSC1 (RPI_PERIPHERALS + 0x804000)

enum bsc_register {
    BSC_CONTROL, BSC_STATUS, BSC_LENGTH, BSC_ADDRESS, BSC_FIFO,
    BSC_DIVIDER, BSC_DELAY, BSC_STRETCH
};

#define BSC_ENABLE (1u << 15)
#define BSC_START  (1u << 7)
#define BSC_CLEAR  (1u << 4)
#define BSC_READ   (1u << 0)
#define BSC_CLKT   (1u << 9)
#define BSC_ERR    (1u << 8)
#define BSC_RXD    (1u << 5)
#define BSC_TXD    (1u << 4)
#define BSC_DONE   (1u << 1)

static void reset_controller(volatile uint32_t* bsc)
{
    bsc[BSC_CONTROL] = BSC_CLEAR;
    bsc[BSC_STATUS] = BSC_CLKT | BSC_ERR | BSC_DONE;
}

void rpi_i2c_init(void)
{
    /* ALT0 routes SDA1 and SCL1. The Pi board provides 3.3 V pull-ups. */
    volatile uint32_t* select = rpi_reg(RPI_PERIPHERALS + 0x200000);
    *select = (*select & ~((7u << 6) | (7u << 9))) | (4u << 6) | (4u << 9);
    *rpi_reg(RPI_PERIPHERALS + 0x2000e4) &= ~((3u << 4) | (3u << 6));

    /* Use the maximum CORE rate so clock changes cannot overspeed the bus. */
    uint32_t rate = rpi_clock_max_rate(4);
    if (!rate) rate = 500000000;
    const uint32_t bus_hz = 100000;
    uint32_t divider = 2 * ((rate + 2ULL * bus_hz - 1) / (2 * bus_hz));

    volatile uint32_t* bsc = rpi_reg(BSC1);
    reset_controller(bsc);
    bsc[BSC_DIVIDER] = divider;
    bsc[BSC_DELAY] = (divider / 16) << 16 | divider / 4;
    bsc[BSC_STRETCH] = 64;
}

static bool transfer(uint8_t address, uint8_t* rx, const uint8_t* tx, uint32_t size)
{
    if (address > 0x7f || !size || size > 0xffff || (!rx && !tx)) return false;

    volatile uint32_t* bsc = rpi_reg(BSC1);
    bsc[BSC_ADDRESS] = address;
    bsc[BSC_LENGTH] = size;
    bsc[BSC_CONTROL] = BSC_ENABLE | BSC_START | (rx ? BSC_READ : 0);

    /* Allow for a slower core clock and bounded clock stretching. */
    uint64_t timeout = 10000 + (size + 1) * 400ULL;
    uint64_t start = rpi_micros();
    uint32_t transferred = 0;
    bool ok = false;
    do {
        uint32_t status = bsc[BSC_STATUS];
        if (status & (BSC_CLKT | BSC_ERR)) break;
        if (rx && transferred < size && (status & BSC_RXD)) {
            rx[transferred++] = bsc[BSC_FIFO];
        } else if (status & BSC_DONE) {
            ok = transferred == size && bsc[BSC_LENGTH] == 0;
            break;
        } else if (tx && transferred < size && (status & BSC_TXD)) {
            bsc[BSC_FIFO] = tx[transferred++];
        }
    } while (rpi_micros() - start < timeout);
    reset_controller(bsc);
    return ok;
}

bool rpi_i2c_read(uint8_t address, uint8_t* data, uint32_t size)
{
    return transfer(address, data, 0, size);
}

bool rpi_i2c_write(uint8_t address, const uint8_t* data, uint32_t size)
{
    return transfer(address, 0, data, size);
}
