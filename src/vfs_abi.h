#ifndef VFS_ABI_H
#define VFS_ABI_H

#ifdef BUILD_KERNEL
#include "types.h"
#else
#include <stdint.h>
#endif

#define VFS_NAME_MAX 255
#define VFS_PATH_MAX 1024

#define VFS_TYPE_MASK    0x0F
#define VFS_FILE         0x01
#define VFS_DIRECTORY    0x02
#define VFS_CHAR_DEVICE  0x03
#define VFS_BLOCK_DEVICE 0x04
#define VFS_PIPE         0x05
#define VFS_SYMLINK      0x06

#define VFS_READONLY     (1U << 4)
#define VFS_PHYSICAL     (1U << 5)

#define SYS_OPEN       8
#define SYS_CLOSE      9
#define SYS_READ       10
#define SYS_FILE_WRITE 11
#define SYS_CREATE     12
#define SYS_REMOVE     13
#define SYS_GET_SIZE   14

#define VFS_BAD_FD UINT64_MAX

/* Pointer fields are user virtual addresses in the syscall ABI. */
typedef struct {
    uint64_t offset, buffer, size;
} vfs_io_args_t;

typedef struct {
    uint64_t name, size;
    uint32_t flags;
    uint32_t reserved;
} vfs_create_args_t;

typedef struct { uint64_t name; } vfs_remove_args_t;
typedef struct { uint64_t size; } vfs_size_args_t;

enum vfs_read_status {
    VFS_READ_OK, VFS_READ_MISSING, VFS_READ_DENIED, VFS_READ_MEMORY, VFS_READ_SIZE
};
enum vfs_write_status {
    VFS_WRITE_OK, VFS_WRITE_DENIED, VFS_WRITE_MEMORY
};
enum vfs_remove_status {
    VFS_REMOVE_OK, VFS_REMOVE_MISSING, VFS_REMOVE_DENIED
};

#endif
