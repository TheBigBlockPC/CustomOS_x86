#ifndef EMMC_H
#define EMMC_H
#include "../types.h"

/* BCM2711 EMMC2/SDHCI host driving the Pi 4 microSD slot, polled PIO.
 * Supports SD v1/v2 SDSC, SDHC and SDXC at 3.3V in one-bit mode. */
void emmc_driver_init(void);
/* 512-byte LBA; reads eight sectors into a borrowed 4096-byte buffer. */
uint8_t* emmc_read_block(uint8_t drive_index, uint64_t lba);
#endif
