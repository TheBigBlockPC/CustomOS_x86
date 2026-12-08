#include "types.h"
#include "console.h"
#include "util.h"
#include "display_mgr.h"
#include "paging.h"
#include "user_memory.h"
#include "process.h"
#include "syscall.h"
#ifdef PLATFORM_RPI
#include "memory.h"
#include "platform/rpi/rpi.h"
#endif

#define SYS_WRITE   1
#define SYS_ADD     2
#define SYS_EXIT    3
#define SYS_GFX     4
#define SYS_ALLOC   5
#define SYS_FREE    6
#define SYS_YIELD   7
#define SYS_EXEC    15
//#define SYS_PRESENT 5

#define SYSCALL_STACK_SIZE (16 * 1024)

#define USER_LIMIT 0x0000800000000000ULL
// ============================================
// Kernel syscall stack
// ============================================

#ifndef PLATFORM_RPI
static _Alignas(16)
uint8_t syscall_stack[SYSCALL_STACK_SIZE];

// Global symbols accessed by syscall_entry.S
uint64_t syscall_kernel_rsp = 0;
uint64_t syscall_user_rsp = 0;

// ============================================
// MSR access
// ============================================

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;

    asm volatile(
        "rdmsr"
        : "=a"(lo), "=d"(hi)
        : "c"(msr)
    );

    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(
    uint32_t msr,
    uint64_t value
) {
    asm volatile(
        "wrmsr"
        :
        : "c"(msr),
          "a"((uint32_t)value),
          "d"((uint32_t)(value >> 32))
        : "memory"
    );
}

extern void syscall_entry(void);

void syscall_set_stack(uint64_t stack_top)
{
    syscall_kernel_rsp = stack_top;
}
#endif

// ============================================
// SYS_WRITE
// ============================================

/* Validate each page and its access permissions before touching user memory. */
static bool valid_user_buffer(uint64_t address, uint64_t length, bool write)
{
    if (!length) return true;
    if (address < PAGE_SIZE_4K || address >= USER_LIMIT || length > USER_LIMIT - address)
        return false;
    while (length) {
        if (!mmu_user_access(address, write)) return false;
        uint64_t chunk = get_min(length, PAGE_SIZE_4K - (address & (PAGE_SIZE_4K - 1)));
        length -= chunk;
        address += chunk;
    }
    return true;
}

static bool copy_request(void* destination, uint64_t address, uint64_t size)
{
    if (!valid_user_buffer(address, size, false)) return false;
    memory_copy(destination, (const void*)address, size);
    return true;
}

static bool copy_user_string(char* destination, uint64_t address, uint64_t capacity)
{
    for (uint64_t copied = 0; copied < capacity;) {
        if (address < PAGE_SIZE_4K || address >= USER_LIMIT || !mmu_user_access(address, false))
            return false;
        uint64_t chunk = get_min(capacity - copied, PAGE_SIZE_4K - (address & (PAGE_SIZE_4K - 1)));
        for (uint64_t i = 0; i < chunk; i++) {
            char c = *(const char*)address++;
            destination[copied++] = c;
            if (!c) return true;
        }
    }
    return false;
}

static uint64_t sys_write(
    uint64_t address,
    uint64_t length
) {
    if (length > 256 || !valid_user_buffer(address, length, false))
        return (uint64_t)-1;

    const char* text = (const char*)address;

    for (uint64_t i = 0; i < length; i++) {
        char character[2] = {
            text[i],
            '\0'
        };

        con_write(character, 0x07);
    }

    return length;
}

// ============================================
// SYS_ADD
// ============================================

static uint64_t sys_add(
    uint64_t a,
    uint64_t b
) {
    return a + b;
}

// ============================================
// SYS_GFX
// ============================================

static uint64_t sys_gfx(
    process_t* proc,
    uint64_t fb_desc_ptr
) {
    /* Color and visible-width metadata occupy the old alignment padding. */
    _Static_assert(sizeof(fb_t) == 16 && __builtin_offsetof(fb_t, fb) == 8, "SYS_GFX ABI");
    if (!valid_user_buffer(fb_desc_ptr, sizeof(fb_t), true))
        return (uint64_t)-1;

    fb_t fb = get_fb();
    fb.fb = (uint32_t*)um_mmap(proc, (uint64_t)fb.fb, (uint64_t)fb.w * fb.h * 4,
                               PAGE_RW | PAGE_NX | PAGE_USER);
    memory_copy((void*)fb_desc_ptr, &fb, sizeof(fb));
#ifdef PLATFORM_RPI
    rpi_program_graphics();
#endif
    
    return 0;
}

static uint64_t sys_open(file_descriptors_t* files, uint64_t address)
{
    char path[VFS_PATH_MAX + 1];
    if (!copy_user_string(path, address, sizeof(path))) return VFS_BAD_FD;
    return fd_open(files, vfs_resolve(vfs_root(), path));
}

static int sys_file_read(vfs_node_t* node, uint64_t address)
{
    if (!node) return VFS_READ_MISSING;
    if (!node->ops->read) return VFS_READ_DENIED;
    vfs_io_args_t request;
    if (!copy_request(&request, address, sizeof(request))) return VFS_READ_MEMORY;
    uint64_t length = vfs_getsize(node);
    if (request.offset > length || request.size > length - request.offset) return VFS_READ_SIZE;
    if (!valid_user_buffer(request.buffer, request.size, true)) return VFS_READ_MEMORY;
    return vfs_read(node, request.offset, (void*)request.buffer, request.size);
}

