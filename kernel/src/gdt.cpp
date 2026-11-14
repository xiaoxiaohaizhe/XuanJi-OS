#include "gdt.h"

#include "kernel.h"

static GDTEntry gdt[3];
static GDTPtr gdt_pointer;

static void gdt_set_entry(int index, uint32_t base, uint32_t limit,
                          uint8_t access, uint8_t granularity) {
    gdt[index].base_low = (uint16_t)(base & 0xFFFF);
    gdt[index].base_middle = (uint8_t)((base >> 16) & 0xFF);
    gdt[index].base_high = (uint8_t)((base >> 24) & 0xFF);
    gdt[index].limit_low = (uint16_t)(limit & 0xFFFF);
    gdt[index].granularity =
        (uint8_t)(((limit >> 16) & 0x0F) | (granularity & 0xF0));
    gdt[index].access = access;
}

void gdt_init(void) {
    gdt_pointer.limit = (uint16_t)(sizeof(gdt) - 1);
    gdt_pointer.base = (uint32_t)&gdt;

    /* 0x00：空描述符 */
    gdt_set_entry(0, 0, 0, 0, 0);
    /* 0x08：内核代码段，基址 0，4GB 上限，可读可执行 */
    gdt_set_entry(1, 0, 0xFFFFF, 0x9A, 0xCF);
    /* 0x10：内核数据段，基址 0，4GB 上限，可读可写 */
    gdt_set_entry(2, 0, 0xFFFFF, 0x92, 0xCF);
}

void gdt_load(void) {
    __asm__ volatile("lgdt %0" : : "m"(gdt_pointer));

    /* 重新加载数据段寄存器 */
    __asm__ volatile(
        "mov $0x10, %%ax\n"
        "mov %%ax, %%ds\n"
        "mov %%ax, %%es\n"
        "mov %%ax, %%fs\n"
        "mov %%ax, %%gs\n"
        "mov %%ax, %%ss\n"
        :
        :
        : "eax");

    /* 远跳转刷新 CS */
    __asm__ volatile(
        "ljmp $0x08, $1f\n"
        "1:\n");
}
