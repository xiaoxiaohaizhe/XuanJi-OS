#include "console.h"

#include <stdarg.h>

#include "io.h"
#include "kernel.h"
#include "string.h"

/* 文本模式显存：每个字符 2 字节（ASCII + 属性） */
static volatile uint16_t* const VGA_MEMORY = (volatile uint16_t*)0xB8000;

static uint32_t cursor_row = 0;
static uint32_t cursor_col = 0;
static const uint8_t text_attribute = 0x0F; /* 白底黑字（黑底亮白） */

void console_init(void) {
    console_clear();
}

void console_clear(void) {
    for (uint32_t i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++) {
        VGA_MEMORY[i] = ((uint16_t)text_attribute << 8) | ' ';
    }
    cursor_row = 0;
    cursor_col = 0;
}

/* 整屏上滚一行 */
static void console_scroll(void) {
    for (uint32_t row = 1; row < VGA_HEIGHT; row++) {
        for (uint32_t col = 0; col < VGA_WIDTH; col++) {
            VGA_MEMORY[(row - 1) * VGA_WIDTH + col] =
                VGA_MEMORY[row * VGA_WIDTH + col];
        }
    }
    for (uint32_t col = 0; col < VGA_WIDTH; col++) {
        VGA_MEMORY[(VGA_HEIGHT - 1) * VGA_WIDTH + col] =
            ((uint16_t)text_attribute << 8) | ' ';
    }
    cursor_row = VGA_HEIGHT - 1;
}

static void console_newline(void) {
    cursor_col = 0;
    cursor_row++;
    if (cursor_row >= VGA_HEIGHT) {
        console_scroll();
    }
}

void console_putc(char c) {
    if (c == '\n') {
        console_newline();
        return;
    }
    if (c == '\r') {
        cursor_col = 0;
        return;
    }
    if (c == '\b') {
        if (cursor_col > 0) {
            cursor_col--;
        } else if (cursor_row > 0) {
            cursor_row--;
            cursor_col = VGA_WIDTH - 1;
        }
        VGA_MEMORY[cursor_row * VGA_WIDTH + cursor_col] =
            ((uint16_t)text_attribute << 8) | ' ';
        return;
    }
    if (c == '\t') {
        uint32_t next = (cursor_col + 4) & ~3u;
        while (cursor_col < next && cursor_col < VGA_WIDTH) {
            console_putc(' ');
        }
        return;
    }

    VGA_MEMORY[cursor_row * VGA_WIDTH + cursor_col] =
        ((uint16_t)text_attribute << 8) | (uint8_t)c;
    cursor_col++;
    if (cursor_col >= VGA_WIDTH) {
        console_newline();
    }
}

void console_write_n(const char* str, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        console_putc(str[i]);
    }
}

void console_write(const char* str) {
    if (str == nullptr) {
        console_write("(null)");
        return;
    }
    while (*str != '\0') {
        console_putc(*str++);
    }
}

/* ---------------- printf ---------------- */

struct OutputBuffer {
    uint32_t length;
    uint32_t padding;
    char pad_char;
    bool left_aligned;
};

static void emit_padded(const char* text, uint32_t length,
                        struct OutputBuffer* out) {
    if (!out->left_aligned && out->padding > length) {
        for (uint32_t i = 0; i < out->padding - length; i++) {
            console_putc(out->pad_char);
        }
    }
    console_write_n(text, length);
    if (out->left_aligned && out->padding > length) {
        for (uint32_t i = 0; i < out->padding - length; i++) {
            console_putc(' ');
        }
    }
}

static void emit_unsigned(uint32_t value, uint32_t base, bool uppercase,
                          struct OutputBuffer* out) {
    const char* digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
    char buffer[32];
    uint32_t length = 0;
    do {
        buffer[length++] = digits[value % base];
        value /= base;
    } while (value != 0);
    for (uint32_t i = 0; i < length / 2; i++) {
        char tmp = buffer[i];
        buffer[i] = buffer[length - 1 - i];
        buffer[length - 1 - i] = tmp;
    }
    emit_padded(buffer, length, out);
}

static void emit_signed(int64_t value, struct OutputBuffer* out) {
    char buffer[32];
    uint32_t length = 0;
    uint64_t magnitude;
    bool negative = value < 0;
    magnitude = negative ? (uint64_t)(-(value + 1)) + 1 : (uint64_t)value;

    do {
        buffer[length++] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude != 0);
    if (negative) {
        buffer[length++] = '-';
    }
    for (uint32_t i = 0; i < length / 2; i++) {
        char tmp = buffer[i];
        buffer[i] = buffer[length - 1 - i];
        buffer[length - 1 - i] = tmp;
    }
    emit_padded(buffer, length, out);
}

static void vprintf_impl(const char* format, va_list args) {
    for (const char* p = format; *p != '\0'; p++) {
        if (*p != '%') {
            console_putc(*p);
            continue;
        }
        p++;
        if (*p == '\0') {
            break;
        }
        if (*p == '%') {
            console_putc('%');
            continue;
        }

        struct OutputBuffer out = {0, 0, ' ', false};

        if (*p == '-') {
            out.left_aligned = true;
            p++;
        }
        if (*p == '0') {
            out.pad_char = '0';
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            out.padding = out.padding * 10 + (uint32_t)(*p - '0');
            p++;
        }
        /* 长度修饰符 l/ll/z 一律按 32 位内核的 int 处理 */
        while (*p == 'l' || *p == 'z' || *p == 'h') {
            p++;
        }

        switch (*p) {
            case 'd':
            case 'i':
                emit_signed((int64_t)va_arg(args, int), &out);
                break;
            case 'u':
                emit_unsigned((uint32_t)va_arg(args, uint32_t), 10, false, &out);
                break;
            case 'x':
                emit_unsigned((uint32_t)va_arg(args, uint32_t), 16, false, &out);
                break;
            case 'X':
                emit_unsigned((uint32_t)va_arg(args, uint32_t), 16, true, &out);
                break;
            case 'p':
                console_write("0x");
                out.padding = 8;
                out.pad_char = '0';
                emit_unsigned((uint32_t)(uintptr_t)va_arg(args, void*), 16,
                              false, &out);
                break;
            case 'c':
                console_putc((char)va_arg(args, int));
                break;
            case 's': {
                const char* str = va_arg(args, const char*);
                if (str == nullptr) {
                    str = "(null)";
                }
                emit_padded(str, (uint32_t)strlen(str), &out);
                break;
            }
            default:
                console_putc('%');
                console_putc(*p);
                break;
        }
    }
}

void printf(const char* format, ...) {
    if (format == nullptr) {
        return;
    }
    va_list args;
    va_start(args, format);
    vprintf_impl(format, args);
    va_end(args);
}

void panic(const char* format, ...) {
    interrupts_disable();
    console_write("\n*** KERNEL PANIC ***\n");
    if (format != nullptr) {
        va_list args;
        va_start(args, format);
        vprintf_impl(format, args);
        va_end(args);
        console_write("\n");
    }
    console_write("System halted.\n");
    for (;;) {
        cpu_halt();
    }
}
