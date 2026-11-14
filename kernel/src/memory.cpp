#include "memory.h"

#include "console.h"
#include "string.h"

/* GRUB Multiboot 信息结构（只声明用到的字段） */
struct MultibootInfo {
    uint32_t flags;
    uint32_t mem_lower;
    uint32_t mem_upper;
    uint32_t boot_device;
    uint32_t cmdline;
    uint32_t mods_count;
    uint32_t mods_addr;
    uint32_t syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
    uint32_t drives_length;
    uint32_t drives_addr;
    uint32_t config_table;
    uint32_t boot_loader_name;
    uint32_t apm_table;
    uint32_t vbe_control_info;
    uint32_t vbe_mode_info;
    uint16_t vbe_mode;
    uint16_t vbe_interface_seg;
    uint16_t vbe_interface_off;
    uint16_t vbe_interface_len;
} __attribute__((packed));

struct MultibootMmapEntry {
    uint32_t size;
    uint64_t addr;
    uint64_t len;
    uint32_t type;
} __attribute__((packed));

#define MULTIBOOT_INFO_MEMORY_MAP (1u << 6)
#define MULTIBOOT_MEMORY_AVAILABLE 1u
#define FOUR_GIGABYTES 0x100000000ull

static uint32_t* page_bitmap = nullptr;
static uint32_t total_pages = 0;
static uint32_t used_pages = 0;
static uint32_t memory_limit = 0;

static inline void bitmap_set(uint32_t page) {
    page_bitmap[page >> 5] |= (uint32_t)1 << (page & 31);
}

static inline void bitmap_clear(uint32_t page) {
    page_bitmap[page >> 5] &= ~((uint32_t)1 << (page & 31));
}

static inline int bitmap_test(uint32_t page) {
    return (page_bitmap[page >> 5] >> (page & 31)) & 1u;
}

/* 把 [start, end) 区间标记为已占用（只统计原本空闲的页） */
static void reserve_range(uint32_t start, uint32_t end) {
    if (end <= start) {
        return;
    }
    if (start < PAGE_SIZE) {
        start = 0;
    }
    uint32_t first = align_down(start, PAGE_SIZE) / PAGE_SIZE;
    uint32_t last = align_up(end, PAGE_SIZE) / PAGE_SIZE;
    if (last > total_pages) {
        last = total_pages;
    }
    for (uint32_t page = first; page < last; page++) {
        if (!bitmap_test(page)) {
            bitmap_set(page);
            used_pages++;
        }
    }
}

static void free_range(uint32_t start, uint32_t end) {
    if (end <= start) {
        return;
    }
    uint32_t first = align_up(start, PAGE_SIZE) / PAGE_SIZE;
    uint32_t last = align_down(end, PAGE_SIZE) / PAGE_SIZE;
    if (last > total_pages) {
        last = total_pages;
    }
    for (uint32_t page = first; page < last; page++) {
        if (bitmap_test(page)) {
            bitmap_clear(page);
            used_pages--;
        }
    }
}

