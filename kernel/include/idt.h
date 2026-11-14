#ifndef IDT_H
#define IDT_H

#include <stdint.h>

struct IDTEntry {
    uint16_t base_low;
    uint16_t selector;
    uint8_t zero;
    uint8_t flags;
    uint16_t base_high;
} __attribute__((packed));

struct IDTPtr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

/* 中断门属性：0x8E = 存在 | DPL0 | 32 位中断门 */
#define IDT_FLAG_PRESENT 0x80
#define IDT_FLAG_INT32 0x0E
#define IDT_FLAG_TRAP32 0x0F
#define IDT_DEFAULT_FLAGS (IDT_FLAG_PRESENT | IDT_FLAG_INT32)

void idt_init(void);
void idt_load(void);
void idt_set_gate(uint8_t num, uint32_t base, uint16_t selector, uint8_t flags);

/* 8259A 重映射：IRQ0-7 -> 0x20-0x27，IRQ8-15 -> 0x28-0x2F */
void pic_remap(void);
void pic_set_mask(uint16_t mask);
void pic_send_eoi(uint8_t irq);

/* PIT 初始化，hz 为期望频率 */
void pit_init(uint32_t hz);
extern uint32_t timer_frequency;

#endif /* IDT_H */
