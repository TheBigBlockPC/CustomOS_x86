#include "vfs.h"
#include "dynamic_list.h"
#include "filesystem.h"
#include "memory.h"
#include "panic.h"
#include "util.h"
#include "vmm.h"
#ifdef PLATFORM_RPI
#include "platform/rpi/lcd.h"
#endif

#define RAM_FILE_LIMIT (32ULL * 1024 * 1024)

typedef struct vfs_entry {
    vfs_node_t node;
    struct vfs_entry* parent;
    union {
        struct {
            dynamic_list_t children;
            bool scanned;
        } directory;
        struct {
            uint8_t* data;
            uint64_t size, capacity;
        } file;
    };
    uint32_t fat_cluster;
    char short_name[13];
    bool pinned;
} vfs_entry_t;

static const vfs_ops_t ram_directory_ops, ram_file_ops, fat_directory_ops, fat_file_ops;
static vfs_node_t* root;

static bool is_directory(const vfs_node_t* node)
{
    return node && (node->flags & VFS_TYPE_MASK) == VFS_DIRECTORY;
}

static bool same_name(const char* a, const char* b, bool fold_case)
{
    while (*a && *b) {
        unsigned char left = *a++, right = *b++;
        if (fold_case && left >= 'a' && left <= 'z') left -= 'a' - 'A';
        if (fold_case && right >= 'a' && right <= 'z') right -= 'a' - 'A';
        if (left != right) return false;
    }
    return !*a && !*b;
}

static bool valid_name(const char* name)
{
    if (!name || !*name || same_name(name, ".", false) || same_name(name, "..", false))
        return false;
    for (unsigned i = 0; name[i]; i++) {
        if (i == VFS_NAME_MAX || name[i] == '/' || (unsigned char)name[i] < 32)
            return false;
    }
    return true;
}

static vfs_entry_t* new_entry(const char* name, uint32_t flags, const vfs_ops_t* ops)
{
    if (mem_get_free_page_count() < 16) return 0;
    vfs_entry_t* entry = vm_alloc(sizeof(*entry), 0, VM_FLAGS_DEFAULT);
    memory_zero(entry, sizeof(*entry));
    str_copy(entry->node.name, (char*)name, true);
    entry->node.flags = flags;
    entry->node.ref_count = 1;
    entry->node.ops = ops;
    return entry;
}

static void link_child(vfs_entry_t* directory, vfs_entry_t* child)
{
    dynamic_list_t* children = &directory->directory.children;
    if (!children->data) *children = create_dynamic_list(sizeof(vfs_entry_t*));
    child->parent = directory;
    list_push_element(children, &child);
}

static void dealloc(vfs_node_t* node)
{
    vfs_entry_t* entry = (vfs_entry_t*)node;
    if (is_directory(node)) list_destroy(&entry->directory.children);
    else if (entry->file.data) vm_free(entry->file.data);
    vm_free(entry);
}

static void release(vfs_node_t* node)
{
    if (--node->ref_count == 0) node->ops->dealloc(node);
}

bool vfs_retain(vfs_node_t* node)
{
    if (!node || node->ref_count == 0xffffffffU) return false;
    node->ref_count++;
    return true;
}

void vfs_release(vfs_node_t* node)
{
    if (node && node->ops->release) node->ops->release(node);
}

/* Walk through parent pointers so removing an arbitrarily deep tree does
 * not consume the syscall stack. Open nodes survive with independent refs. */
static void unlink_tree(vfs_entry_t* tree)
{
    vfs_entry_t* entry = tree;
    for (;;) {
        if (is_directory(&entry->node) && entry->directory.children.count) {
            dynamic_list_t* children = &entry->directory.children;
            entry = ((vfs_entry_t**)children->data)[--children->count];
            continue;
        }
        bool done = entry == tree;
        vfs_entry_t* parent = entry->parent;
        entry->parent = 0;
        vfs_release(&entry->node);
        if (done) return;
        entry = parent;
    }
}

