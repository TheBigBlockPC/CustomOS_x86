#include "platform.h"
#include "block_storage.h"
#include "console.h"
#ifdef PLATFORM_RPI
#include "drivers/emmc.h"
#else
#include "drivers/nvme.h"
#include "drivers/sata.h"
#endif

static uint8_t* (*read_block)(uint8_t, uint64_t);

void block_storage_init(void)
{
    read_block = 0;
#ifdef PLATFORM_RPI
    emmc_driver_init();
    if (emmc_read_block(0, 0)) read_block = emmc_read_block;
#else
#ifndef DISABLE_NVME
    nvme_driver_init();
    if (nvme_read_block(0, 0)) read_block = nvme_read_block;
#endif
    if (!read_block) {
        sata_driver_init();
        if (sata_read_block(0, 0)) read_block = sata_read_block;
    }
#endif
    if (!read_block) con_write("No usable storage drive\n", 0x04);
}

uint8_t* block_storage_read_block(uint8_t drive_index, uint64_t lba)
{
    if (drive_index || !read_block) return 0;
    return read_block(drive_index, lba);
}
