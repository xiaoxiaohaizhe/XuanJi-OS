#ifndef ISR_H
#define ISR_H

#include <stdint.h>

/* 与 kernel/src/interrupt.asm 压栈顺序严格对应（低地址在前）：
 *   pusha 之后依次 push gs/fs/es/ds 的 32 位值，
 *   再是 CPU 压入的 eip/cs/eflags（同权限级时还有 esp/ss）。 */
struct Registers {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp;   /* pusha 压入的 esp 是 pusha 之前的值 */
    uint32_t ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags;
    uint32_t user_esp, user_ss;
};

#ifdef __cplusplus
extern "C" {
#endif

void isr_handler(Registers* regs);
const char* exception_name(uint32_t vector);

#ifdef __cplusplus
}
#endif

/* 定时器 tick 计数（1ms 一个 tick，见 pit_init(1000)） */
extern volatile uint64_t system_ticks;
uint64_t get_uptime_ms(void);

#endif /* ISR_H */
