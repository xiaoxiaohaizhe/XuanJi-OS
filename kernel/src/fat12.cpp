#include "fat12.h"

#include "console.h"
#include "disk.h"
#include "kernel.h"
#include "string.h"

#define SECTOR_SIZE 512u
#define DIR_ENTRY_SIZE 32u
#define ENTRIES_PER_SECTOR (SECTOR_SIZE / DIR_ENTRY_SIZE)

#define FAT12_END_OF_CHAIN 0xFF8u
#define FAT12_BAD_CLUSTER 0xFF7u
#define FAT12_FREE 0x000u

#define ATTR_READ_ONLY 0x01
#define ATTR_HIDDEN 0x02
#define ATTR_SYSTEM 0x04
#define ATTR_VOLUME_ID 0x08
#define ATTR_DIRECTORY 0x10
#define ATTR_ARCHIVE 0x20
#define ATTR_LONG_NAME 0x0F

struct Fat12BootSector {
    uint8_t jump[3];
    uint8_t oem[8];
    uint16_t bytes_per_sector;
    uint8_t sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t num_fats;
    uint16_t root_entries;
    uint16_t total_sectors_16;
    uint8_t media;
    uint16_t fat_size;
    uint16_t sectors_per_track;
    uint16_t num_heads;
    uint32_t hidden_sectors;
    uint32_t total_sectors_32;
} __attribute__((packed));

struct DirEntry {
    uint8_t name[11];
    uint8_t attributes;
    uint8_t nt_reserved;
    uint8_t creation_tenths;
    uint16_t creation_time;
    uint16_t creation_date;
    uint16_t access_date;
    uint16_t cluster_high;
    uint16_t write_time;
    uint16_t write_date;
    uint16_t cluster;
    uint32_t size;
} __attribute__((packed));

static struct Fat12Info info;
static int mounted = 0;

static uint8_t boot_sector_buffer[SECTOR_SIZE];
static uint8_t sector_buffer[SECTOR_SIZE];
static uint8_t fat_buffer[SECTOR_SIZE];

/* ---------------- 基础读写 ---------------- */

static int read_sector(uint32_t lba, void* buffer) {
    return ata_read_sectors(lba, 1, buffer);
}

static int write_sector(uint32_t lba, const void* buffer) {
    return ata_write_sectors(lba, 1, buffer);
}

static inline uint32_t root_dir_start(void) {
    return (uint32_t)info.reserved_sectors +
           (uint32_t)info.num_fats * (uint32_t)info.fat_size;
}

static inline uint32_t cluster_to_sector(uint16_t cluster) {
    return info.data_start +
           ((uint32_t)cluster - 2u) * (uint32_t)info.sectors_per_cluster;
}

static inline int valid_cluster(uint16_t cluster) {
    return cluster >= 2 && (uint32_t)cluster < info.cluster_count + 2u;
}

/* ---------------- FAT 表访问 ---------------- */

/* 从第一个 FAT 副本读字节（可能跨扇区） */
static int fat_read_bytes(uint32_t offset, uint8_t* out, uint32_t count) {
    uint32_t sector = (uint32_t)info.reserved_sectors + offset / SECTOR_SIZE;
    uint32_t inner = offset % SECTOR_SIZE;

    while (count > 0) {
        if (read_sector(sector, fat_buffer) != 0) {
            return -1;
        }
        uint32_t chunk = SECTOR_SIZE - inner;
        if (chunk > count) {
            chunk = count;
        }
        memcpy(out, fat_buffer + inner, chunk);
        out += chunk;
        count -= chunk;
        sector++;
        inner = 0;
    }
    return 0;
}

/* 写所有 FAT 副本（读-改-写，可能跨扇区） */
static int fat_write_bytes(uint32_t offset, const uint8_t* data, uint32_t count) {
    for (uint8_t copy = 0; copy < info.num_fats; copy++) {
        uint32_t sector =
            (uint32_t)info.reserved_sectors + (uint32_t)copy * info.fat_size +
            offset / SECTOR_SIZE;
        uint32_t inner = offset % SECTOR_SIZE;
        const uint8_t* cursor = data;
        uint32_t remaining = count;

        while (remaining > 0) {
            if (read_sector(sector, fat_buffer) != 0) {
                return -1;
            }
            uint32_t chunk = SECTOR_SIZE - inner;
            if (chunk > remaining) {
                chunk = remaining;
            }
            memcpy(fat_buffer + inner, cursor, chunk);
            if (write_sector(sector, fat_buffer) != 0) {
                return -1;
            }
            cursor += chunk;
            remaining -= chunk;
            sector++;
            inner = 0;
        }
    }
    return 0;
}

