# VFS specs

## important structs
```
// Operations
struct vfs_ops {
    int (*read)(
        vfs_node_t* node,
        uint64_t offset,
        void* buffer,
        uint64_t size
    );

    int (*write)(
        vfs_node_t* node,
        uint64_t offset,
        const void* buffer,
        uint64_t size
    );

    vfs_node_t* (*lookup)(
        vfs_node_t* directory,
        const char* name
    );

    vfs_node_t* (*create)(
        vfs_node_t* directory,
        const char* name,
        uint32_t flags,
        uint64_t size
    );

    int (*remove)(
        vfs_node_t* directory,
        const char* name
    );

    void (*release)(
        vfs_node_t* node
    );

    vfs_node_t* (*readdir)(
        vfs_node_t* directory,
        uint64_t index
    );

    uint64_t (*getsize)(
        vfs_node_t* directory
    );

    void (*dealloc)(
        vfs_node_t* directory
    );
};

// Base VFS node
struct vfs_node {
    uint32_t flags;
    uint32_t ref_count;

    char name[VFS_NAME_MAX + 1];
    const vfs_ops_t* ops;
};
```

read and write return 0 if sucsessful, if not sucsessful they return a non 0 status code

read status codes:
0: ok
1: non existent
2: no permission
3: invallid memory
4: invallid size (trying to read beyond the end of the file)

write status:
0: ok
1: no permission
2: invallid memory

create returns:
NULL: invallid
vfs_node_t*: sucsessful

lookup:
NULL: invallid
vfs_node_t*: sucsessful

remove returns:
0: sucsessful
1: non existent
2: no permission

release returns:
N/A (void)

readdir returns:
NULL: invallid
vfs_node_t*: sucsessful

getsize returns:
the size of a file or the numbner of chieldren for ddirectories

each type inharits from the VFS node struct to get it's metadata 

```
#define VFS_TYPE_MASK    0x0F

#define VFS_FILE         0x01
#define VFS_DIRECTORY    0x02
#define VFS_CHAR_DEVICE  0x03
#define VFS_BLOCK_DEVICE 0x04
#define VFS_PIPE         0x05
#define VFS_SYMLINK      0x06

#define VFS_READONLY     (1U << 4)
#define VFS_PHYSICAL     (1U << 5)
```

the device types, pipes and symblinks remain temporarily unused.

all FAT32 files are read only and all created files are in RAMFS.

root file structure in VFS:
/BIN  (fat32)
/data (RAMFS)
/dev  (RAMFS)

everythinbg in "()" isn't part of the filename in the description, it just describes where it is

VFS_PHYSICAL are files on blovk storage

the dealloc operation is called if the ref count hits 0 and deallocates the memory, the ref count is decreased if a file is removed or a file descriptor closed, removing a folder removes it's content too

# file descriptors:
each file descriptor has a ID where 0 and 1 are reserved

file descriptor IDs are per process and a fiile descriptor contains it's id and a vfs_node_t*

if a file descriptor is closed either using the SYS_CLOSE syscall or by the end of the process the ref count is decreased

SYS_OPEN creates a file descriptor and increases the ref count and allocates a fresh filedescriptor ID, just use a basic counter for that, it'S practically impossible to go anywhere close to the 64 bit limit here

read, write, create, remove and get_size get their own syscall that uses the FD number as it's first argument and a pointer to a struct as it's second argument

each operation gets it's own API interface for VFS.h that routes to the correct operation

write the FD 0 acts like SYS_WRITE

there should be a demo program that reads a file and draws it's bytes as pixels

added files:
* vfs.h
* file_descriptors.c
* file_descriptors.h
* <files for the demo program>

changed files:
* syscall.c
* kernel.c