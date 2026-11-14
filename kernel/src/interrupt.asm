; 中断入口与通用中断处理框架。
;
; 栈帧布局（低地址 -> 高地址），必须与 kernel/include/isr.h 中的 Registers 一致：
;   gs, fs, es, ds, edi, esi, ebp, esp, ebx, edx, ecx, eax,
;   int_no, err_code, eip, cs, eflags[, user_esp, user_ss]
section .text

extern isr_handler

; 无错误码的异常/中断
%macro ISR_NOERR 1
global isr%1
isr%1:
    cli
    push dword 0          ; 占位错误码，保证栈帧统一
    push dword %1
    jmp isr_common
%endmacro

; CPU 已压入错误码的异常
%macro ISR_ERR 1
global isr%1
isr%1:
    cli
    push dword %1
    jmp isr_common
%endmacro

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

; IRQ0-15 重映射到 32-47
%assign irq 32
%rep 16
    ISR_NOERR irq
%assign irq irq + 1
%endrep

isr_common:
    pusha

    ; 段寄存器以 32 位形式压栈，方便 C 结构体按 uint32_t 读取
    xor eax, eax
    mov ax, ds
    push eax
    mov ax, es
    push eax
    mov ax, fs
    push eax
    mov ax, gs
    push eax

    ; 内核数据段
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    push esp              ; 传 Registers*
    call isr_handler
    add esp, 4

    ; 恢复段寄存器
    pop eax
    mov gs, ax
    pop eax
    mov fs, ax
    pop eax
    mov es, ax
    pop eax
    mov ds, ax

    popa
    add esp, 8            ; 丢弃 int_no 与 err_code
    iret                  ; 由 iret 恢复 EFLAGS（含 IF）

section .rodata
global isr_stub_table
isr_stub_table:
%assign i 0
%rep 48
    dd isr %+ i
%assign i i + 1
%endrep
