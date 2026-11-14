#include "disk.h"

#include "console.h"
#include "io.h"
#include "kernel.h"
#include "string.h"

#define ATA_PRIMARY_BASE 0x1F0
#define ATA_PRIMARY_CONTROL 0x3F6

#define ATA_REG_DATA 0x00
#define ATA_REG_ERROR 0x01
#define ATA_REG_SECTOR_COUNT 0x02
#define ATA_REG_LBA_LOW 0x03
#define ATA_REG_LBA_MID 0x04
#define ATA_REG_LBA_HIGH 0x05
#define ATA_REG_DRIVE 0x06
#define ATA_REG_STATUS 0x07
#define ATA_REG_COMMAND 0x07

#define ATA_STATUS_ERR 0x01
#define ATA_STATUS_DRQ 0x08
#define ATA_STATUS_DF 0x20
#define ATA_STATUS_BSY 0x80
#define ATA_STATUS_READY 0x40

#define ATA_CMD_READ_PIO 0x20
#define ATA_CMD_WRITE_PIO 0x30
#define ATA_CMD_CACHE_FLUSH 0xE7
#define ATA_CMD_IDENTIFY 0xEC

#define ATA_TIMEOUT_LOOPS 4000000u
#define MAX_LBA28 0x0FFFFFFFu

static int drive_present = 0;
static uint32_t total_sectors = 0;
static const char* last_error = "";

static inline uint8_t status_read(void) {
    return inb(ATA_PRIMARY_BASE + ATA_REG_STATUS);
}

/* 选盘后需要约 400ns 才能读到有效状态：读 4 次备用状态端口即可 */
static void ata_delay_400ns(void) {
    for (int i = 0; i < 4; i++) {
        (void)inb(ATA_PRIMARY_CONTROL);
    }
}

static int wait_not_busy(void) {
    for (uint32_t i = 0; i < ATA_TIMEOUT_LOOPS; i++) {
        uint8_t status = status_read();
        if (status == 0xFF) {
            last_error = "no drive (floating bus)";
            return -1;
        }
        if ((status & ATA_STATUS_BSY) == 0) {
            return 0;
        }
    }
    last_error = "timeout: BSY never cleared";
    return -1;
}

static int wait_drq(void) {
    for (uint32_t i = 0; i < ATA_TIMEOUT_LOOPS; i++) {
        uint8_t status = status_read();
        if (status == 0xFF) {
            last_error = "no drive (floating bus)";
            return -1;
        }
        if (status & ATA_STATUS_ERR) {
            last_error = "device error (ERR set)";
            return -1;
        }
        if (status & ATA_STATUS_DF) {
            last_error = "device fault (DF set)";
            return -1;
        }
        if ((status & ATA_STATUS_BSY) == 0 && (status & ATA_STATUS_DRQ)) {
            return 0;
        }
    }
    last_error = "timeout: DRQ never asserted";
    return -1;
}