static int fat_get(uint16_t cluster, uint16_t* value) {
    uint32_t offset = (uint32_t)cluster + ((uint32_t)cluster >> 1);
    uint8_t pair[2];
    if (fat_read_bytes(offset, pair, 2) != 0) {
        return -1;
    }
    uint16_t raw = (uint16_t)(pair[0] | (pair[1] << 8));
    *value = (cluster & 1u) ? (uint16_t)((raw >> 4) & 0x0FFFu)
                            : (uint16_t)(raw & 0x0FFFu);
    return 0;
}

static int fat_set(uint16_t cluster, uint16_t value) {
    uint32_t offset = (uint32_t)cluster + ((uint32_t)cluster >> 1);
    uint8_t pair[2];
    if (fat_read_bytes(offset, pair, 2) != 0) {
        return -1;
    }
    uint16_t raw = (uint16_t)(pair[0] | (pair[1] << 8));
    if (cluster & 1u) {
        raw = (uint16_t)((raw & 0x000Fu) | ((value & 0x0FFFu) << 4));
    } else {
        raw = (uint16_t)((raw & 0xF000u) | (value & 0x0FFFu));
    }
    pair[0] = (uint8_t)(raw & 0xFF);
    pair[1] = (uint8_t)(raw >> 8);
    return fat_write_bytes(offset, pair, 2);
}

/* ---------------- 簇链操作 ---------------- */

/* 返回 0 表示成功；*next 为 0xFFFF 表示链结束 */
static int cluster_next(uint16_t cluster, uint16_t* next) {
    uint16_t value;
    if (fat_get(cluster, &value) != 0) {
        return -1;
    }
    if (value >= FAT12_END_OF_CHAIN || value == FAT12_BAD_CLUSTER) {
        *next = 0xFFFF;
    } else if (value < 2) {
        *next = 0xFFFF; /* 损坏的链，按结束处理 */
    } else {
        *next = value;
    }
    return 0;
}

static int cluster_zero(uint16_t cluster) {
    memset(sector_buffer, 0, SECTOR_SIZE);
    uint32_t base = cluster_to_sector(cluster);
    for (uint32_t sector = 0; sector < info.sectors_per_cluster; sector++) {
        if (write_sector(base + sector, sector_buffer) != 0) {
            return -1;
        }
    }
    return 0;
}

static int cluster_allocate(uint16_t* out) {
    for (uint32_t cluster = 2; cluster < info.cluster_count + 2u; cluster++) {
        uint16_t value;
        if (fat_get((uint16_t)cluster, &value) != 0) {
            return FAT12_ERR_IO;
        }
        if (value == FAT12_FREE) {
            if (fat_set((uint16_t)cluster, 0x0FFF) != 0) {
                return FAT12_ERR_IO;
            }
            if (cluster_zero((uint16_t)cluster) != 0) {
                return FAT12_ERR_IO;
            }
            *out = (uint16_t)cluster;
            return FAT12_OK;
        }
    }
    return FAT12_ERR_NO_SPACE;
}

static int cluster_free_chain(uint16_t first) {
    uint16_t cluster = first;
    while (valid_cluster(cluster)) {
        uint16_t next;
        if (cluster_next(cluster, &next) != 0) {
            return -1;
        }
        if (fat_set(cluster, FAT12_FREE) != 0) {
            return -1;
        }
        if (next == 0xFFFF) {
            break;
        }
        cluster = next;
    }
    return 0;
}

static int cluster_write(uint16_t cluster, const uint8_t* data, uint32_t size) {
    uint32_t base = cluster_to_sector(cluster);
    uint32_t written = 0;

    for (uint32_t sector = 0; sector < info.sectors_per_cluster; sector++) {
        memset(sector_buffer, 0, SECTOR_SIZE);
        if (data != nullptr && written < size) {
            uint32_t chunk = size - written;
            if (chunk > SECTOR_SIZE) {
                chunk = SECTOR_SIZE;
            }
            memcpy(sector_buffer, data + written, chunk);
        }
        if (write_sector(base + sector, sector_buffer) != 0) {
            return FAT12_ERR_IO;
        }
        written += SECTOR_SIZE;
        if (written >= info.cluster_bytes) {
            break;
        }
    }
    return FAT12_OK;
}

/* ---------------- 根目录 ---------------- */

