#include "paging.h"

#include "console.h"
#include "kernel.h"
#include "memory.h"
#include "string.h"

#define PAGE_DIRECTORY_ENTRIES 1024
#define PAGE_TABLE_ENTRIES 1024

static uint32_t* page_directory = nullptr;
static uint32_t* page_tables[PAGE_DIRECTORY_ENTRIES];
static uint32_t mapped_limit = 0;
static uint32_t mapped_pages = 0;

static inline void invlpg(uint32_t virt) {
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

static uint32_t* allocate_zeroed_page(void) {
    uint32_t* page = (uint32_t*)pmm_alloc();
    if (page == nullptr) {
        panic("paging: out of memory while building page tables");
    }
    memset(page, 0, PAGE_SIZE);
    return page;
}

void paging_init(uint32_t mem_limit) {
    mapped_limit = align_down(mem_limit, PAGE_SIZE);
    if (mapped_limit > 0xFFC00000u) {
        mapped_limit = 0xFFC00000u; /* 保留最后 4MB 给内核栈之外的高端地址 */
    }

    page_directory = allocate_zeroed_page();

    uint32_t tables = (mapped_limit + 0x400000 - 1) / 0x400000;
    for (uint32_t index = 0; index < tables; index++) {
        page_tables[index] = allocate_zeroed_page();
        page_directory[index] =
            ((uint32_t)page_tables[index]) | PAGE_PRESENT | PAGE_WRITE;
    }

    /* 恒等映射：虚拟地址 == 物理地址 */
    for (uint32_t index = 0; index < tables; index++) {
        for (uint32_t entry = 0; entry < PAGE_TABLE_ENTRIES; entry++) {
            uint32_t phys = (index * PAGE_TABLE_ENTRIES + entry) * PAGE_SIZE;
            if (phys >= mapped_limit) {
                break;
            }
            page_tables[index][entry] = phys | PAGE_PRESENT | PAGE_WRITE;
            mapped_pages++;
        }
    }

    __asm__ volatile("mov %0, %%cr3" : : "r"((uint32_t)page_directory) : "memory");

    uint32_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u; /* 开启分页 */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
}

void paging_map(uint32_t virt, uint32_t phys, uint32_t flags) {
    uint32_t dir_index = virt >> 22;
    uint32_t table_index = (virt >> 12) & 0x3FF;

    if (page_directory == nullptr) {
        return;
    }
    if ((page_directory[dir_index] & PAGE_PRESENT) == 0) {
        page_tables[dir_index] = allocate_zeroed_page();
        page_directory[dir_index] =
            ((uint32_t)page_tables[dir_index]) | PAGE_PRESENT | PAGE_WRITE;
    }

    uint32_t* table = (uint32_t*)(page_directory[dir_index] & 0xFFFFF000u);
    if ((table[table_index] & PAGE_PRESENT) == 0) {
        mapped_pages++;
    }
    table[table_index] = (phys & 0xFFFFF000u) | flags | PAGE_PRESENT;
    invlpg(virt & 0xFFFFF000u);
}

void paging_unmap(uint32_t virt) {
    uint32_t dir_index = virt >> 22;
    uint32_t table_index = (virt >> 12) & 0x3FF;

    if (page_directory == nullptr ||
        (page_directory[dir_index] & PAGE_PRESENT) == 0) {
        return;
    }
    uint32_t* table = (uint32_t*)(page_directory[dir_index] & 0xFFFFF000u);
    if (table[table_index] & PAGE_PRESENT) {
        table[table_index] = 0;
        mapped_pages--;
        invlpg(virt & 0xFFFFF000u);
    }
}

uint32_t paging_translate(uint32_t virt) {
    uint32_t dir_index = virt >> 22;
    uint32_t table_index = (virt >> 12) & 0x3FF;

    if (page_directory == nullptr ||
        (page_directory[dir_index] & PAGE_PRESENT) == 0) {
        return 0;
    }
    uint32_t* table = (uint32_t*)(page_directory[dir_index] & 0xFFFFF000u);
    if ((table[table_index] & PAGE_PRESENT) == 0) {
        return 0;
    }
    return (table[table_index] & 0xFFFFF000u) | (virt & 0xFFF);
}

int paging_is_mapped(uint32_t virt) {
    uint32_t dir_index = virt >> 22;
    if (page_directory == nullptr ||
        (page_directory[dir_index] & PAGE_PRESENT) == 0) {
        return 0;
    }
    uint32_t* table = (uint32_t*)(page_directory[dir_index] & 0xFFFFF000u);
    return (table[(virt >> 12) & 0x3FF] & PAGE_PRESENT) ? 1 : 0;
}

uint32_t paging_mapped_bytes(void) {
    return mapped_pages * PAGE_SIZE;
}
