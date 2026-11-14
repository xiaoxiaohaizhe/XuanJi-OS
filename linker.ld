OUTPUT_FORMAT(elf32-i386)
OUTPUT_ARCH(i386)
ENTRY(start)

/*
 * 两个 PT_LOAD 段：代码段只读可执行，数据段可读写不可执行，
 * 这样就不会再出现 "LOAD segment with RWX permissions" 警告。
 */
PHDRS
{
    text PT_LOAD FLAGS(5); /* R-X */
    data PT_LOAD FLAGS(6); /* RW- */
}

SECTIONS
{
    . = 0x100000;

    __kernel_start = .;

    /* multiboot 头必须位于文件前 8 KB 内，且是第一个节 */
    .multiboot : {
        KEEP(*(.multiboot))
    } :text

    .text : ALIGN(16) {
        *(.text .text.*)
    } :text

    .rodata : ALIGN(16) {
        *(.rodata .rodata.*)
        /* isr_stub_table 等只读表 */
        *(.rodata1)
    } :text

    . = ALIGN(4096);
    __rodata_end = .;

    .data : ALIGN(16) {
        *(.data .data.*)
        /* C++ 全局构造函数 / 析构函数表（虽然当前不依赖，但不能丢） */
        *(.init_array .init_array.*)
        *(.fini_array .fini_array.*)
        *(.ctors .ctors.*)
        *(.dtors .dtors.*)
    } :data

    .bss : ALIGN(16) {
        *(COMMON)
        *(.bss .bss.*)
    } :data

    . = ALIGN(4096);
    __kernel_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.eh_frame)
        *(.eh_frame_hdr)
        *(.gcc_except_table*)
    }

    ASSERT(ADDR(.multiboot) < 0x100000 + 8192,
           "multiboot header must be in the first 8 KB of the image")
    ASSERT(__kernel_end <= 0x400000,
           "kernel image grew beyond 4 MB, update KERNEL_BASE assumptions")
}
