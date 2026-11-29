#ifndef FS_H
#define FS_H

#include "types.h"
#include "vfs_abi.h"

typedef struct {
    char name[VFS_NAME_MAX + 1];
    char short_name[13];
    uint32_t cluster, size;
    bool directory;
} fat_entry_t;

/* FAT32 backend used by the VFS. A visitor returns false to stop successfully. */
bool fat_visit_directory(uint32_t cluster, bool (*visit)(const fat_entry_t*, void*), void* context);
bool fat_read_at(uint32_t cluster, uint64_t offset, void* buffer, uint64_t size);

/* Raw FAT shell and mount. */
void fs_init(void);
uint64_t fs_cd(uint64_t cluster, const char* name);
void fs_ls(uint64_t cluster);
uint64_t fs_root(void);
void fs_cat(uint64_t cluster, const char* name);
void fs_exec(uint64_t cluster, const char* name);

#endif