void pmm_init(uint32_t mb_info_addr) {
    MultibootInfo* info = (MultibootInfo*)mb_info_addr;
    if (info == nullptr || (info->flags & MULTIBOOT_INFO_MEMORY_MAP) == 0) {
        panic("PMM: bootloader did not provide a memory map");
    }

    /* 1. 统计可用的最高物理地址（32 位地址空间，超过 4GB 的部分截断） */
    uint64_t highest = 0;
    uint32_t cursor = info->mmap_addr;
    uint32_t mmap_end = info->mmap_addr + info->mmap_length;
    while (cursor < mmap_end) {
        MultibootMmapEntry* entry = (MultibootMmapEntry*)cursor;
        if (entry->size < sizeof(MultibootMmapEntry) - sizeof(entry->size)) {
            break; /* 损坏的映射表，停止解析 */
        }
        if (entry->type == MULTIBOOT_MEMORY_AVAILABLE) {
            uint64_t end = entry->addr + entry->len;
            if (entry->addr < FOUR_GIGABYTES) {
                if (end > FOUR_GIGABYTES) {
                    end = FOUR_GIGABYTES;
                }
                if (end > highest) {
                    highest = end;
                }
            }
        }
        cursor += entry->size + 4;
    }

    if (highest < 2 * 1024 * 1024) {
        panic("PMM: only %u KB of usable memory detected", (uint32_t)(highest / 1024));
    }

    memory_limit = align_down((uint32_t)(highest > 0xFFFFF000ull ? 0xFFFFF000ull : highest),
                              PAGE_SIZE);
    total_pages = memory_limit / PAGE_SIZE;

    /* 2. 位图紧跟在（对齐到页的）内核映像之后 */
    uint32_t bitmap_address = align_up((uint32_t)&__kernel_end, PAGE_SIZE);
    uint32_t bitmap_size = align_up((total_pages + 7) / 8, PAGE_SIZE);
    page_bitmap = (uint32_t*)bitmap_address;
    uint32_t kernel_reserved_end = bitmap_address + bitmap_size;

    if (kernel_reserved_end >= memory_limit) {
        panic("PMM: kernel image (%u KB) does not fit in usable memory", 
              kernel_reserved_end / 1024);
    }

    /* 3. 初始全部标记为占用 */
    memset(page_bitmap, 0xFF, (total_pages + 7) / 8);
    used_pages = total_pages;

    /* 4. 释放 GRUB 报告为可用的区间 */
    cursor = info->mmap_addr;
    while (cursor < mmap_end) {
        MultibootMmapEntry* entry = (MultibootMmapEntry*)cursor;
        if (entry->size < sizeof(MultibootMmapEntry) - sizeof(entry->size)) {
            break;
        }
        if (entry->type == MULTIBOOT_MEMORY_AVAILABLE && entry->addr < FOUR_GIGABYTES) {
            uint64_t start64 = entry->addr;
            uint64_t end64 = entry->addr + entry->len;
            if (end64 > memory_limit) {
                end64 = memory_limit;
            }
            uint32_t start = (uint32_t)start64;
            uint32_t end = (uint32_t)end64;
            /* 内核映像、位图、低端 1MB、multiboot 结构保持占用 */
            if (start < kernel_reserved_end) {
                start = kernel_reserved_end;
            }
            if (end > start) {
                free_range(start, end);
            }
        }
        cursor += entry->size + 4;
    }

    /* 5. 显式保留关键区域（低端 1MB 已天然占用，这里再兜底一次） */
    reserve_range(0, KERNEL_BASE);
    reserve_range(KERNEL_BASE, kernel_reserved_end);

    /* multiboot 信息结构、内存映射表与命令行本身可能落在可用区间里 */
    reserve_range(mb_info_addr, mb_info_addr + sizeof(MultibootInfo));
    if (info->flags & MULTIBOOT_INFO_MEMORY_MAP) {
        reserve_range(info->mmap_addr, info->mmap_addr + info->mmap_length);
    }
    if (info->flags & (1u << 2)) {
        reserve_range(info->cmdline, info->cmdline + 1);
    }
}

void* pmm_alloc(void) {
    for (uint32_t page = 0; page < total_pages; page++) {
        if (!bitmap_test(page)) {
            bitmap_set(page);
            used_pages++;
            return (void*)(page * PAGE_SIZE);
        }
    }

    return nullptr;
}

void pmm_free(void* address) {
    uint32_t page = (uint32_t)address / PAGE_SIZE;
    bitmap_clear(page);
    used_pages--;
}

uint32_t pmm_total_pages(void) {
    return total_pages;
}

uint32_t pmm_used_pages(void) {
    return used_pages;
}

uint32_t pmm_free_pages(void) {
    return total_pages - used_pages;
}

uint32_t pmm_total_bytes(void) {
    return total_pages * PAGE_SIZE;
}
