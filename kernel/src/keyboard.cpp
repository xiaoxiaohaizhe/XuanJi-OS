#include "keyboard.h"

#include "io.h"
#include "string.h"

/* PS/2 Set 1 扫描码到 ASCII 的映射表。
 * 0x00-0x3F 有实际字符，0x40 之后（功能键、小键盘、方向键）
 * 除 0x39 空格与 0x1C 回车外一律忽略。 */

static const char scancode_lower[128] = {
    0,    0,    '1',  '2',  '3',  '4',  '5',  '6',  /* 00-07 */
    '7',  '8',  '9',  '0',  '-',  '=',  '\b', '\t', /* 08-0F */
    'q',  'w',  'e',  'r',  't',  'y',  'u',  'i',  /* 10-17 */
    'o',  'p',  '[',  ']',  '\n', 0,    'a',  's',  /* 18-1F */
    'd',  'f',  'g',  'h',  'j',  'k',  'l',  ';',  /* 20-27 */
    '\'', '`',  0,    '\\', 'z',  'x',  'c',  'v',  /* 28-2F */
    'b',  'n',  'm',  ',',  '.',  '/',  0,    '*',  /* 30-37 */
    0,    ' ',  0,    0,    0,    0,    0,    0,    /* 38-3F */
    0,    0,    0,    0,    0,    0,    0,    '7',  /* 40-47 */
    '8',  '9',  '-',  '4',  '5',  '6',  '+',  '1',  /* 48-4F */
    '2',  '3',  '0',  '.',  0,    0,    0,    0,    /* 50-57 */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 58-5F */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 60-67 */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 68-6F */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 70-77 */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 78-7F */
};

static const char scancode_upper[128] = {
    0,    0,    '!',  '@',  '#',  '$',  '%',  '^',  /* 00-07 */
    '&',  '*',  '(',  ')',  '_',  '+',  '\b', '\t', /* 08-0F */
    'Q',  'W',  'E',  'R',  'T',  'Y',  'U',  'I',  /* 10-17 */
    'O',  'P',  '{',  '}',  '\n', 0,    'A',  'S',  /* 18-1F */
    'D',  'F',  'G',  'H',  'J',  'K',  'L',  ':',  /* 20-27 */
    '"',  '~',  0,    '|',  'Z',  'X',  'C',  'V',  /* 28-2F */
    'B',  'N',  'M',  '<',  '>',  '?',  0,    '*',  /* 30-37 */
    0,    ' ',  0,    0,    0,    0,    0,    0,    /* 38-3F */
    0,    0,    0,    0,    0,    0,    0,    '7',  /* 40-47 */
    '8',  '9',  '-',  '4',  '5',  '6',  '+',  '1',  /* 48-4F */
    '2',  '3',  '0',  '.',  0,    0,    0,    0,    /* 50-57 */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 58-5F */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 60-67 */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 68-6F */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 70-77 */
    0,    0,    0,    0,    0,    0,    0,    0,    /* 78-7F */
};

static uint8_t buffer[KEY_BUFFER_SIZE];
static volatile uint32_t buffer_head = 0; /* 写入位置（ISR） */
static volatile uint32_t buffer_tail = 0; /* 读取位置（主循环） */

static bool shift_pressed = false;
static bool ctrl_pressed = false;
static bool caps_lock = false;
static bool extended_prefix = false;

static bool is_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static void push_char(char c) {
    uint32_t next = (buffer_head + 1) % KEY_BUFFER_SIZE;
    if (next == buffer_tail) {
        return; /* 缓冲区满，丢弃最新字符 */
    }
    buffer[buffer_head] = (uint8_t)c;
    buffer_head = next;
}

void keyboard_init(void) {
    buffer_head = 0;
    buffer_tail = 0;
    shift_pressed = false;
    ctrl_pressed = false;
    caps_lock = false;
    extended_prefix = false;

    /* 清空控制器输出缓冲，避免残留字节在开中断后误触发 */
    while ((inb(0x64) & 0x01) != 0) {
        (void)inb(0x60);
    }
}

void keyboard_handle_scancode(uint8_t scancode) {
    if (scancode == 0xE0) {
        extended_prefix = true;
        return;
    }

    if (extended_prefix) {
        extended_prefix = false;
        switch (scancode) {
            case 0x48:
                push_char(KEY_UP);
                return;
            case 0x50:
                push_char(KEY_DOWN);
                return;
            case 0x4B:
                push_char(KEY_LEFT);
                return;
            case 0x4D:
                push_char(KEY_RIGHT);
                return;
            default:
                return; /* 其余扩展键忽略 */
        }
    }

    /* 松开（break code） */
    if (scancode & 0x80) {
        switch (scancode) {
            case 0xAA:
            case 0xB6:
                shift_pressed = false;
                break;
            case 0x9D:
                ctrl_pressed = false;
                break;
            default:
                break;
        }
        return;
    }

    switch (scancode) {
        case 0x2A:
        case 0x36:
            shift_pressed = true;
            return;
        case 0x1D:
            ctrl_pressed = true;
            return;
        case 0x3A:
            caps_lock = !caps_lock;
            return;
        default:
            break;
    }

    char c = shift_pressed ? scancode_upper[scancode] : scancode_lower[scancode];
    if (c == 0) {
        return;
    }

    /* CapsLock 只影响字母；与 Shift 同时按下时相互抵消 */
    if (is_letter(c)) {
        bool upper = caps_lock != shift_pressed;
        if (upper && c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        } else if (!upper && c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
    }

    if (ctrl_pressed && is_letter(c)) {
        char lower = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        c = (char)(lower - 'a' + 1);
    }

    push_char(c);
}

int keyboard_has_data(void) {
    return buffer_head != buffer_tail;
}

int keyboard_getchar(void) {
    if (buffer_head == buffer_tail) {
        return -1;
    }
    int c = buffer[buffer_tail];
    buffer_tail = (buffer_tail + 1) % KEY_BUFFER_SIZE;
    return c;
}
