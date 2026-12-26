#include "shell.h"

#include "console.h"
#include "fat12.h"
#include "io.h"
#include "isr.h"
#include "kernel.h"
#include "keyboard.h"
#include "memory.h"
#include "paging.h"
#include "string.h"

#define MAX_LINE 128
#define HISTORY_SIZE 32
#define CAT_BUFFER_SIZE 65536

static char line_buffer[MAX_LINE];
static uint32_t line_length = 0;

static char history[HISTORY_SIZE][MAX_LINE];
static uint32_t history_count = 0;
static int32_t history_cursor = -1; /* -1 表示正在编辑新行 */

static uint8_t cat_buffer[CAT_BUFFER_SIZE];

/* ---------------- 历史记录（环形） ---------------- */

static void history_add(const char* command) {
    if (command == nullptr || command[0] == '\0') {
        return;
    }
    uint32_t slot = history_count % HISTORY_SIZE;
    strncpy(history[slot], command, MAX_LINE - 1);
    history[slot][MAX_LINE - 1] = '\0';
    history_count++;
}

/* back = 0 取最新一条 */
static const char* history_get(uint32_t back) {
    if (history_count == 0 || back >= history_count || back >= HISTORY_SIZE) {
        return nullptr;
    }
    return history[(history_count - 1 - back) % HISTORY_SIZE];
}

/* ---------------- 行编辑 ---------------- */

static void prompt(void) {
    console_write("> ");
}

static void erase_current_line(void) {
    while (line_length > 0) {
        console_putc('\b');
        line_length--;
    }
}

static void set_line(const char* text) {
    erase_current_line();
    line_length = 0;
    if (text == nullptr) {
        return;
    }
    while (*text != '\0' && line_length < MAX_LINE - 1) {
        line_buffer[line_length++] = *text++;
        console_putc(line_buffer[line_length - 1]);
    }
    line_buffer[line_length] = '\0';
}

static void recall_history(int direction) {
    if (history_count == 0) {
        return;
    }
    if (direction < 0) { /* 上：更旧 */
        if (history_cursor + 1 < (int32_t)history_count &&
            history_cursor + 1 < HISTORY_SIZE) {
            history_cursor++;
        }
    } else { /* 下：更新 */
        if (history_cursor > 0) {
            history_cursor--;
        } else {
            history_cursor = -1;
            set_line("");
            return;
        }
    }
    const char* entry = history_get((uint32_t)history_cursor);
    set_line(entry);
}

/* ---------------- 命令分发 ---------------- */

static char* next_token(char** cursor) {
    char* p = *cursor;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p == '\0') {
        *cursor = p;
        return nullptr;
    }
    char* token = p;
    while (*p != '\0' && *p != ' ' && *p != '\t') {
        p++;
    }
    if (*p != '\0') {
        *p = '\0';
        p++;
    }
    *cursor = p;
    return token;
}

static char* rest_of_line(char** cursor) {
    char* p = *cursor;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    *cursor = p + strlen(p);
    return p;
}

static void print_uptime(void) {
    uint64_t milliseconds = get_uptime_ms();
    uint64_t total_seconds = udiv64(milliseconds, 1000, nullptr);
    uint64_t remainder = 0;
    uint64_t hours = udiv64(total_seconds, 3600, &remainder);
    uint64_t minutes = udiv64(remainder, 60, &remainder);
    printf("Uptime: %u:%02u:%02u\n", (uint32_t)hours, (uint32_t)minutes,
           (uint32_t)remainder);
}

static void print_history(void) {
    if (history_count == 0) {
        printf("(history is empty)\n");
        return;
    }
    uint32_t total = history_count < HISTORY_SIZE ? history_count : HISTORY_SIZE;
    uint32_t first = history_count - total;
    for (uint32_t i = 0; i < total; i++) {
        printf("%3u  %s\n", first + i + 1,
               history[(first + i) % HISTORY_SIZE]);
    }
}