static int sys_file_write(file_descriptors_t* files, uint64_t id, uint64_t address)
{
    vfs_node_t* node = fd_get(files, id);
    if (id && (!node || (node->flags & VFS_READONLY) || !node->ops->write))
        return VFS_WRITE_DENIED;
    vfs_io_args_t request;
    if (!copy_request(&request, address, sizeof(request))) return VFS_WRITE_MEMORY;
    if (!id) return sys_write(request.buffer, request.size) == UINT64_MAX ?
                    VFS_WRITE_MEMORY : VFS_WRITE_OK;
    if (!valid_user_buffer(request.buffer, request.size, false)) return VFS_WRITE_MEMORY;
    return vfs_write(node, request.offset, (const void*)request.buffer, request.size);
}

static uint64_t sys_create(vfs_node_t* directory, uint64_t address)
{
    vfs_create_args_t request;
    char name[VFS_NAME_MAX + 1];
    if (!directory || !copy_request(&request, address, sizeof(request)) || request.reserved ||
        !copy_user_string(name, request.name, sizeof(name))) return VFS_BAD_FD;
    return vfs_create(directory, name, request.flags, request.size) ? 0 : VFS_BAD_FD;
}

static int sys_remove(vfs_node_t* directory, uint64_t address)
{
    vfs_remove_args_t request;
    char name[VFS_NAME_MAX + 1];
    if (!directory) return VFS_REMOVE_MISSING;
    if (!copy_request(&request, address, sizeof(request)) ||
        !copy_user_string(name, request.name, sizeof(name))) return VFS_REMOVE_DENIED;
    return vfs_remove(directory, name);
}

static int sys_get_size(vfs_node_t* node, uint64_t address)
{
    if (!node) return VFS_READ_MISSING;
    vfs_size_args_t result;
    if (!valid_user_buffer(address, sizeof(result), true)) return VFS_READ_MEMORY;
    result.size = vfs_getsize(node);
    memory_copy((void*)address, &result, sizeof(result));
    return 0;
}

static int sys_exec(
    uint64_t address
){
    char* path = (char*)address;
    process_exec(vfs_root(),path);
}

// ============================================
// Syscall dispatcher
// ============================================

uint64_t syscall_dispatch(
    uint64_t number,
    uint64_t arg0,
    uint64_t arg1
) {
    process_t* proc = process_get_current();
    switch (number) {
        case SYS_WRITE:
            return sys_write(arg0, arg1);

        case SYS_ADD:
            return sys_add(arg0, arg1);
        case SYS_EXIT:
            fd_close_all(&proc->files);
            proc->state = PROCESS_TERMINATED;
            proc->exit_code = arg0;
#ifdef PLATFORM_RPI
            scheduler_request();
#else
            asm volatile("int $0x81" ::: "memory");
#endif
            return 0; 
        //return (uint64_t)-1;
            //reserved
        case SYS_GFX:
            return sys_gfx(proc,arg0);
        case SYS_ALLOC:
#ifdef PLATFORM_RPI
            if (!arg0 || arg0 > 32 * 1024 * 1024 ||
                int_div_round_up(arg0, PAGE_SIZE) + 64 >= mem_get_free_page_count())
                return (uint64_t)-1;
#endif
            return um_alloc(proc,arg0);
        case SYS_FREE:
            um_free(proc,arg0);
            return 0;
        case SYS_YIELD:
#ifdef PLATFORM_RPI
            scheduler_request();
#else
            asm volatile("int $0x81" ::: "memory");
#endif
            return 0;
        case SYS_OPEN:
            return sys_open(&proc->files, arg0);
        case SYS_CLOSE:
            return fd_close(&proc->files, arg0);
        case SYS_READ:
            return sys_file_read(fd_get(&proc->files, arg0), arg1);
        case SYS_FILE_WRITE:
            return sys_file_write(&proc->files, arg0, arg1);
        case SYS_CREATE:
            return sys_create(fd_get(&proc->files, arg0), arg1);
        case SYS_REMOVE:
            return sys_remove(fd_get(&proc->files, arg0), arg1);
        case SYS_GET_SIZE:
            return sys_get_size(fd_get(&proc->files, arg0), arg1);
        case SYS_EXEC:
            sys_exec(arg0);
            return 0;
        /*case SYS_PRESENT:
            present();
            return 0;*/
        default:
            con_write("Invallid SYSCALL\n",0x01);
            return (uint64_t)-1;
    }
}

// ============================================
// Initialize syscall subsystem
// ============================================

#ifndef PLATFORM_RPI
void syscall_init(void) {

    // Initialize kernel syscall stack.
    syscall_kernel_rsp =
        (uint64_t)(
            syscall_stack + SYSCALL_STACK_SIZE
        );

    // IA32_STAR
    // Kernel CS = 0x08
    // Kernel SS = 0x10

    wrmsr(
        0xC0000081,
        (uint64_t)0x08 << 32
    );

    // IA32_LSTAR: 64-bit syscall entry point.
    wrmsr(
        0xC0000082,
        (uint64_t)syscall_entry
    );

    // IA32_FMASK
    // Clear IF, TF, DF and AC on kernel entry.
    wrmsr(
        0xC0000084,
        (1ULL << 9)  |
        (1ULL << 8)  |
        (1ULL << 10) |
        (1ULL << 18)
    );

    // Enable SYSCALL in IA32_EFER.
    uint64_t efer = rdmsr(0xC0000080);

    wrmsr(
        0xC0000080,
        efer | 1ULL
    );
}
#endif
