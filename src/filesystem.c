#include "filesystem.h"
#include "block_storage.h"
#include "console.h"
#include "elf64.h"
#include "memory.h"
#include "util.h"
#include "vmm.h"

#define SECTOR_SIZE 512
#define BLOCK_SECTORS 8
#define FAT_END 0x0ffffff8U

static struct {
    uint64_t fat_lba, data_lba, end_lba;
    uint32_t root, last_cluster, sectors_per_cluster;
} fat;

static uint16_t le16(const uint8_t* p)
{
    return p[0] | (uint16_t)p[1] << 8;
}

static uint32_t le32(const uint8_t* p)
{
    return le16(p) | (uint32_t)le16(p + 2) << 16;
}

static bool cluster_valid(uint32_t cluster)
{
    return cluster >= 2 && cluster <= fat.last_cluster;
}

static uint64_t cluster_lba(uint32_t cluster)
{
    return fat.data_lba + (uint64_t)(cluster - 2) * fat.sectors_per_cluster;
}

/* Some devices require all eight sectors to exist, even for a one-sector read. */
static const uint8_t* read_sectors(uint64_t lba, uint64_t* available)
{
    if (lba >= fat.end_lba) return 0;
    uint64_t start = get_min(lba, fat.end_lba - BLOCK_SECTORS);
    const uint8_t* data = block_storage_read_block(0, start);
    *available = BLOCK_SECTORS - (lba - start);
    return data ? data + (lba - start) * SECTOR_SIZE : 0;
}

static uint32_t next_cluster(uint32_t cluster)
{
    uint64_t available;
    uint64_t index = (uint64_t)cluster * 4;
    const uint8_t* data = read_sectors(fat.fat_lba + index / SECTOR_SIZE, &available);
    return data ? le32(data + index % SECTOR_SIZE) & 0x0fffffff : 0;
}

bool fat_read_at(uint32_t cluster, uint64_t offset, void* buffer, uint64_t size)
{
    if (!size) return true;
    if (!cluster_valid(cluster) || !buffer) return false;
    uint64_t cluster_bytes = fat.sectors_per_cluster * SECTOR_SIZE;
    uint64_t skip = offset / cluster_bytes;
    if (skip >= fat.last_cluster) return false;
    for (uint64_t i = 0; i < skip; i++) {
        cluster = next_cluster(cluster);
        if (!cluster_valid(cluster)) return false;
    }

    uint8_t* destination = buffer;
    uint64_t within = offset % cluster_bytes;
    for (uint32_t count = 0; count < fat.last_cluster && cluster_valid(cluster); count++) {
        while (within < cluster_bytes) {
            uint64_t available;
            const uint8_t* data = read_sectors(cluster_lba(cluster) + within / SECTOR_SIZE,
                                               &available);
            if (!data) return false;
            uint64_t head = within % SECTOR_SIZE;
            uint64_t bytes = get_min(size, get_min(cluster_bytes - within,
                                                   available * SECTOR_SIZE - head));
            memory_copy(destination, data + head, bytes);
            destination += bytes;
            within += bytes;
            size -= bytes;
            if (!size) return true;
        }
        within = 0;
        cluster = next_cluster(cluster);
    }
    return false;
}

static void short_name(char name[13], const uint8_t* entry)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 8 && entry[i] != ' '; i++)
        name[n++] = (i == 0 && entry[i] == 0x05) ? (char)0xe5 : entry[i];
    if (entry[8] != ' ') {
        name[n++] = '.';
        for (unsigned i = 8; i < 11 && entry[i] != ' '; i++) name[n++] = entry[i];
    }
    name[n] = 0;
}

static uint8_t name_checksum(const uint8_t* entry)
{
    uint8_t sum = 0;
    for (unsigned i = 0; i < 11; i++)
        sum = ((sum >> 1) | (sum << 7)) + entry[i];
    return sum;
}

typedef struct {
    uint16_t chars[260];
    unsigned expected, length;
    uint8_t checksum;
} long_name_t;