static void reboot_now(void) {
    printf("Rebooting... (QEMU 若带 -no-reboot 会直接退出，那是参数行为)\n");

    for (uint32_t i = 0; i < 100000; i++) {
        if ((inb(0x64) & 0x02) == 0) {
            break;
        }
    }
    outb(0x64, 0xFE); /* 键盘控制器脉冲复位 */
    outb(0xCF9, 0x06); /* PCI 复位控制寄存器：部分芯片组/虚拟机 */

    /* 兜底：加载空 IDT 后触发异常，走三重故障复位 */
    struct {
        uint16_t limit;
        uint32_t base;
    } __attribute__((packed)) null_idt = {0, 0};
    __asm__ volatile("lidt %0" : : "m"(null_idt));
    __asm__ volatile("int $0x03");
    for (;;) {
        cpu_halt();
    }
}

static void poweroff_now(void) {
    printf("Powering off...\n");
    /* QEMU/bochs 的 ACPI 关机端口 */
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    for (;;) {
        cpu_halt();
    }
}

static void cmd_ls(void) {
    if (!fat12_info()) {
        printf("ls: file system not mounted\n");
        return;
    }
    fat12_list_root();
}

static void cmd_cat(char* cursor) {
    char* path = next_token(&cursor);
    if (path == nullptr) {
        printf("Usage: cat <file>\n");
        return;
    }
    if (next_token(&cursor) != nullptr) {
        printf("cat: only one file at a time\n");
        return;
    }

    uint32_t size = 0;
    uint8_t attributes = 0;
    int result = fat12_stat(path, &size, &attributes);
    if (result != FAT12_OK) {
        printf("cat: %s: %s\n", path, fat12_strerror(result));
        return;
    }
    if (attributes & 0x10) {
        printf("cat: %s: is a directory\n", path);
        return;
    }

    uint32_t limit = size < CAT_BUFFER_SIZE ? size : CAT_BUFFER_SIZE;
    uint32_t read_size = 0;
    result = fat12_read_file(path, cat_buffer, limit, &read_size);
    if (result != FAT12_OK) {
        printf("cat: %s: %s\n", path, fat12_strerror(result));
        return;
    }

    console_write_n((const char*)cat_buffer, read_size);
    if (read_size > 0 && cat_buffer[read_size - 1] != '\n') {
        console_putc('\n');
    }
    if (size > CAT_BUFFER_SIZE) {
        printf("(truncated: %u of %u bytes shown)\n", read_size, size);
    }
}

static void cmd_touch(char* cursor) {
    char* path = next_token(&cursor);
    if (path == nullptr) {
        printf("Usage: touch <file>\n");
        return;
    }
    int result = fat12_write_file(path, "", 0);
    if (result != FAT12_OK) {
        printf("touch: %s: %s\n", path, fat12_strerror(result));
        return;
    }
    printf("Created: %s\n", path);
}

static void cmd_write(char* cursor) {
    char* path = next_token(&cursor);
    if (path == nullptr) {
        printf("Usage: write <file> <content>\n");
        return;
    }
    char* content = rest_of_line(&cursor);
    uint32_t length = (uint32_t)strlen(content);

    int result = fat12_write_file(path, content, length);
    if (result != FAT12_OK) {
        printf("write: %s: %s\n", path, fat12_strerror(result));
        return;
    }
    printf("Wrote %u bytes to %s\n", length, path);
}

static void cmd_rm(char* cursor) {
    char* path = next_token(&cursor);
    if (path == nullptr) {
        printf("Usage: rm <file>\n");
        return;
    }
    int result = fat12_delete_file(path);
    if (result != FAT12_OK) {
        printf("rm: %s: %s\n", path, fat12_strerror(result));
        return;
    }
    printf("Deleted: %s\n", path);
}

