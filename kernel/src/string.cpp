#include "string.h"

/* 注意：这些函数用 extern "C" 提供，因为编译器会为结构体拷贝、
 * 大数组清零等生成对 memcpy/memset 的调用。 */

extern "C" void* memcpy(void* dest, const void* src, size_t count) {
    uint8_t* d = (uint8_t*)dest;
    const uint8_t* s = (const uint8_t*)src;
    for (size_t i = 0; i < count; i++) {
        d[i] = s[i];
    }
    return dest;
}

extern "C" void* memmove(void* dest, const void* src, size_t count) {
    uint8_t* d = (uint8_t*)dest;
    const uint8_t* s = (const uint8_t*)src;
    if (d == s || count == 0) {
        return dest;
    }
    if (d < s) {
        for (size_t i = 0; i < count; i++) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = count; i > 0; i--) {
            d[i - 1] = s[i - 1];
        }
    }
    return dest;
}

extern "C" void* memset(void* dest, int value, size_t count) {
    uint8_t* d = (uint8_t*)dest;
    for (size_t i = 0; i < count; i++) {
        d[i] = (uint8_t)value;
    }
    return dest;
}

extern "C" int memcmp(const void* lhs, const void* rhs, size_t count) {
    const uint8_t* a = (const uint8_t*)lhs;
    const uint8_t* b = (const uint8_t*)rhs;
    for (size_t i = 0; i < count; i++) {
        if (a[i] != b[i]) {
            return (int)a[i] - (int)b[i];
        }
    }
    return 0;
}

extern "C" size_t strlen(const char* str) {
    size_t length = 0;
    while (str[length] != '\0') {
        length++;
    }
    return length;
}

extern "C" int strcmp(const char* lhs, const char* rhs) {
    while (*lhs != '\0' && *lhs == *rhs) {
        lhs++;
        rhs++;
    }
    return (int)(uint8_t)*lhs - (int)(uint8_t)*rhs;
}

extern "C" int strncmp(const char* lhs, const char* rhs, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (lhs[i] != rhs[i]) {
            return (int)(uint8_t)lhs[i] - (int)(uint8_t)rhs[i];
        }
        if (lhs[i] == '\0') {
            return 0;
        }
    }
    return 0;
}

extern "C" char* strcpy(char* dest, const char* src) {
    char* result = dest;
    while ((*dest++ = *src++) != '\0') {
    }
    return result;
}

extern "C" char* strncpy(char* dest, const char* src, size_t count) {
    size_t i = 0;
    for (; i < count && src[i] != '\0'; i++) {
        dest[i] = src[i];
    }
    for (; i < count; i++) {
        dest[i] = '\0';
    }
    return dest;
}

extern "C" char* strchr(const char* str, int ch) {
    for (;; str++) {
        if (*str == (char)ch) {
            return (char*)str;
        }
        if (*str == '\0') {
            return nullptr;
        }
    }
}

extern "C" int strcasecmp(const char* lhs, const char* rhs) {
    while (*lhs != '\0' && *rhs != '\0') {
        int a = *lhs;
        int b = *rhs;
        if (a >= 'a' && a <= 'z') a -= 'a' - 'A';
        if (b >= 'a' && b <= 'z') b -= 'a' - 'A';
        if (a != b) {
            return a - b;
        }
        lhs++;
        rhs++;
    }
    return (int)(uint8_t)*lhs - (int)(uint8_t)*rhs;
}

/* 二进制长除法：64 位 / 64 位，不依赖 libgcc 的 __udivdi3。
 * 固定 64 次循环，与商的大小无关（旧实现是减法循环，1 小时 uptime
 * 就要 3.6e6 次比较）。 */
uint64_t udiv64(uint64_t dividend, uint64_t divisor, uint64_t* rem) {
    if (divisor == 0) {
        if (rem != nullptr) {
            *rem = 0;
        }
        return 0;
    }
    uint64_t quotient = 0;
    uint64_t remainder = 0;
    for (int bit = 63; bit >= 0; bit--) {
        remainder = (remainder << 1) | ((dividend >> bit) & 1u);
        if (remainder >= divisor) {
            remainder -= divisor;
            quotient |= (uint64_t)1 << bit;
        }
    }
    if (rem != nullptr) {
        *rem = remainder;
    }
    return quotient;
}

char* utoa(uint32_t value, char* buffer, uint32_t base) {
    char digits[32];
    uint32_t length = 0;
    if (base < 2 || base > 16) {
        buffer[0] = '\0';
        return buffer;
    }
    do {
        uint32_t digit = value % base;
        digits[length++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
        value /= base;
    } while (value != 0);
    for (uint32_t i = 0; i < length; i++) {
        buffer[i] = digits[length - 1 - i];
    }
    buffer[length] = '\0';
    return buffer;
}
