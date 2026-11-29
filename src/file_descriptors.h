#ifndef FILE_DESCRIPTORS_H
#define FILE_DESCRIPTORS_H

#include "types.h"
#include "vfs.h"

typedef struct file_descriptor file_descriptor_t;
typedef struct {
    file_descriptor_t* first;
    uint64_t next_id;
} file_descriptors_t;

uint64_t fd_open(file_descriptors_t* table, vfs_node_t* node);
vfs_node_t* fd_get(const file_descriptors_t* table, uint64_t id);
int fd_close(file_descriptors_t* table, uint64_t id);
void fd_close_all(file_descriptors_t* table);

#endif
