/* Compile with BUILD_KERNEL to use the same VFS and descriptor ABI as the OS. */
#include "../src/file_descriptors.h"
#include "../src/filesystem.h"
#include "../src/vmm.h"

extern void* malloc(size_t size);
extern void free(void* pointer);
extern void* realloc(void* pointer, size_t size);
extern int printf(const char* format, ...);
extern void exit(int code) __attribute__((noreturn));

#define CHECK(test) do { if (!(test)) { printf("VFS line %d: %s\n", __LINE__, #test); exit(1); } } while (0)

static uint64_t allocations;
void* vm_alloc(uint64_t size, uint16_t alignment, uint8_t flags)
{
    (void)alignment;
    (void)flags;
    void* ptr = malloc(size);
    CHECK(ptr);
    allocations++;
    return ptr;
}
void vm_free(void* ptr) { allocations--; free(ptr); }
void* vm_realloc(void* ptr, uint64_t size) { return realloc(ptr, size); }
uint64_t mem_get_free_page_count(void) { return 100000; }

uint64_t fs_root(void) { return 0; }
uint64_t fs_cd(uint64_t cluster, const char* name) { (void)cluster; (void)name; return 0; }
bool fat_visit_directory(uint32_t cluster, bool (*visit)(const fat_entry_t*, void*), void* context)
{
    (void)cluster; (void)visit; (void)context;
    return false;
}
bool fat_read_at(uint32_t cluster, uint64_t offset, void* buffer, uint64_t size)
{
    (void)cluster; (void)offset; (void)buffer; (void)size;
    return false;
}
void con_write(char* text, uint8_t color) { (void)text; (void)color; }
void panic(char* message) { printf("Unexpected panic: %s\n", message); exit(1); }

int main(void)
{
    vfs_init();
    vfs_node_t* data = vfs_resolve(vfs_root(), "/data");
    vfs_node_t* directory = vfs_create(data, "dir", VFS_DIRECTORY, 0);
    vfs_node_t* file = vfs_create(directory, "note", VFS_FILE, 8);
    CHECK(file && file->ref_count == 1);
    file_descriptors_t first = {0}, second = {0};
    CHECK(fd_open(&first, file) == 2 && fd_open(&second, file) == 2);
    CHECK(file->ref_count == 3);
    CHECK(vfs_remove(data, "dir") == VFS_REMOVE_OK);
    CHECK(file->ref_count == 2 && vfs_resolve(data, "dir/note") == 0);
    CHECK(fd_get(&first, 2) == file && fd_get(&second, 2) == file);
    CHECK(vfs_write(file, 7, "a", 1) == VFS_WRITE_OK);
    uint64_t before = allocations;
    CHECK(fd_close(&first, 2) == 0 && file->ref_count == 1);
    CHECK(fd_get(&first, 2) == 0 && fd_get(&second, 2) == file);
    unsigned char c;
    CHECK(vfs_read(file, 7, &c, 1) == VFS_READ_OK && c == 'a');
    fd_close_all(&second);
    CHECK(allocations == before - 4);
    CHECK(fd_open(&first, data) == 3 && fd_close(&first, 3) == 0);
    CHECK(fd_open(&second, data) == 3 && fd_close(&second, 3) == 0);
    printf("PASS: VFS unlink, per-process descriptors and final reclamation\n");
    return 0;
}
