#ifndef XUANJI_STRING_H
#define XUANJI_STRING_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void* memcpy(void* dest, const void* src, size_t count);
void* memmove(void* dest, const void* src, size_t count);
void* memset(void* dest, int value, size_t count);
int memcmp(const void* lhs, const void* rhs, size_t count);

size_t strlen(const char* str);
int strcmp(const char* lhs, const char* rhs);
int strncmp(const char* lhs, const char* rhs, size_t count);
char* strcpy(char* dest, const char* src);
char* strncpy(char* dest, const char* src, size_t count);
char* strchr(const char* str, int ch);
int strcasecmp(const char* lhs, const char* rhs);

#ifdef __cplusplus
}
#endif

/* 64 位除法：固定 64 次循环，不依赖 libgcc 的 __udivdi3。
 * rem 可为 nullptr；divisor 为 0 时返回 0。 */
uint64_t udiv64(uint64_t dividend, uint64_t divisor, uint64_t* rem);

/* 无符号整数转字符串（2..16 进制），返回 buffer */
char* utoa(uint32_t value, char* buffer, uint32_t base);

#endif /* XUANJI_STRING_H */