static void long_name_part(long_name_t* name, const uint8_t* entry)
{
    static const uint8_t positions[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    unsigned order = entry[0] & 0x1f;
    if ((entry[0] & 0x40) && order && order <= 20) {
        name->expected = order;
        name->length = order * 13;
        name->checksum = entry[13];
    }
    if (!order || order != name->expected || entry[13] != name->checksum ||
        entry[12] || le16(entry + 26) || (entry[0] & 0xa0)) {
        name->length = name->expected = 0;
        return;
    }
    for (unsigned i = 0; i < 13; i++)
        name->chars[(order - 1) * 13 + i] = le16(entry + positions[i]);
    name->expected--;
}

static bool decode_name(char* out, const long_name_t* name, const uint8_t* entry)
{
    if (!name->length || name->expected || name->checksum != name_checksum(entry))
        return false;
    unsigned n = 0;
    for (unsigned i = 0; i < name->length && name->chars[i]; i++) {
        uint32_t c = name->chars[i];
        if (c >= 0xd800 && c <= 0xdbff) {
            if (++i == name->length || name->chars[i] < 0xdc00 || name->chars[i] > 0xdfff)
                return false;
            c = 0x10000 + ((c - 0xd800) << 10) + (name->chars[i] - 0xdc00);
        }
        if (c == 0xffff || (c >= 0xdc00 && c <= 0xdfff) || c == '/' || c < 32)
            return false;
        unsigned bytes = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (n + bytes > VFS_NAME_MAX) return false;
        for (unsigned j = bytes - 1; j; j--) {
            out[n + j] = 0x80 | (c & 0x3f);
            c >>= 6;
        }
        static const uint8_t prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};
        out[n] = prefix[bytes] | c;
        n += bytes;
    }
    out[n] = 0;
    return n != 0;
}

bool fat_visit_directory(uint32_t cluster, bool (*visit)(const fat_entry_t*, void*), void* context)
{
    if (!cluster_valid(cluster)) return false;
    long_name_t name;
    name.expected = name.length = 0;
    for (uint32_t count = 0; count < fat.last_cluster; count++) {
        uint64_t sector = 0;
        while (sector < fat.sectors_per_cluster) {
            uint64_t available;
            const uint8_t* data = read_sectors(cluster_lba(cluster) + sector, &available);
            if (!data) return false;
            available = get_min(available, fat.sectors_per_cluster - sector);
            for (uint64_t offset = 0; offset < available * SECTOR_SIZE; offset += 32) {
                const uint8_t* raw = data + offset;
                if (!raw[0]) return true;
                if (raw[0] != 0xe5 && raw[11] == 0x0f) {
                    long_name_part(&name, raw);
                    continue;
                }
                if (raw[0] != 0xe5 && !(raw[11] & 0x08)) {
                    fat_entry_t entry;
                    short_name(entry.short_name, raw);
                    if (!decode_name(entry.name, &name, raw))
                        str_copy(entry.name, entry.short_name, true);
                    entry.cluster = ((uint32_t)le16(raw + 20) << 16 | le16(raw + 26)) & 0x0fffffff;
                    entry.size = le32(raw + 28);
                    entry.directory = (raw[11] & 0x10) != 0;
                    if (!visit(&entry, context)) return true;
                }
                name.expected = name.length = 0;
            }
            sector += available;
        }
        cluster = next_cluster(cluster);
        if (cluster >= FAT_END) return true;
        if (!cluster_valid(cluster)) return false;
    }
    return false;
}

static bool names_match(const char* wanted, const char* disk_name, bool omit_extension)
{
    while (*wanted && *disk_name) {
        unsigned char a = *wanted++, b = *disk_name++;
        if (a >= 'a' && a <= 'z') a -= 'a' - 'A';
        if (b >= 'a' && b <= 'z') b -= 'a' - 'A';
        if (a != b) return false;
    }
    return !*wanted && (!*disk_name || (omit_extension && *disk_name == '.'));
}

typedef struct {
    const char* name;
    fat_entry_t* result;
    bool found;
} lookup_t;

static bool match_entry(const fat_entry_t* entry, void* opaque)
{
    lookup_t* lookup = opaque;
    if (!names_match(lookup->name, entry->name, false) &&
        !names_match(lookup->name, entry->short_name, true)) return true;
    memory_copy(lookup->result, entry, sizeof(*entry));
    lookup->found = true;
    return false;
}