static void select_drive(uint32_t lba) {
    outb(ATA_PRIMARY_BASE + ATA_REG_DRIVE,
         (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_delay_400ns();
}

int ata_init(void) {
    drive_present = 0;
    total_sectors = 0;
    last_error = "";

    outb(ATA_PRIMARY_BASE + ATA_REG_DRIVE, 0xA0); /* 主盘 */
    ata_delay_400ns();

    outb(ATA_PRIMARY_BASE + ATA_REG_SECTOR_COUNT, 0);
    outb(ATA_PRIMARY_BASE + ATA_REG_LBA_LOW, 0);
    outb(ATA_PRIMARY_BASE + ATA_REG_LBA_MID, 0);
    outb(ATA_PRIMARY_BASE + ATA_REG_LBA_HIGH, 0);
    outb(ATA_PRIMARY_BASE + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    ata_delay_400ns();

    uint8_t status = status_read();
    if (status == 0 || status == 0xFF) {
        last_error = "no ATA drive on primary master";
        return -1;
    }
    if (wait_not_busy() != 0) {
        return -1;
    }
    if (inb(ATA_PRIMARY_BASE + ATA_REG_LBA_MID) != 0 ||
        inb(ATA_PRIMARY_BASE + ATA_REG_LBA_HIGH) != 0) {
        last_error = "drive is not ATA (ATAPI?)";
        return -1;
    }
    if (wait_drq() != 0) {
        return -1;
    }

    uint16_t identify[256];
    for (int i = 0; i < 256; i++) {
        identify[i] = inw(ATA_PRIMARY_BASE + ATA_REG_DATA);
    }

    total_sectors = ((uint32_t)identify[61] << 16) | identify[60];
    if (total_sectors == 0) {
        last_error = "drive reports 0 sectors";
        return -1;
    }

    drive_present = 1;
    return 0;
}

int ata_read_sectors(uint32_t lba, uint8_t count, void* buffer) {
    if (!drive_present) {
        last_error = "no drive";
        return -1;
    }
    if (count == 0) {
        return 0;
    }
    if (lba >= MAX_LBA28 || lba + count > total_sectors) {
        last_error = "read beyond end of disk";
        return -1;
    }
    uint8_t* target = (uint8_t*)buffer;

    for (uint8_t sector = 0; sector < count; sector++) {
        uint32_t current = lba + sector;
        if (wait_not_busy() != 0) {
            return -1;
        }
        select_drive(current);
        outb(ATA_PRIMARY_BASE + ATA_REG_SECTOR_COUNT, 1);
        outb(ATA_PRIMARY_BASE + ATA_REG_LBA_LOW, (uint8_t)(current & 0xFF));
        outb(ATA_PRIMARY_BASE + ATA_REG_LBA_MID, (uint8_t)((current >> 8) & 0xFF));
        outb(ATA_PRIMARY_BASE + ATA_REG_LBA_HIGH, (uint8_t)((current >> 16) & 0xFF));
        outb(ATA_PRIMARY_BASE + ATA_REG_COMMAND, ATA_CMD_READ_PIO);

        if (wait_drq() != 0) {
            return -1;
        }
        uint16_t* words = (uint16_t*)(target + (uint32_t)sector * 512);
        for (int i = 0; i < 256; i++) {
            words[i] = inw(ATA_PRIMARY_BASE + ATA_REG_DATA);
        }
        ata_delay_400ns();
    }
    return 0;
}

int ata_write_sectors(uint32_t lba, uint8_t count, const void* buffer) {
    if (!drive_present) {
        last_error = "no drive";
        return -1;
    }
    if (count == 0) {
        return 0;
    }
    if (lba >= MAX_LBA28 || lba + count > total_sectors) {
        last_error = "write beyond end of disk";
        return -1;
    }
    const uint8_t* source = (const uint8_t*)buffer;

    for (uint8_t sector = 0; sector < count; sector++) {
        uint32_t current = lba + sector;
        if (wait_not_busy() != 0) {
            return -1;
        }
        select_drive(current);
        outb(ATA_PRIMARY_BASE + ATA_REG_SECTOR_COUNT, 1);
        outb(ATA_PRIMARY_BASE + ATA_REG_LBA_LOW, (uint8_t)(current & 0xFF));
        outb(ATA_PRIMARY_BASE + ATA_REG_LBA_MID, (uint8_t)((current >> 8) & 0xFF));
        outb(ATA_PRIMARY_BASE + ATA_REG_LBA_HIGH, (uint8_t)((current >> 16) & 0xFF));
        outb(ATA_PRIMARY_BASE + ATA_REG_COMMAND, ATA_CMD_WRITE_PIO);

        if (wait_drq() != 0) {
            return -1;
        }
        const uint16_t* words =
            (const uint16_t*)(source + (uint32_t)sector * 512);
        for (int i = 0; i < 256; i++) {
            outw(ATA_PRIMARY_BASE + ATA_REG_DATA, words[i]);
        }
        ata_delay_400ns();
    }

    return ata_flush();
}

int ata_flush(void) {
    if (!drive_present) {
        return -1;
    }
    if (wait_not_busy() != 0) {
        return -1;
    }
    outb(ATA_PRIMARY_BASE + ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    ata_delay_400ns();
    for (uint32_t i = 0; i < ATA_TIMEOUT_LOOPS; i++) {
        uint8_t status = status_read();
        if ((status & ATA_STATUS_BSY) == 0) {
            return (status & ATA_STATUS_ERR) ? -1 : 0;
        }
    }
    last_error = "timeout: cache flush";
    return -1;
}

int ata_present(void) {
    return drive_present;
}

uint32_t ata_sector_count(void) {
    return total_sectors;
}

const char* ata_last_error(void) {
    return last_error;
}