static bool add_fat_entry(const fat_entry_t* source, void* opaque)
{
    vfs_entry_t* directory = opaque;
    if (!valid_name(source->name)) return true;
    uint32_t flags = VFS_READONLY | VFS_PHYSICAL |
                     (source->directory ? VFS_DIRECTORY : VFS_FILE);
    vfs_entry_t* entry = new_entry(source->name, flags,
                                  source->directory ? &fat_directory_ops : &fat_file_ops);
    if (!entry) return false;
    entry->fat_cluster = source->cluster;
    str_copy(entry->short_name, (char*)source->short_name, true);
    if (!source->directory) entry->file.size = source->size;
    link_child(directory, entry);
    return true;
}

static void load_directory(vfs_entry_t* directory)
{
    if (!(directory->node.flags & VFS_PHYSICAL) || directory->directory.scanned)
        return;
    if (!directory->fat_cluster ||
        (fat_visit_directory(directory->fat_cluster, add_fat_entry, directory) &&
         mem_get_free_page_count() >= 16)) {
        directory->directory.scanned = true;
        return;
    }

    dynamic_list_t* children = &directory->directory.children;
    while (children->count)
        unlink_tree(((vfs_entry_t**)children->data)[--children->count]);
}

static uint64_t child_index(vfs_entry_t* directory, const char* name)
{
    dynamic_list_t* children = &directory->directory.children;
    bool physical = (directory->node.flags & VFS_PHYSICAL) != 0;
    for (uint64_t i = 0; i < children->count; i++) {
        vfs_entry_t* entry = ((vfs_entry_t**)children->data)[i];
        if (same_name(entry->node.name, name, physical) ||
            (physical && same_name(entry->short_name, name, true))) return i;
    }
    return UINT64_MAX;
}

static vfs_node_t* lookup(vfs_node_t* node, const char* name)
{
    vfs_entry_t* directory = (vfs_entry_t*)node;
    load_directory(directory);
    uint64_t i = child_index(directory, name);
    return i == UINT64_MAX ? 0 : &((vfs_entry_t**)directory->directory.children.data)[i]->node;
}

static vfs_node_t* readdir(vfs_node_t* node, uint64_t index)
{
    vfs_entry_t* directory = (vfs_entry_t*)node;
    load_directory(directory);
    return index < directory->directory.children.count ?
           &((vfs_entry_t**)directory->directory.children.data)[index]->node : 0;
}

static uint64_t directory_size(vfs_node_t* node)
{
    vfs_entry_t* directory = (vfs_entry_t*)node;
    load_directory(directory);
    return directory->directory.children.count;
}

static uint64_t file_size(vfs_node_t* node)
{
    return ((vfs_entry_t*)node)->file.size;
}

static int fat_read(vfs_node_t* node, uint64_t offset, void* buffer, uint64_t size)
{
    vfs_entry_t* entry = (vfs_entry_t*)node;
    return fat_read_at(entry->fat_cluster, offset, buffer, size) ?
           VFS_READ_OK : VFS_READ_MISSING;
}

static int ram_read(vfs_node_t* node, uint64_t offset, void* buffer, uint64_t size)
{
    vfs_entry_t* entry = (vfs_entry_t*)node;
    memory_copy(buffer, entry->file.data + offset, size);
    return VFS_READ_OK;
}

static bool reserve_file(vfs_entry_t* entry, uint64_t end)
{
    if (end <= entry->file.capacity) return true;
    if (end > RAM_FILE_LIMIT) return false;
    uint64_t capacity = get_min(RAM_FILE_LIMIT, get_max(end, get_max(entry->file.capacity * 2, 64)));
    if (int_div_round_up(capacity, PAGE_SIZE) + 16 >= mem_get_free_page_count())
        return false;

    uint8_t* data = vm_alloc(capacity, 0, VM_FLAGS_DEFAULT);
    if (entry->file.size) memory_copy(data, entry->file.data, entry->file.size);
    if (entry->file.data) vm_free(entry->file.data);
    entry->file.data = data;
    entry->file.capacity = capacity;
    return true;
}

static int ram_write(vfs_node_t* node, uint64_t offset, const void* buffer, uint64_t size)
{
    vfs_entry_t* entry = (vfs_entry_t*)node;
    if (size > UINT64_MAX - offset || !reserve_file(entry, offset + size))
        return VFS_WRITE_MEMORY;
    if (offset > entry->file.size)
        memory_zero(entry->file.data + entry->file.size, offset - entry->file.size);
    memory_copy(entry->file.data + offset, buffer, size);
    entry->file.size = get_max(entry->file.size, offset + size);
    return VFS_WRITE_OK;
}