static bool find_entry(uint32_t cluster, const char* name, fat_entry_t* result)
{
    lookup_t lookup = {name, result, false};
    return fat_visit_directory(cluster, match_entry, &lookup) && lookup.found;
}

uint64_t fs_cd(uint64_t cluster, const char* name)
{
    fat_entry_t entry;
    if (!find_entry(cluster, name, &entry) || !entry.directory) return 0;
    return entry.cluster ? entry.cluster : fat.root;
}

static bool print_entry(const fat_entry_t* entry, void* unused)
{
    (void)unused;
    con_write((char*)entry->short_name, 0x07);
    con_write(entry->directory ? "/\n" : "\n", 0x07);
    return true;
}

void fs_ls(uint64_t cluster)
{
    if (!fat_visit_directory(cluster, print_entry, 0))
        con_write("FAT directory read failed\n", 0x04);
}

void fs_cat(uint64_t cluster, const char* name)
{
    fat_entry_t entry;
    if (!find_entry(cluster, name, &entry) || entry.directory) {
        con_write("File missing\n", 0x04);
        return;
    }
    char data[513];
    for (uint64_t offset = 0; offset < entry.size;) {
        uint64_t bytes = get_min(entry.size - offset, sizeof(data) - 1);
        if (!fat_read_at(entry.cluster, offset, data, bytes)) {
            con_write("FAT file read failed\n", 0x04);
            return;
        }
        data[bytes] = 0;
        con_write(data, 0x07);
        offset += bytes;
    }
}

void fs_exec(uint64_t cluster, const char* name)
{
    fat_entry_t entry;
    if (!find_entry(cluster, name, &entry) || entry.directory || !entry.size ||
        entry.size > 32 * 1024 * 1024 || entry.size / PAGE_SIZE + 32 >= mem_get_free_page_count()) {
        con_write("Program missing or invalid size\n", 0x04);
        return;
    }
    char* data = vm_alloc(entry.size, 0, VM_FLAGS_DEFAULT);
    if (fat_read_at(entry.cluster, 0, data, entry.size)) parse_ELF(data, entry.size);
    else con_write("FAT program read failed\n", 0x04);
    vm_free(data);
}

uint64_t fs_root(void) { return fat.root; }

void fs_init(void)
{
    memory_zero(&fat, sizeof(fat));
    const uint8_t* boot = block_storage_read_block(0, 0);
    if (!boot || le16(boot + 510) != 0xaa55) return;
    uint64_t partition = le32(boot + 446 + 8);
    uint64_t partition_sectors = le32(boot + 446 + 12);
    boot = block_storage_read_block(0, partition);
    if (!boot) return;

    uint32_t sectors_per_cluster = boot[13];
    uint32_t reserved = le16(boot + 14);
    uint32_t fats = boot[16];
    uint32_t fat_size = le32(boot + 36);
    uint32_t root = le32(boot + 44) & 0x0fffffff;
    uint64_t total = le16(boot + 19);
    if (!total) total = le32(boot + 32);
    uint64_t first = reserved + (uint64_t)fats * fat_size;
    if (le16(boot + 510) != 0xaa55 || le16(boot + 11) != SECTOR_SIZE ||
        !reserved || !fats || !fat_size || !sectors_per_cluster || sectors_per_cluster > 128 ||
        (sectors_per_cluster & (sectors_per_cluster - 1)) || first >= total ||
        total < BLOCK_SECTORS || (partition && total > partition_sectors)) {
        con_write("Invalid FAT32 BPB\n", 0x04);
        return;
    }
    uint64_t last = (total - first) / sectors_per_cluster + 1;
    last = get_min(last, (uint64_t)fat_size * SECTOR_SIZE / 4 - 1);
    if (last >= 0x0ffffff0 || root < 2 || root > last) return;

    fat.end_lba = partition + total;
    fat.fat_lba = partition + reserved;
    fat.data_lba = partition + first;
    fat.sectors_per_cluster = sectors_per_cluster;
    fat.last_cluster = last;
    fat.root = root;
    con_write("Root cluster: ", 0x07);
    print_uint64_dec(root);
    con_write("\n", 0x07);
}
