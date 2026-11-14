#ifndef PAGING_H
#define PAGING_H

#include <stdint.h>

#define PAGE_PRESENT 0x001u
#define PAGE_WRITE 0x002u
#define PAGE_USER 0x004u
#define PAGE_ACCESSED 0x020u
#define PAGE_DIRTY 0x040u

/* 建立内核页目录：把 [0, mem_limit) 恒等映射（4KB 页，可写）。
 * 之后可用 paging_map/paging_unmap 增删映射。 */
void paging_init(uint32_t mem_limit);

void paging_map(uint32_t virt, uint32_t phys, uint32_t flags);
void paging_unmap(uint32_t virt);
uint32_t paging_translate(uint32_t virt);
int paging_is_mapped(uint32_t virt);
uint32_t paging_mapped_bytes(void);

#endif /* PAGING_H */