static void cmd_echo(char* cursor) {
    char* text = rest_of_line(&cursor);
    if (text[0] == '\0') {
        console_putc('\n');
        return;
    }

    /* 支持 echo "text" > file */
    char* redirect = strchr(text, '>');
    if (redirect != nullptr) {
        *redirect = '\0';
        char* filename = redirect + 1;
        while (*filename == ' ' || *filename == '\t') {
            filename++;
        }
        uint32_t name_length = (uint32_t)strlen(filename);
        while (name_length > 0 &&
               (filename[name_length - 1] == ' ' ||
                filename[name_length - 1] == '\t')) {
            filename[--name_length] = '\0';
        }
        if (name_length == 0) {
            printf("echo: missing file name after '>'\n");
            return;
        }

        uint32_t text_length = (uint32_t)strlen(text);
        while (text_length > 0 && (text[text_length - 1] == ' ' ||
                                   text[text_length - 1] == '\t')) {
            text[--text_length] = '\0';
        }
        if (text[0] == '"' && text_length >= 2 && text[text_length - 1] == '"') {
            text++;
            text_length -= 2;
            text[text_length] = '\0';
        }

        int result = fat12_write_file(filename, text, text_length);
        if (result != FAT12_OK) {
            printf("echo: %s: %s\n", filename, fat12_strerror(result));
            return;
        }
        printf("Saved to %s\n", filename);
        return;
    }

    if (text[0] == '"') {
        char* end = text + 1;
        while (*end != '\0' && *end != '"') {
            end++;
        }
        if (*end == '"') {
            *end = '\0';
        }
        text++;
    }
    printf("%s\n", text);
}

/* 生成指定大小的文件，用于测试多簇分配与簇链（不依赖键盘输入长度） */
static void cmd_mkfile(char* cursor) {
    char* path = next_token(&cursor);
    char* size_text = next_token(&cursor);
    if (path == nullptr || size_text == nullptr) {
        printf("Usage: mkfile <file> <bytes> (max %u)\n", CAT_BUFFER_SIZE);
        return;
    }

    uint32_t size = 0;
    for (const char* p = size_text; *p != '\0'; p++) {
        if (*p < '0' || *p > '9') {
            printf("mkfile: bad size '%s'\n", size_text);
            return;
        }
        size = size * 10 + (uint32_t)(*p - '0');
        if (size > CAT_BUFFER_SIZE) {
            printf("mkfile: maximum is %u bytes\n", CAT_BUFFER_SIZE);
            return;
        }
    }

    /* 确定性内容：每行 48 字节，"ABCDE" + 重复字母，行尾换行 */
    for (uint32_t i = 0; i < size; i++) {
        uint32_t column = i % 48;
        if (column == 47) {
            cat_buffer[i] = '\n';
        } else if (column < 5) {
            cat_buffer[i] = (uint8_t)('A' + column);
        } else {
            cat_buffer[i] = (uint8_t)('a' + (i / 48) % 26);
        }
    }

    int result = fat12_write_file(path, cat_buffer, size);
    if (result != FAT12_OK) {
        printf("mkfile: %s: %s\n", path, fat12_strerror(result));
        return;
    }
    printf("Created %s (%u bytes)\n", path, size);
}

/* 故意触发缺页：验证 0-31 号异常门与现场打印是否生效（会停机） */
static void cmd_fault(void) {
    printf("Triggering a page fault at 0xFFF00000...\n");
    *(volatile uint32_t*)0xFFF00000u = 0xDEADBEEF;
}

static void cmd_df(void) {
    const struct Fat12Info* fs = fat12_info();
    if (fs == nullptr) {
        printf("df: file system not mounted\n");
        return;
    }
    int free_clusters = fat12_free_clusters();
    uint32_t used = fs->cluster_count - (uint32_t)free_clusters;
    printf("df: %u/%u clusters used, %u KB free of %u KB\n", used,
           fs->cluster_count, (uint32_t)free_clusters * fs->cluster_bytes / 1024,
           fs->cluster_count * fs->cluster_bytes / 1024);
}

static void cmd_mem(void) {
    printf("mem: %u KB total, %u KB used, %u KB free\n",
           pmm_total_bytes() / 1024, pmm_used_pages() * (PAGE_SIZE / 1024),
           pmm_free_pages() * (PAGE_SIZE / 1024));
    printf("paging: %u KB identity mapped\n", paging_mapped_bytes() / 1024);
}

