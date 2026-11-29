#ifndef VFS_H
#define VFS_H

#include "types.h"
#include "vfs_abi.h"

typedef struct vfs_node vfs_node_t;
typedef struct vfs_ops vfs_ops_t;

struct vfs_ops {
    int (*read)(vfs_node_t*, uint64_t offset, void*, uint64_t size);
    int (*write)(vfs_node_t*, uint64_t offset, const void*, uint64_t size);
    vfs_node_t* (*lookup)(vfs_node_t*, const char* name);
    vfs_node_t* (*create)(vfs_node_t*, const char* name, uint32_t flags, uint64_t size);
    int (*remove)(vfs_node_t*, const char* name);
    void (*release)(vfs_node_t*);
    vfs_node_t* (*readdir)(vfs_node_t*, uint64_t index);
    uint64_t (*getsize)(vfs_node_t*);
    void (*dealloc)(vfs_node_t*);
};

struct vfs_node {
    uint32_t flags;
    uint32_t ref_count;
    char name[VFS_NAME_MAX + 1];
    const vfs_ops_t* ops;
};

void vfs_init(void);
/* Root, lookup, resolve, create and readdir return borrowed nodes.
 * A directory owns one reference per linked child. Retain before keeping a
 * node across calls that can remove it. Release drops an owned reference. */
vfs_node_t* vfs_root(void);
vfs_node_t* vfs_resolve(vfs_node_t* start, const char* path);
bool vfs_retain(vfs_node_t* node);
void vfs_release(vfs_node_t* node);
int vfs_read(vfs_node_t* node, uint64_t offset, void* buffer, uint64_t size);
int vfs_write(vfs_node_t* node, uint64_t offset, const void* buffer, uint64_t size);
vfs_node_t* vfs_lookup(vfs_node_t* directory, const char* name);
vfs_node_t* vfs_create(vfs_node_t* directory, const char* name, uint32_t flags, uint64_t size);
int vfs_remove(vfs_node_t* directory, const char* name);
vfs_node_t* vfs_readdir(vfs_node_t* directory, uint64_t index);
uint64_t vfs_getsize(vfs_node_t* node);

#endif
