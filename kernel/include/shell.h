#ifndef SHELL_H
#define SHELL_H

#include <stdint.h>

void shell_init(void);

/* 主循环每取到一个字符就交给它（回显、编辑、执行都在这里完成） */
void shell_input(char c);

void shell_clear(void);

#endif /* SHELL_H */
