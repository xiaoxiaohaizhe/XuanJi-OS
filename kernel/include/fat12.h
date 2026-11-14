#ifndef FAT12_H
#define FAT12_H

#include <stdint.h>

/* FAT12 文件系统（仅根目录，8.3 文件名）。
 *
 * 与旧版相比的关键修复：
 *  - 校验 BPB，非 FAT12 卷直接报错而不是把垃圾当几何参数；
 *  - 真正的簇分配器：分配时写 FAT 表项，删除时回收整条簇链；
 *  - 读写走完整簇链，不再固定 512 字节、不再固定 cluster 2；
 *  - 同名文件按覆盖处理，不再产生重复目录项。 */

enum Fat12Result {
    FAT12_OK = 0,
    FAT12_ERR_NO_DISK = -1,
    FAT12_ERR_NOT_FAT12 = -2,
    FAT12_ERR_IO = -3,
    FAT12_ERR_NAME = -4,      /* 名称非法或超过 8.3 */
    FAT12_ERR_NOT_FOUND = -5,
    FAT12_ERR_ROOT_FULL = -6,
    FAT12_ERR_NO_SPACE = -7,
    FAT12_ERR_IS_DIR = -8,
    FAT12_ERR_TOO_LARGE = -9,
};

struct Fat12Info {
    uint16_t bytes_per_sector;
    uint8_t sectors_per_cluster;
    uint16_t reserved_sectors;
    uint8_t num_fats;
    uint16_t root_entries;
    uint16_t fat_size;      /* 每个 FAT 占用的扇区数 */
    uint32_t total_sectors;
    uint32_t root_dir_sectors;
    uint32_t data_start;    /* 数据区第一个扇区 */
    uint32_t cluster_count;
    uint32_t cluster_bytes;
};

int fat12_init(void);
const struct Fat12Info* fat12_info(void);
const char* fat12_strerror(int error);

void fat12_list_root(void);

int fat12_stat(const char* name, uint32_t* size, uint8_t* attributes);
int fat12_read_file(const char* name, void* buffer, uint32_t buffer_size,
                    uint32_t* out_size);
int fat12_write_file(const char* name, const void* data, uint32_t size);
int fat12_delete_file(const char* name);
int fat12_free_clusters(void);

#endif /* FAT12_H */