static int root_read_entry(uint32_t index, struct DirEntry* entry) {
    if (index >= info.root_entries) {
        return FAT12_ERR_NOT_FOUND;
    }
    uint32_t sector = root_dir_start() + index / ENTRIES_PER_SECTOR;
    uint32_t offset = (index % ENTRIES_PER_SECTOR) * DIR_ENTRY_SIZE;
    if (read_sector(sector, sector_buffer) != 0) {
        return FAT12_ERR_IO;
    }
    memcpy(entry, sector_buffer + offset, DIR_ENTRY_SIZE);
    return FAT12_OK;
}

static int root_write_entry(uint32_t index, const struct DirEntry* entry) {
    if (index >= info.root_entries) {
        return FAT12_ERR_NOT_FOUND;
    }
    uint32_t sector = root_dir_start() + index / ENTRIES_PER_SECTOR;
    uint32_t offset = (index % ENTRIES_PER_SECTOR) * DIR_ENTRY_SIZE;
    if (read_sector(sector, sector_buffer) != 0) {
        return FAT12_ERR_IO;
    }
    memcpy(sector_buffer + offset, entry, DIR_ENTRY_SIZE);
    if (write_sector(sector, sector_buffer) != 0) {
        return FAT12_ERR_IO;
    }
    return FAT12_OK;
}

static int root_find(const uint8_t name[11], uint32_t* index_out,
                     struct DirEntry* entry_out) {
    for (uint32_t index = 0; index < info.root_entries; index++) {
        struct DirEntry entry;
        int result = root_read_entry(index, &entry);
        if (result != FAT12_OK) {
            return result;
        }
        if (entry.name[0] == 0x00) {
            break; /* 目录结束 */
        }
        if (entry.name[0] == 0xE5 || (entry.attributes & ATTR_LONG_NAME) == ATTR_LONG_NAME) {
            continue;
        }
        if (memcmp(entry.name, name, 11) == 0) {
            *index_out = index;
            if (entry_out != nullptr) {
                *entry_out = entry;
            }
            return FAT12_OK;
        }
    }
    return FAT12_ERR_NOT_FOUND;
}

static int root_alloc_slot(uint32_t* index_out) {
    int deleted_slot = -1;
    for (uint32_t index = 0; index < info.root_entries; index++) {
        struct DirEntry entry;
        int result = root_read_entry(index, &entry);
        if (result != FAT12_OK) {
            return result;
        }
        if (entry.name[0] == 0x00) {
            *index_out = (deleted_slot >= 0) ? (uint32_t)deleted_slot : index;
            return FAT12_OK;
        }
        if (entry.name[0] == 0xE5 && deleted_slot < 0) {
            deleted_slot = (int)index;
        }
    }
    if (deleted_slot >= 0) {
        *index_out = (uint32_t)deleted_slot;
        return FAT12_OK;
    }
    return FAT12_ERR_ROOT_FULL;
}

/* ---------------- 名称处理 ---------------- */

static char name_upper(char c) {
    if (c >= 'a' && c <= 'z') {
        return (char)(c - 'a' + 'A');
    }
    return c;
}

static int valid_name_char(char c) {
    if ((uint8_t)c < 0x20) {
        return 0;
    }
    switch (c) {
        case ' ':
        case '"':
        case '*':
        case '+':
        case ',':
        case '/':
        case ':':
        case ';':
        case '<':
        case '=':
        case '>':
        case '?':
        case '[':
        case '\\':
        case ']':
        case '|':
            return 0;
        default:
            return 1;
    }
}

static int format_name(const char* path, uint8_t out[11]) {
    if (path == nullptr || *path == '\0') {
        return FAT12_ERR_NAME;
    }

    uint8_t name[11];
    memset(name, ' ', sizeof(name));

    uint32_t base_length = 0;
    uint32_t ext_length = 0;
    const char* cursor = path;

    while (*cursor != '\0' && *cursor != '.') {
        if (base_length >= 8 || !valid_name_char(*cursor)) {
            return FAT12_ERR_NAME;
        }
        name[base_length++] = (uint8_t)name_upper(*cursor);
        cursor++;
    }
    if (base_length == 0) {
        return FAT12_ERR_NAME;
    }
    if (*cursor == '.') {
        cursor++;
        while (*cursor != '\0') {
            if (ext_length >= 3 || !valid_name_char(*cursor)) {
                return FAT12_ERR_NAME;
            }
            name[8 + ext_length++] = (uint8_t)name_upper(*cursor);
            cursor++;
        }
    }

    memcpy(out, name, sizeof(name));
    return FAT12_OK;
}

