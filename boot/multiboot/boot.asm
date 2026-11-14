; XuanJi-OS Multiboot 引导入口
; 由 GRUB 以 32 位保护模式加载，入口状态：EAX = 0x2BADB002，EBX = multiboot info

BITS 32

MULTIBOOT_HEADER_MAGIC equ 0x1BADB002
MULTIBOOT_HEADER_FLAGS equ 0x00000003   ; bit0 页对齐模块, bit1 提供内存信息
STACK_SIZE             equ 16384        ; 16 KB 内核栈
STACK_GUARD_VALUE      equ 0xA5A5A5A5

section .multiboot
align 4
    dd MULTIBOOT_HEADER_MAGIC
    dd MULTIBOOT_HEADER_FLAGS
    dd -(MULTIBOOT_HEADER_MAGIC + MULTIBOOT_HEADER_FLAGS)

section .text
global start
extern kmain

global grub_magic
global grub_info
global stack_guard

start:
    cli                     ; 中断由内核自己打开
    cld                     ; 字符串指令方向：递增

    ; 保存 GRUB 传来的两个寄存器（kmain 会校验 magic）
    mov [grub_magic], eax
    mov [grub_info], ebx

    ; 栈哨兵：溢出时会被踩坏，主循环里检测
    mov dword [stack_guard + 0],  STACK_GUARD_VALUE
    mov dword [stack_guard + 4],  STACK_GUARD_VALUE
    mov dword [stack_guard + 8],  STACK_GUARD_VALUE
    mov dword [stack_guard + 12], STACK_GUARD_VALUE

    mov esp, stack_top
    xor ebp, ebp            ; 终止栈回溯链

    call kmain

.hang:
    cli
    hlt
    jmp .hang

section .data
align 4
grub_magic:
    dd 0
grub_info:
    dd 0

section .bss
align 16
stack_guard:
    resd 4                  ; 紧贴栈底，栈向下增长时先踩到这里
stack_bottom:
    resb STACK_SIZE
stack_top:
