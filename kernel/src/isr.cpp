#include "isr.h"

#include "console.h"
#include "idt.h"
#include "io.h"
#include "keyboard.h"
#include "kernel.h"

volatile uint64_t system_ticks = 0;

static const char* const exception_names[32] = {
    "Divide Error (#DE)",
    "Debug (#DB)",
    "Non-Maskable Interrupt",
    "Breakpoint (#BP)",
    "Overflow (#OF)",
    "Bound Range Exceeded (#BR)",
    "Invalid Opcode (#UD)",
    "Device Not Available (#NM)",
    "Double Fault (#DF)",
    "Coprocessor Segment Overrun",
    "Invalid TSS (#TS)",
    "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)",
    "General Protection Fault (#GP)",
    "Page Fault (#PF)",
    "Reserved (15)",
    "x87 Floating-Point (#MF)",
    "Alignment Check (#AC)",
    "Machine Check (#MC)",
    "SIMD Floating-Point (#XM)",
    "Virtualization (#VE)",
    "Control Protection (#CP)",
    "Reserved (22)",
    "Reserved (23)",
    "Reserved (24)",
    "Reserved (25)",
    "Reserved (26)",
    "Reserved (27)",
    "Hypervisor Injection (#HV)",
    "VMM Communication (#VC)",
    "Security Exception (#SX)",
    "Reserved (31)",
};

const char* exception_name(uint32_t vector) {
    if (vector < 32) {
        return exception_names[vector];
    }
    return "Unknown";
}

uint64_t get_uptime_ms(void) {
    return system_ticks;
}

static void dump_register_frame(Registers* regs) {
    printf("  eax=%08x ebx=%08x ecx=%08x edx=%08x\n", regs->eax, regs->ebx,
           regs->ecx, regs->edx);
    printf("  esi=%08x edi=%08x ebp=%08x esp=%08x\n", regs->esi, regs->edi,
           regs->ebp, regs->esp);
    printf("  eip=%08x cs=%04x eflags=%08x err=%08x\n", regs->eip,
           regs->cs & 0xFFFF, regs->eflags, regs->err_code);
}

static void handle_exception(Registers* regs) {
    uint32_t vector = regs->int_no;

    printf("\n*** CPU EXCEPTION %u: %s ***\n", vector,
           exception_name(vector));
    dump_register_frame(regs);

    if (vector == 14) {
        uint32_t cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        printf("  cr2=%08x (%s, %s, %s)\n", cr2,
               (regs->err_code & 0x1) ? "protection" : "not-present",
               (regs->err_code & 0x2) ? "write" : "read",
               (regs->err_code & 0x4) ? "user" : "kernel");
    }

    panic("unrecoverable exception %u (%s)", vector, exception_name(vector));
}

extern "C" void isr_handler(Registers* regs) {
    uint32_t vector = regs->int_no;

    if (vector < 32) {
        handle_exception(regs);
        return;
    }

    if (vector >= 32 && vector <= 47) {
        uint32_t irq = vector - 32;

        /* 伪中断：8259A 的 ISR 对应位未置位时不要发 EOI */
        if (irq == 7 || irq == 15) {
            outb(0x20, 0x0B); /* OCW3：读 ISR */
            uint8_t in_service = inb(0x20);
            if ((in_service & 0x80) == 0) {
                return;
            }
        }

        if (irq == 0) {
            system_ticks++;
        } else if (irq == 1) {
            uint8_t scancode = inb(0x60);
            keyboard_handle_scancode(scancode);
        }

        pic_send_eoi((uint8_t)irq);
        return;
    }

}