static void entry_to_string(const struct DirEntry* entry, char* out,
                            uint32_t out_size) {
    uint32_t position = 0;
    for (uint32_t i = 0; i < 8 && position + 1 < out_size; i++) {
        if (entry->name[i] == ' ') {
            break;
        }
        out[position++] = (char)entry->name[i];
    }
    bool has_extension = entry->name[8] != ' ';
    if (has_extension && position + 1 < out_size) {
        out[position++] = '.';
        for (uint32_t i = 8; i < 11 && position + 1 < out_size; i++) {
            if (entry->name[i] == ' ') {
                break;
            }
            out[position++] = (char)entry->name[i];
        }
    }
    out[position] = '\0';
}

/* ---------------- 对外接口 ---------------- */

const char* fat12_strerror(int error) {
    switch (error) {
        case FAT12_OK:
            return "success";
        case FAT12_ERR_NO_DISK:
            return "no disk";
        case FAT12_ERR_NOT_FAT12:
            return "not a FAT12 volume";
        case FAT12_ERR_IO:
            return "I/O error";
        case FAT12_ERR_NAME:
            return "invalid name (8.3 required)";
        case FAT12_ERR_NOT_FOUND:
            return "no such file";
        case FAT12_ERR_ROOT_FULL:
            return "root directory is full";
        case FAT12_ERR_NO_SPACE:
            return "no free clusters";
        case FAT12_ERR_IS_DIR:
            return "is a directory";
        case FAT12_ERR_TOO_LARGE:
            return "file too large";
        default:
            return "unknown error";
    }
}

int fat12_init(void) {
    mounted = 0;
    memset(&info, 0, sizeof(info));

    if (!ata_present()) {
        printf("FAT12: no ATA disk (%s)\n", ata_last_error());
        return FAT12_ERR_NO_DISK;
    }
    if (read_sector(0, boot_sector_buffer) != 0) {
        printf("FAT12: cannot read boot sector\n");
        return FAT12_ERR_IO;
    }

    const struct Fat12BootSector* bpb =
        (const struct Fat12BootSector*)boot_sector_buffer;

    if (boot_sector_buffer[510] != 0x55 || boot_sector_buffer[511] != 0xAA) {
        printf("FAT12: missing 0x55AA signature, not a FAT volume\n");
        return FAT12_ERR_NOT_FAT12;
    }
    if (bpb->bytes_per_sector != SECTOR_SIZE) {
        printf("FAT12: unsupported sector size %u\n", bpb->bytes_per_sector);
        return FAT12_ERR_NOT_FAT12;
    }
    if (bpb->sectors_per_cluster == 0 ||
        (bpb->sectors_per_cluster & (bpb->sectors_per_cluster - 1)) != 0) {
        printf("FAT12: invalid sectors/cluster %u\n", bpb->sectors_per_cluster);
        return FAT12_ERR_NOT_FAT12;
    }
    if (bpb->reserved_sectors == 0 || bpb->num_fats == 0 || bpb->num_fats > 4 ||
        bpb->root_entries == 0 || bpb->fat_size == 0) {
        printf("FAT12: invalid BPB geometry\n");
        return FAT12_ERR_NOT_FAT12;
    }

    info.bytes_per_sector = bpb->bytes_per_sector;
    info.sectors_per_cluster = bpb->sectors_per_cluster;
    info.reserved_sectors = bpb->reserved_sectors;
    info.num_fats = bpb->num_fats;
    info.root_entries = bpb->root_entries;
    info.fat_size = bpb->fat_size;
    info.total_sectors =
        bpb->total_sectors_16 != 0 ? bpb->total_sectors_16 : bpb->total_sectors_32;
    info.root_dir_sectors =
        ((uint32_t)info.root_entries * DIR_ENTRY_SIZE + SECTOR_SIZE - 1) /
        SECTOR_SIZE;
    info.data_start = root_dir_start() + info.root_dir_sectors;
    info.cluster_bytes = (uint32_t)info.sectors_per_cluster * SECTOR_SIZE;

    if (info.total_sectors == 0 || info.data_start >= info.total_sectors) {
        printf("FAT12: BPB total sectors (%u) inconsistent with data start (%u)\n",
               info.total_sectors, info.data_start);
        return FAT12_ERR_NOT_FAT12;
    }

    info.cluster_count = (info.total_sectors - info.data_start) /
                         info.sectors_per_cluster;

    if (info.cluster_count == 0 || info.cluster_count >= 4085) {
        printf("FAT12: cluster count %u is not valid for FAT12\n",
               info.cluster_count);
        return FAT12_ERR_NOT_FAT12;
    }

    /* FAT 表是否足够容纳所有簇（每 12 位一项） */
    uint32_t needed_bytes = ((info.cluster_count + 2u) * 3u + 1u) / 2u;
    uint32_t needed_sectors = (needed_bytes + SECTOR_SIZE - 1) / SECTOR_SIZE;
    if (info.fat_size < needed_sectors) {
        printf("FAT12: FAT too small (%u < %u sectors)\n", info.fat_size,
               needed_sectors);
        return FAT12_ERR_NOT_FAT12;
    }

    mounted = 1;
    return FAT12_OK;
}

