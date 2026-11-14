#ifndef XUANJI_CONSOLE_H
#define XUANJI_CONSOLE_H

#include <stdint.h>

#define VGA_WIDTH 80
#define VGA_HEIGHT 25

void console_init(void);
void console_clear(void);
void console_putc(char c);
void console_write(const char* str);
void console_write_n(const char* str, uint32_t count);

/* 支持 %d %i %u %x %X %p %s %c %%，以及 - / 0 / 宽度修饰 */
void printf(const char* format, ...) __attribute__((format(printf, 1, 2)));

/* 兼容旧 API 名字 */
static inline void print_char(char c) {
    console_putc(c);
}

static inline void print_string(const char* str) {
    console_write(str);
}

#endif /* XUANJI_CONSOLE_H */
