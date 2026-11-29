#include "../src/programs/syscall.h"
#include "pixels_image.h"

#define REQUIRE(test) do { if (!(test)) return __LINE__; } while (0)

int main(void)
{
    uint64_t size;
    unsigned char bytes[16];
    REQUIRE(sys_close(0) && sys_close(1) && sys_close(2));
    REQUIRE(sys_open("/BIN/missing") == VFS_BAD_FD);
    REQUIRE(sys_open((const char*)0x7000000) == VFS_BAD_FD);

    uint64_t root = sys_open("/");
    REQUIRE(root == 2 && !sys_get_size(root, &size) && size == 3);
    uint64_t bin = sys_open("/BIN");
    uint64_t data = sys_open("/data");
    uint64_t dev = sys_open("/dev");
    REQUIRE(bin == 3 && data == 4 && dev == 5);
    REQUIRE(!sys_get_size(dev, &size) && size == 0);
    REQUIRE(sys_create(bin, "new", VFS_FILE, 0) == VFS_BAD_FD);
    REQUIRE(sys_remove(bin, "PIXELS.RAW") == VFS_REMOVE_DENIED);
    REQUIRE(sys_read(bin, 0, bytes, 1) == VFS_READ_DENIED);
    REQUIRE(sys_read(1, 0, bytes, 1) == VFS_READ_MISSING);

    uint64_t pixels = sys_open("/BIN/pixels.raw");
    REQUIRE(pixels == 6 && !sys_get_size(pixels, &size) &&
            size == PIXELS_WIDTH * PIXELS_HEIGHT * 3ULL);
    REQUIRE(!sys_read(pixels, 509, bytes, sizeof(bytes)));
    unsigned char next_sector[sizeof(bytes) - 3];
    REQUIRE(!sys_read(pixels, 512, next_sector, sizeof(next_sector)));
    for (unsigned i = 0; i < sizeof(next_sector); i++)
        REQUIRE(bytes[i + 3] == next_sector[i]);
    REQUIRE(sys_read(pixels, size - 1, bytes, 2) == VFS_READ_SIZE);
    REQUIRE(!sys_read(pixels, size, 0, 0));
    REQUIRE(sys_read(pixels, 0, (void*)0x7000000, 1) == VFS_READ_MEMORY);
    REQUIRE(syscall2(SYS_READ, pixels, 0x7000000) == VFS_READ_MEMORY);
    REQUIRE(syscall2(SYS_GET_SIZE, pixels, (uint64_t)"/read-only") == VFS_READ_MEMORY);
    REQUIRE(sys_file_write(pixels, 0, bytes, 1) == VFS_WRITE_DENIED);
    unsigned char* page = sys_alloc(4096);
    REQUIRE(page && page != (void*)UINT64_MAX);
    REQUIRE(sys_read(pixels, 0, page + 4095, 2) == VFS_READ_MEMORY);
    sys_free(page);

    uint64_t long_name = sys_open("/BIN/Long directory/Long pixels fixture.dat");
    REQUIRE(long_name == 7 && !sys_get_size(long_name, &size) && size == 12);
    REQUIRE(!sys_read(long_name, 0, bytes, size) && bytes[11] == '!');
    REQUIRE(!sys_close(long_name) && sys_close(long_name));

    REQUIRE(sys_create(data, "folder", VFS_DIRECTORY, 0) == 0);
    REQUIRE(sys_create(data, "folder", VFS_DIRECTORY, 0) == VFS_BAD_FD);
    REQUIRE(sys_create(data, "fake", VFS_FILE | VFS_PHYSICAL, 0) == VFS_BAD_FD);
    uint64_t directory = sys_open("/data/folder");
    REQUIRE(directory == 8 && !sys_get_size(directory, &size) && !size);
    REQUIRE(sys_create(directory, "note", VFS_FILE, 2) == 0);
    REQUIRE(!sys_get_size(directory, &size) && size == 1);
    uint64_t note = sys_open("/data/folder/../folder/note");
    REQUIRE(note == 9);
    REQUIRE(!sys_read(note, 0, bytes, 2) && bytes[0] == 0 && bytes[1] == 0);
    REQUIRE(sys_file_write(note, 0, (void*)0x7000000, 1) == VFS_WRITE_MEMORY);
    REQUIRE(sys_file_write(note, UINT64_MAX, "!", 1) == VFS_WRITE_MEMORY);
    REQUIRE(!sys_file_write(note, 8, "Hi", 2));
    REQUIRE(!sys_remove(data, "folder"));
    REQUIRE(sys_remove(data, "folder") == VFS_REMOVE_MISSING);
    REQUIRE(sys_open("/data/folder/note") == VFS_BAD_FD);
    REQUIRE(!sys_get_size(directory, &size) && size == 0);
    REQUIRE(sys_create(directory, "unlinked", VFS_FILE, 0) == VFS_BAD_FD);
    REQUIRE(!sys_get_size(note, &size) && size == 10);
    REQUIRE(!sys_read(note, 0, bytes, size) && bytes[8] == 'H' && bytes[9] == 'i');
    for (unsigned i = 0; i < 8; i++) REQUIRE(bytes[i] == 0);

    REQUIRE(!sys_close(note) && sys_close(note));
    REQUIRE(sys_open("/data") == 10);
    static const char success[] = "VFS syscall checks passed\n";
    REQUIRE(!sys_file_write(0, 0, success, sizeof(success) - 1));
    return 0; /* SYS_EXIT closes the remaining descriptors. */
}