const struct Fat12Info* fat12_info(void) {
    return mounted ? &info : nullptr;
}

void fat12_list_root(void) {
    if (!mounted) {
        printf("ls: file system not mounted\n");
        return;
    }

    uint32_t files = 0;
    for (uint32_t index = 0; index < info.root_entries; index++) {
        struct DirEntry entry;
        if (root_read_entry(index, &entry) != FAT12_OK) {
            printf("ls: I/O error\n");
            return;
        }
        if (entry.name[0] == 0x00) {
            break;
        }
        if (entry.name[0] == 0xE5) {
            continue;
        }
        if ((entry.attributes & ATTR_LONG_NAME) == ATTR_LONG_NAME ||
            (entry.attributes & ATTR_VOLUME_ID) != 0) {
            continue;
        }
        char name[13];
        entry_to_string(&entry, name, sizeof(name));
        if (entry.attributes & ATTR_DIRECTORY) {
            printf("%-12s <DIR>\n", name);
        } else {
            printf("%-12s %u B\n", name, entry.size);
        }
        files++;
    }

    if (files == 0) {
        printf("(empty)\n");
    }
}

int fat12_stat(const char* name, uint32_t* size, uint8_t* attributes) {
    if (!mounted) {
        return FAT12_ERR_NO_DISK;
    }
    uint8_t formatted[11];
    int result = format_name(name, formatted);
    if (result != FAT12_OK) {
        return result;
    }
    struct DirEntry entry;
    uint32_t index;
    result = root_find(formatted, &index, &entry);
    if (result != FAT12_OK) {
        return result;
    }
    if (size != nullptr) {
        *size = entry.size;
    }
    if (attributes != nullptr) {
        *attributes = entry.attributes;
    }
    return FAT12_OK;
}

int fat12_read_file(const char* name, void* buffer, uint32_t buffer_size,
                    uint32_t* out_size) {
    if (out_size != nullptr) {
        *out_size = 0;
    }
    if (!mounted) {
        return FAT12_ERR_NO_DISK;
    }
    uint8_t formatted[11];
    int result = format_name(name, formatted);
    if (result != FAT12_OK) {
        return result;
    }

    struct DirEntry entry;
    uint32_t index;
    result = root_find(formatted, &index, &entry);
    if (result != FAT12_OK) {
        return result;
    }
    if (entry.attributes & ATTR_DIRECTORY) {
        return FAT12_ERR_IS_DIR;
    }

    uint32_t to_read = entry.size;
    if (to_read > buffer_size) {
        to_read = buffer_size;
    }

    uint8_t* target = (uint8_t*)buffer;
    uint32_t copied = 0;
    uint16_t cluster = entry.cluster;

    while (copied < to_read) {
        if (!valid_cluster(cluster)) {
            break; /* 簇链损坏或 size 与实际不符 */
        }
        uint32_t base = cluster_to_sector(cluster);
        for (uint32_t sector = 0;
             sector < info.sectors_per_cluster && copied < to_read; sector++) {
            if (read_sector(base + sector, sector_buffer) != 0) {
                return FAT12_ERR_IO;
            }
            uint32_t chunk = to_read - copied;
            if (chunk > SECTOR_SIZE) {
                chunk = SECTOR_SIZE;
            }
            memcpy(target + copied, sector_buffer, chunk);
            copied += chunk;
        }
        uint16_t next;
        if (cluster_next(cluster, &next) != 0) {
            return FAT12_ERR_IO;
        }
        if (next == 0xFFFF) {
            break;
        }
        cluster = next;
    }

    if (out_size != nullptr) {
        *out_size = copied;
    }
    return FAT12_OK;
}

