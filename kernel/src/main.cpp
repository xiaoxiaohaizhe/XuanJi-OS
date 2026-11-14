#include "console.h"
#include "disk.h"
#include "fat12.h"
#include "gdt.h"
#include "idt.h"
#include "io.h"
#include "isr.h"
#include "kernel.h"
#include "keyboard.h"
#include "memory.h"
#include "paging.h"
#include "shell.h"

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u
#define STACK_GUARD_VALUE 0xA5A5A5A5u

extern "C" uint32_t grub_magic;
extern "C" uint32_t grub_info;
extern "C" uint32_t stack_guard[4];

/* 由 linker.ld 提供 */
extern "C" uint32_t __kernel_start;
extern "C" uint32_t __kernel_end;

static void check_stack_guard(void) {
    for (uint32_t i = 0; i < 4; i++) {
        if (stack_guard[i] != STACK_GUARD_VALUE) {
            panic("stack overflow: guard word %u is 0x%x", i, stack_guard[i]);
        }
    }
}

extern "C" void kmain(void) {
    console_init();
    console_clear();
    printf("XuanJi-OS " VERSION "\n");
    printf("=======================\n");

    if (grub_magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        /* 这里不能依赖任何 Bootloader 提供的信息 */
        panic("invalid multiboot magic 0x%x (booted by a non-multiboot loader?)",
              grub_magic);
    }

    gdt_init();
    gdt_load();

    pmm_init(grub_info);

    paging_init(pmm_total_bytes());

    idt_init();
    idt_load();

    keyboard_init();

    ata_init();

    int fs_result = fat12_init();
    if (fs_result != FAT12_OK) {
        printf("FAT12: %s\n", fat12_strerror(fs_result));
    }

    interrupts_enable();

    shell_init();

    /* 主循环：中断只负责把字符塞进环形缓冲，其余工作都在这里做 */
    for (;;) {
        check_stack_guard();
        if (keyboard_has_data()) {
            shell_input(keyboard_getchar());
        } else {
            cpu_halt();
        }
    }
}
