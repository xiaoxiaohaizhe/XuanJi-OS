#ifndef XUANJI_KERNEL_H
#define XUANJI_KERNEL_H

#include <stddef.h>
#include <stdint.h>

/* 由 Makefile 通过 -DVERSION="vX.Y.Z" 注入；单独编译时给个兜底值 */
#ifndef VERSION
#define VERSION "v0.0.0-dev"
#endif

#define PAGE_SIZE 4096u
#define KERNEL_BASE 0x100000u /* 内核加载地址，与 linker.ld 保持一致 */

#ifdef __cplusplus
extern "C" {
#endif

/* 打印信息后关中断停机，永不返回 */
void panic(const char* format, ...) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#define KASSERT(condition, ...)  \
    do {                         \
        if (!(condition)) {      \
            panic(__VA_ARGS__);  \
        }                        \
    } while (0)

static inline uint32_t align_up(uint32_t value, uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

static inline uint32_t align_down(uint32_t value, uint32_t alignment) {
    return value & ~(alignment - 1);
}

#endif /* XUANJI_KERNEL_H */