int fat12_write_file(const char* name, const void* data, uint32_t size) {
    if (!mounted) {
        return FAT12_ERR_NO_DISK;
    }
    uint8_t formatted[11];
    int result = format_name(name, formatted);
    if (result != FAT12_OK) {
        return result;
    }

    uint32_t index = 0;
    struct DirEntry entry;
    memset(&entry, 0, sizeof(entry));
    result = root_find(formatted, &index, &entry);

    if (result == FAT12_OK) {
        if (entry.attributes & ATTR_DIRECTORY) {
            return FAT12_ERR_IS_DIR;
        }
        if (entry.cluster != 0 && cluster_free_chain(entry.cluster) != 0) {
            return FAT12_ERR_IO;
        }
    } else if (result == FAT12_ERR_NOT_FOUND) {
        result = root_alloc_slot(&index);
        if (result != FAT12_OK) {
            return result;
        }
        memset(&entry, 0, sizeof(entry));
        memcpy(entry.name, formatted, 11);
        entry.attributes = ATTR_ARCHIVE;
    } else {
        return result;
    }

    uint32_t needed_clusters =
        (size == 0) ? 0 : (size + info.cluster_bytes - 1) / info.cluster_bytes;
    if (needed_clusters > info.cluster_count) {
        return FAT12_ERR_TOO_LARGE;
    }

    if (needed_clusters == 0) {
        entry.cluster = 0;
        entry.size = 0;
        result = root_write_entry(index, &entry);
        return (result == FAT12_OK) ? FAT12_OK : result;
    }

    uint16_t first_cluster = 0;
    uint16_t previous_cluster = 0;
    const uint8_t* bytes = (const uint8_t*)data;

    for (uint32_t i = 0; i < needed_clusters; i++) {
        uint16_t cluster;
        result = cluster_allocate(&cluster);
        if (result != FAT12_OK) {
            if (first_cluster != 0) {
                cluster_free_chain(first_cluster);
            }
            return result;
        }

        if (i == 0) {
            first_cluster = cluster;
        } else if (fat_set(previous_cluster, cluster) != 0) {
            cluster_free_chain(first_cluster);
            return FAT12_ERR_IO;
        }

        uint32_t offset = i * info.cluster_bytes;
        uint32_t chunk = size - offset;
        if (chunk > info.cluster_bytes) {
            chunk = info.cluster_bytes;
        }
        if (cluster_write(cluster, bytes == nullptr ? nullptr : bytes + offset,
                          chunk) != FAT12_OK) {
            cluster_free_chain(first_cluster);
            return FAT12_ERR_IO;
        }
        previous_cluster = cluster;
    }

    if (fat_set(previous_cluster, 0x0FFF) != 0) {
        cluster_free_chain(first_cluster);
        return FAT12_ERR_IO;
    }

    entry.cluster = first_cluster;
    entry.size = size;
    entry.attributes = (uint8_t)((entry.attributes & ~ATTR_DIRECTORY) | ATTR_ARCHIVE);

    result = root_write_entry(index, &entry);
    if (result != FAT12_OK) {
        return result;
    }
    return (ata_flush() == 0) ? FAT12_OK : FAT12_ERR_IO;
}

int fat12_delete_file(const char* name) {
    if (!mounted) {
        return FAT12_ERR_NO_DISK;
    }
    uint8_t formatted[11];
    int result = format_name(name, formatted);
    if (result != FAT12_OK) {
        return result;
    }

    struct DirEntry entry;
    uint32_t index;
    result = root_find(formatted, &index, &entry);
    if (result != FAT12_OK) {
        return result;
    }
    if (entry.attributes & ATTR_DIRECTORY) {
        return FAT12_ERR_IS_DIR;
    }

    if (entry.cluster != 0 && cluster_free_chain(entry.cluster) != 0) {
        return FAT12_ERR_IO;
    }

    entry.name[0] = 0xE5;
    result = root_write_entry(index, &entry);
    if (result != FAT12_OK) {
        return result;
    }
    return (ata_flush() == 0) ? FAT12_OK : FAT12_ERR_IO;
}

int fat12_free_clusters(void) {
    if (!mounted) {
        return 0;
    }
    uint32_t free_clusters = 0;
    for (uint32_t cluster = 2; cluster < info.cluster_count + 2u; cluster++) {
        uint16_t value;
        if (fat_get((uint16_t)cluster, &value) != 0) {
            return 0;
        }
        if (value == FAT12_FREE) {
            free_clusters++;
        }
    }
    return (int)free_clusters;
}
