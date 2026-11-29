#include "../src/block_storage.c"

extern int printf(const char*, ...);
extern void exit(int) __attribute__((noreturn));
static bool nvme_ok, sata_ok;
static unsigned nvme_inits, sata_inits, errors;
static uint8_t nvme_buffer[4096], sata_buffer[4096];
static uint64_t last_lba;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
void nvme_driver_init(void) { nvme_inits++; }
void sata_driver_init(void) { sata_inits++; }
uint8_t* nvme_read_block(uint8_t index, uint64_t lba)
{
    CHECK(index == 0);
    last_lba = lba;
    return nvme_ok ? nvme_buffer : 0;
}
uint8_t* sata_read_block(uint8_t index, uint64_t lba)
{
    CHECK(index == 0);
    last_lba = lba;
    return sata_ok ? sata_buffer : 0;
}
void con_write(char* text, uint8_t color) { (void)text; (void)color; errors++; }

int main(void)
{
    CHECK(!block_storage_read_block(0, 0));
    nvme_ok = sata_ok = true;
    block_storage_init();
#ifndef DISABLE_NVME
    CHECK(nvme_inits == 1 && sata_inits == 0);
    CHECK(block_storage_read_block(0, 0x123456789ULL) == nvme_buffer);
#else
    CHECK(nvme_inits == 0 && sata_inits == 1);
    CHECK(block_storage_read_block(0, 0x123456789ULL) == sata_buffer);
#endif
    CHECK(last_lba == 0x123456789ULL);
    CHECK(!block_storage_read_block(1, 0));
    nvme_ok = false;
    block_storage_init();
    CHECK(block_storage_read_block(0, 7) == sata_buffer && last_lba == 7);
    sata_ok = false;
    CHECK(!block_storage_read_block(0, 7));
    block_storage_init();
    CHECK(!block_storage_read_block(0, 7));
    CHECK(errors == 1);
    sata_ok = true;
    block_storage_init();
    CHECK(block_storage_read_block(0, 8) == sata_buffer && last_lba == 8);
    printf("PASS: storage selection, fallback, reinitialization and failed reads\n");
    return 0;
}
