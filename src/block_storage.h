#ifndef BLOCK_STORAGE_H
#define BLOCK_STORAGE_H
#include "types.h"

void block_storage_init(void);
/* LBA uses the selected device's logical sectors (512 bytes for the Pi SD).
 * Returns 4096 bytes in a borrowed buffer, invalidated by the next read.
 * Drive zero is currently the only supported drive. NULL means read failure. */
uint8_t* block_storage_read_block(uint8_t drive_index, uint64_t lba);
#endif