static vfs_node_t* create(vfs_node_t* node, const char* name, uint32_t flags, uint64_t size)
{
    vfs_entry_t* directory = (vfs_entry_t*)node;
    if (!directory->parent || child_index(directory, name) != UINT64_MAX) return 0;
    bool make_directory = (flags & VFS_TYPE_MASK) == VFS_DIRECTORY;
    vfs_entry_t* entry = new_entry(name, flags, make_directory ? &ram_directory_ops : &ram_file_ops);
    if (!entry) return 0;
    if (!make_directory && size) {
        if (!reserve_file(entry, size)) {
            vfs_release(&entry->node);
            return 0;
        }
        memory_zero(entry->file.data, size);
        entry->file.size = size;
    }
    link_child(directory, entry);
    return &entry->node;
}

static int remove_entry(vfs_node_t* node, const char* name)
{
    vfs_entry_t* directory = (vfs_entry_t*)node;
    uint64_t i = child_index(directory, name);
    if (i == UINT64_MAX) return VFS_REMOVE_MISSING;
    dynamic_list_t* children = &directory->directory.children;
    vfs_entry_t* entry = ((vfs_entry_t**)children->data)[i];
    if (entry->pinned) return VFS_REMOVE_DENIED;
    list_remove_element(children, i);
    unlink_tree(entry);
    return VFS_REMOVE_OK;
}

static const vfs_ops_t ram_file_ops = {
    .read = ram_read, .write = ram_write, .release = release,
    .getsize = file_size, .dealloc = dealloc
};
static const vfs_ops_t ram_directory_ops = {
    .lookup = lookup, .create = create, .remove = remove_entry,
    .release = release, .readdir = readdir, .getsize = directory_size, .dealloc = dealloc
};
static const vfs_ops_t fat_file_ops = {
    .read = fat_read, .release = release, .getsize = file_size, .dealloc = dealloc
};
static const vfs_ops_t fat_directory_ops = {
    .lookup = lookup, .release = release, .readdir = readdir,
    .getsize = directory_size, .dealloc = dealloc
};

#ifdef PLATFORM_RPI
static const vfs_ops_t lcd_cgram_ops;

static int lcd_read(vfs_node_t* node, uint64_t offset, void* buffer, uint64_t size)
{
    rpi_lcd_read(node->ops == &lcd_cgram_ops, offset, buffer, size);
    return VFS_READ_OK;
}

static int lcd_write(vfs_node_t* node, uint64_t offset, const void* buffer, uint64_t size)
{
    return rpi_lcd_write(node->ops == &lcd_cgram_ops, offset, buffer, size) ?
           VFS_WRITE_OK : VFS_WRITE_DENIED;
}

static const vfs_ops_t lcd_text_ops = {
    .read = lcd_read, .write = lcd_write, .release = release,
    .getsize = file_size, .dealloc = dealloc
};
static const vfs_ops_t lcd_cgram_ops = {
    .read = lcd_read, .write = lcd_write, .release = release,
    .getsize = file_size, .dealloc = dealloc
};

static void add_lcd_device(vfs_entry_t* dev)
{
    if (!rpi_lcd_init()) return;
    vfs_entry_t* lcd = new_entry("lcd", VFS_DIRECTORY | VFS_READONLY, &ram_directory_ops);
    vfs_entry_t* text = new_entry("text", VFS_CHAR_DEVICE, &lcd_text_ops);
    vfs_entry_t* cgram = new_entry("cgram", VFS_CHAR_DEVICE, &lcd_cgram_ops);
    if (!lcd || !text || !cgram) {
        if (lcd) vfs_release(&lcd->node);
        if (text) vfs_release(&text->node);
        if (cgram) vfs_release(&cgram->node);
        return;
    }
    lcd->pinned = true;
    text->file.size = RPI_LCD_TEXT_SIZE;
    cgram->file.size = RPI_LCD_CGRAM_SIZE;
    link_child(lcd, text);
    link_child(lcd, cgram);
    link_child(dev, lcd);
}
#endif

