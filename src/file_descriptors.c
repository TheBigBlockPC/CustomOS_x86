#include "file_descriptors.h"
#include "memory.h"
#include "vmm.h"

struct file_descriptor {
    uint64_t id;
    vfs_node_t* node;
    file_descriptor_t* next;
};

uint64_t fd_open(file_descriptors_t* table, vfs_node_t* node)
{
    if (!table->next_id) table->next_id = 2;
    if (table->next_id == VFS_BAD_FD || mem_get_free_page_count() < 16 ||
        !vfs_retain(node)) return VFS_BAD_FD;

    file_descriptor_t* fd = vm_alloc(sizeof(*fd), 0, VM_FLAGS_DEFAULT);
    fd->id = table->next_id++;
    fd->node = node;
    fd->next = table->first;
    table->first = fd;
    return fd->id;
}

vfs_node_t* fd_get(const file_descriptors_t* table, uint64_t id)
{
    for (file_descriptor_t* fd = table->first; fd; fd = fd->next) {
        if (fd->id == id) return fd->node;
    }
    return 0;
}

int fd_close(file_descriptors_t* table, uint64_t id)
{
    for (file_descriptor_t** link = &table->first; *link; link = &(*link)->next) {
        file_descriptor_t* fd = *link;
        if (fd->id != id) continue;
        *link = fd->next;
        vfs_release(fd->node);
        vm_free(fd);
        return 0;
    }
    return 1;
}

void fd_close_all(file_descriptors_t* table)
{
    while (table->first) fd_close(table, table->first->id);
}
