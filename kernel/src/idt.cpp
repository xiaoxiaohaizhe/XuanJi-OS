#include "idt.h"

#include "gdt.h"

#include "io.h"
#include "kernel.h"

#define PIC1_COMMAND 0x20
#define PIC1_DATA 0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA 0xA1

#define PIC_ICW1_INIT 0x10
#define PIC_ICW1_ICW4 0x01
#define PIC_ICW4_8086 0x01

#define PIT_BASE_FREQUENCY 1193182u

static IDTEntry idt[256];
static IDTPtr idt_pointer;

uint32_t timer_frequency = 0;

extern "C" uint32_t isr_stub_table[48];

void idt_set_gate(uint8_t num, uint32_t base, uint16_t selector,
                  uint8_t flags) {
    idt[num].base_low = (uint16_t)(base & 0xFFFF);
    idt[num].base_high = (uint16_t)((base >> 16) & 0xFFFF);
    idt[num].selector = selector;
    idt[num].zero = 0;
    idt[num].flags = flags;
}

void pic_remap(void) {
    outb(PIC1_COMMAND, PIC_ICW1_INIT | PIC_ICW1_ICW4);
    io_wait();
    outb(PIC2_COMMAND, PIC_ICW1_INIT | PIC_ICW1_ICW4);
    io_wait();

    outb(PIC1_DATA, 0x20); /* 主片向量基址 0x20 */
    io_wait();
    outb(PIC2_DATA, 0x28); /* 从片向量基址 0x28 */
    io_wait();

    outb(PIC1_DATA, 0x04); /* 从片挂在 IRQ2 */
    io_wait();
    outb(PIC2_DATA, 0x02);
    io_wait();

    outb(PIC1_DATA, PIC_ICW4_8086);
    io_wait();
    outb(PIC2_DATA, PIC_ICW4_8086);
    io_wait();

    /* 只放行 IRQ0（定时器）和 IRQ1（键盘） */
    outb(PIC1_DATA, 0xFC);
    outb(PIC2_DATA, 0xFF);
}

void pic_set_mask(uint16_t mask) {
    outb(PIC1_DATA, (uint8_t)(mask & 0xFF));
    outb(PIC2_DATA, (uint8_t)((mask >> 8) & 0xFF));
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        outb(PIC2_COMMAND, 0x20);
    }
    outb(PIC1_COMMAND, 0x20);
}

void pit_init(uint32_t hz) {
    if (hz == 0) {
        hz = 1;
    }
    uint32_t divisor = PIT_BASE_FREQUENCY / hz;
    if (divisor == 0) {
        divisor = 1;
    }
    if (divisor > 65535) {
        divisor = 65535;
    }

    outb(0x43, 0x36); /* 通道 0，先低后高，模式 3（方波） */
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));

    timer_frequency = PIT_BASE_FREQUENCY / divisor;
}

void idt_init(void) {
    for (uint32_t i = 0; i < 256; i++) {
        idt_set_gate((uint8_t)i, 0, 0, 0);
    }

    /* 异常 0-31 + IRQ 0-15 全部安装，任何异常都有处理入口，
     * 不会再因为缺门而升级成三重故障。 */
    for (uint32_t vector = 0; vector < 48; vector++) {
        idt_set_gate((uint8_t)vector, isr_stub_table[vector], GDT_KERNEL_CODE,
                     IDT_DEFAULT_FLAGS);
    }

    idt_pointer.limit = (uint16_t)(sizeof(idt) - 1);
    idt_pointer.base = (uint32_t)&idt;

    pic_remap();
    pit_init(1000); /* 1ms 一个 tick */
}

void idt_load(void) {
    __asm__ volatile("lidt %0" : : "m"(idt_pointer) : "memory");
}
