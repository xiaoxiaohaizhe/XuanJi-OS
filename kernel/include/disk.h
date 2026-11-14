#ifndef DISK_H
#define DISK_H

#include <stdint.h>

/* ATA PIO 驱动（LBA28，主通道主盘）。
 * 所有函数返回 0 表示成功，负值表示失败；ata_last_error() 给出原因。 */

int ata_init(void);
int ata_read_sectors(uint32_t lba, uint8_t count, void* buffer);
int ata_write_sectors(uint32_t lba, uint8_t count, const void* buffer);
int ata_flush(void);

int ata_present(void);
uint32_t ata_sector_count(void);
const char* ata_last_error(void);

/* 兼容旧接口 */
static inline int ata_read_sector(uint32_t lba, uint8_t* buffer) {
    return ata_read_sectors(lba, 1, buffer);
}

static inline int ata_write_sector(uint32_t lba, uint8_t* buffer) {
    return ata_write_sectors(lba, 1, buffer);
}

#endif /* DISK_H */
