#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdint.h>

/* 方向键等以控制字符形式交给 shell（0x11-0x14 不与普通输入冲突） */
#define KEY_UP 0x11
#define KEY_DOWN 0x12
#define KEY_LEFT 0x13
#define KEY_RIGHT 0x14

#define KEY_CTRL_C 0x03
#define KEY_CTRL_L 0x0C
#define KEY_CTRL_U 0x15

#define KEY_BUFFER_SIZE 64

void keyboard_init(void);

/* 由 IRQ1 调用：读取 0x60 端口后的扫描码 */
void keyboard_handle_scancode(uint8_t scancode);

/* 取一个字符；缓冲区为空返回 -1 */
int keyboard_getchar(void);
int keyboard_has_data(void);

#endif /* KEYBOARD_H */