void vfs_init(void)
{
    vfs_entry_t* directory = new_entry("/", VFS_DIRECTORY | VFS_READONLY, &ram_directory_ops);
    vfs_entry_t* bin = new_entry("BIN", VFS_DIRECTORY | VFS_PHYSICAL | VFS_READONLY, &fat_directory_ops);
    vfs_entry_t* data = new_entry("data", VFS_DIRECTORY, &ram_directory_ops);
    vfs_entry_t* dev = new_entry("dev", VFS_DIRECTORY, &ram_directory_ops);
    if (!directory || !bin || !data || !dev) panic("VFS: unable to initialize root");
    bin->fat_cluster = fs_cd(fs_root(), "BIN");
    link_child(directory, bin);
    link_child(directory, data);
    link_child(directory, dev);
#ifdef PLATFORM_RPI
    add_lcd_device(dev);
#endif
    root = &directory->node;
}

vfs_node_t* vfs_root(void) { return root; }

vfs_node_t* vfs_resolve(vfs_node_t* start, const char* path)
{
    if (!path || !*path) return 0;
    vfs_node_t* node = *path == '/' ? root : start;
    while (node && *path) {
        if (!is_directory(node)) return 0;
        if (*path == '/') {
            path++;
            continue;
        }
        char part[VFS_NAME_MAX + 1];
        unsigned length = 0;
        while (*path && *path != '/') {
            if (length == VFS_NAME_MAX) return 0;
            part[length++] = *path++;
        }
        part[length] = 0;
        if (same_name(part, "..", false)) {
            vfs_entry_t* parent = ((vfs_entry_t*)node)->parent;
            if (parent) node = &parent->node;
        } else if (!same_name(part, ".", false)) {
            node = vfs_lookup(node, part);
        }
    }
    return node;
}

int vfs_read(vfs_node_t* node, uint64_t offset, void* buffer, uint64_t size)
{
    if (!node) return VFS_READ_MISSING;
    if (!node->ops->read) return VFS_READ_DENIED;
    uint64_t length = vfs_getsize(node);
    if (offset > length || size > length - offset) return VFS_READ_SIZE;
    if (!size) return VFS_READ_OK;
    if (!buffer) return VFS_READ_MEMORY;
    return node->ops->read(node, offset, buffer, size);
}

int vfs_write(vfs_node_t* node, uint64_t offset, const void* buffer, uint64_t size)
{
    if (!node || (node->flags & VFS_READONLY) || !node->ops->write) return VFS_WRITE_DENIED;
    if (!size) return VFS_WRITE_OK;
    if (!buffer) return VFS_WRITE_MEMORY;
    return node->ops->write(node, offset, buffer, size);
}

vfs_node_t* vfs_lookup(vfs_node_t* node, const char* name)
{
    return is_directory(node) && node->ops->lookup && valid_name(name) ?
           node->ops->lookup(node, name) : 0;
}

vfs_node_t* vfs_create(vfs_node_t* node, const char* name, uint32_t flags, uint64_t size)
{
    uint32_t type = flags & VFS_TYPE_MASK;
    if (!is_directory(node) || !node->ops->create || !valid_name(name) ||
        (node->flags & VFS_READONLY) || (flags & ~(VFS_TYPE_MASK | VFS_READONLY)) ||
        (type != VFS_FILE && (type != VFS_DIRECTORY || size))) return 0;
    return node->ops->create(node, name, flags, size);
}

int vfs_remove(vfs_node_t* node, const char* name)
{
    if (!node) return VFS_REMOVE_MISSING;
    if (!is_directory(node) || (node->flags & VFS_READONLY) || !node->ops->remove)
        return VFS_REMOVE_DENIED;
    if (!valid_name(name)) return VFS_REMOVE_MISSING;
    return node->ops->remove(node, name);
}

vfs_node_t* vfs_readdir(vfs_node_t* node, uint64_t index)
{
    return is_directory(node) && node->ops->readdir ? node->ops->readdir(node, index) : 0;
}

uint64_t vfs_getsize(vfs_node_t* node)
{
    return node && node->ops->getsize ? node->ops->getsize(node) : 0;
}
