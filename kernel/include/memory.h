#ifndef MEMORY_H
#define MEMORY_H

#include <stdint.h>
#include "kernel.h"

/* 物理内存管理：以 4KB 页为单位的位图分配器。
 *
 * 位图放在内核映像之后（__kernel_end 对齐到页），因此内核与位图本身
 * 天然落在"已占用"区间里，不会被分配出去 —— 这是旧版链表分配器把
 * 链表指针写进内核映像、导致 uptime 崩溃的根因修复点。 */

void pmm_init(uint32_t mb_info_addr);

void* pmm_alloc(void);
void pmm_free(void* address);

uint32_t pmm_total_pages(void);
uint32_t pmm_used_pages(void);
uint32_t pmm_free_pages(void);
uint32_t pmm_total_bytes(void);

/* 内核映像结束地址（linker.ld 提供） */
extern "C" uint32_t __kernel_end;
extern "C" uint32_t __kernel_start;

#endif /* MEMORY_H */