static void cmd_help(void) {
    printf("Commands:\n");
    printf("  help              show this help\n");
    printf("  clear             clear the screen\n");
    printf("  echo <text>       print text, 'echo text > file' writes a file\n");
    printf("  ls                list files in the root directory\n");
    printf("  cat <file>        print file contents\n");
    printf("  touch <file>      create an empty file\n");
    printf("  write <file> <s>  create/overwrite a file with text\n");
    printf("  rm <file>         delete a file\n");
    printf("  mkfile <f> <n>    create a file of n bytes (test aid)\n");
    printf("  fault             trigger a page fault on purpose (halts)\n");
    printf("  df                show file system usage\n");
    printf("  mem               show physical memory usage\n");
    printf("  uptime            show time since boot\n");
    printf("  history           show command history (Up/Down to browse)\n");
    printf("  version           show kernel version\n");
    printf("  reboot            restart the machine\n");
    printf("  poweroff          power off (ACPI)\n");
    printf("  hello | 520 | 1314\n");
}

static void execute_line(char* text) {
    char* cursor = text;
    char* command = next_token(&cursor);
    if (command == nullptr) {
        return;
    }

    if (strcmp(command, "help") == 0) {
        cmd_help();
    } else if (strcmp(command, "clear") == 0) {
        shell_clear();
    } else if (strcmp(command, "echo") == 0) {
        cmd_echo(cursor);
    } else if (strcmp(command, "ls") == 0) {
        cmd_ls();
    } else if (strcmp(command, "cat") == 0) {
        cmd_cat(cursor);
    } else if (strcmp(command, "touch") == 0) {
        cmd_touch(cursor);
    } else if (strcmp(command, "write") == 0) {
        cmd_write(cursor);
    } else if (strcmp(command, "rm") == 0) {
        cmd_rm(cursor);
    } else if (strcmp(command, "fault") == 0) {
        cmd_fault();
    } else if (strcmp(command, "mkfile") == 0) {
        cmd_mkfile(cursor);
    } else if (strcmp(command, "df") == 0) {
        cmd_df();
    } else if (strcmp(command, "mem") == 0) {
        cmd_mem();
    } else if (strcmp(command, "uptime") == 0) {
        print_uptime();
    } else if (strcmp(command, "history") == 0) {
        print_history();
    } else if (strcmp(command, "version") == 0) {
        printf("XuanJi-OS " VERSION "\n");
    } else if (strcmp(command, "reboot") == 0) {
        reboot_now();
    } else if (strcmp(command, "poweroff") == 0) {
        poweroff_now();
    } else if (strcmp(command, "hello") == 0) {
        printf("hello can I help you?\n");
    } else if (strcmp(command, "520") == 0) {
        printf("I love you!\n");
    } else if (strcmp(command, "1314") == 0) {
        printf("I will love you forever!\n");
    } else {
        printf("Unknown command: %s (try 'help')\n", command);
    }
}

void shell_clear(void) {
    console_clear();
    printf("=== XuanJi-OS " VERSION " ===\n");
}

void shell_init(void) {
    /* 不清屏：保留启动日志，方便排查问题 */
    printf("Type 'help' for a list of commands.\n");
    prompt();
}

void shell_input(char c) {
    switch (c) {
        case '\n': {
            console_putc('\n');
            line_buffer[line_length] = '\0';
            if (line_length > 0) {
                history_add(line_buffer);
                char scratch[MAX_LINE];
                strcpy(scratch, line_buffer);
                execute_line(scratch);
            }
            line_length = 0;
            history_cursor = -1;
            prompt();
            return;
        }
        case '\b':
            if (line_length > 0) {
                line_length--;
                console_putc('\b');
            }
            return;
        case KEY_CTRL_C:
            console_write("^C\n");
            line_length = 0;
            history_cursor = -1;
            prompt();
            return;
        case KEY_CTRL_L:
            console_clear();
            printf("=== XuanJi-OS " VERSION " ===\n");
            console_write("> ");
            console_write_n(line_buffer, line_length);
            return;
        case KEY_CTRL_U:
            erase_current_line();
            line_buffer[0] = '\0';
            return;
        case KEY_UP:
            recall_history(-1);
            return;
        case KEY_DOWN:
            recall_history(1);
            return;
        default:
            break;
    }

    if (c >= 32 && c <= 126 && line_length < MAX_LINE - 1) {
        line_buffer[line_length++] = c;
        console_putc(c);
    }
}
