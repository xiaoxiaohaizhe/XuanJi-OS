# XuanJi-OS

一个从零手写的 32 位 x86 教学操作系统内核：Multiboot 引导、C++17 编写、
完全 freestanding（不链接任何标准库），约 130 KB 的 ELF 内核跑在 QEMU 里，
带一个能真正读写 FAT12 磁盘的 Shell。

```
XuanJi-OS v1.42.0
=======================

GDT: 3 entries loaded
Kernel: 0x100000 - 0x12xxxx (140 KB)
PMM: 255 MB total, 136 KB used, 254868 KB free
Paging: identity mapped 255 MB
IDT: 48 gates installed, timer at 1000 Hz
ATA: primary master, 131072 sectors (64 MB)
FAT12: ...
Interrupts: enabled

Type 'help' for a list of commands.
>
```

## 功能状态

| 模块 | 状态 | 说明 |
| --- | --- | --- |
| Multiboot / GRUB 引导 | ✅ | 校验 EAX 魔数，栈哨兵 |
| 屏幕与 `printf` | ✅ | 80×25 文本模式、滚屏、`%d %u %x %p %s %c`、宽度与补齐 |
| GDT | ✅ | 平坦模型：代码 0x08、数据 0x10 |
| IDT / 异常 | ✅ | 0–31 号异常全部门 + 32–47 号 IRQ，缺页/GP/双重故障都有现场打印 |
| PIC / PIT | ✅ | 重映射到 0x20/0x28，1000 Hz 时钟 |
| 物理内存管理 | ✅ | 位图 PMM，基于 GRUB mmap，保留内核映像与低位内存 |
| 分页 | ✅ | 4 KB 页恒等映射，带 `map/unmap/translate` |
| 键盘 | ✅ | 环形缓冲 + 扫描码表、Shift/CapsLock/Ctrl、方向键 |
| ATA PIO | ✅ | LBA28，带超时与 ERR/DF 检查 |
| FAT12 | ✅ | 簇分配、多簇读写、覆盖、删除回收、双 FAT 同步、BPB 校验 |
| Shell | ✅ | 分词、历史记录（上下键）、Ctrl-C/L/U、文件命令 |
| 进程与调度 | ⏳ | 尚未实现（下一步计划） |

## 快速开始

```bash
sudo apt install g++ nasm grub-pc-bin grub-common xorriso qemu-system-x86 dosfstools

make            # 编译内核 → build/kernel.bin
make iso        # 打包 ISO → build/xuanji.iso
make run        # 在 QEMU 里跑起来（自动准备 disk.img）
make test       # 无人值守冒烟测试（需要 python3 + qemu）
make debug      # -s -S 启动，等待 gdb 连接 1234 端口
```

`make run` 之后，可以用下面的 gdb 组合调试：

```bash
gdb build/kernel.bin -ex 'target remote :1234' \
    -ex 'break kmain' -ex 'continue'
```

## 目录结构

```
XuanJi-OS/
├── Makefile               # 构建/运行/测试入口
├── linker.ld              # 内核链接脚本（导出 __kernel_start/__kernel_end）
├── version.sh             # 由 git 提交数生成版本号
├── push                   # 提交并推送的辅助脚本
├── boot/
│   ├── grub/grub.cfg      # GRUB 菜单项
│   └── multiboot/boot.asm # Multiboot 头 + 32 位入口 + 内核栈
├── kernel/
│   ├── include/           # io/kernel/console/string/gdt/idt/isr/keyboard/
│   │                      # memory/paging/disk/fat12/shell
│   └── src/
│       ├── main.cpp       # 初始化顺序与主循环
│       ├── interrupt.asm  # 48 个中断入口桩 + 统一栈帧
│       ├── console.cpp    # VGA 文本输出、printf、panic
│       ├── memory.cpp     # 位图物理内存分配器
│       ├── paging.cpp     # 页目录/页表、恒等映射
│       ├── disk.cpp       # ATA PIO 驱动
│       ├── fat12.cpp      # FAT12 文件系统
│       ├── keyboard.cpp   # 扫描码 → 字符，环形缓冲
│       └── shell.cpp      # 命令行解析与命令实现
└── tests/run_tests.py     # QEMU 自动测试 + 独立的 FAT12 解析校验
```

## 设计要点

**中断分两层。** 中断处理里只做三件事：发 EOI、累加 tick、把扫描码转成字符塞进
环形缓冲；行编辑、命令解析、磁盘 I/O 全部回到 `kmain` 的主循环里做。
旧版本在中断里直接跑 Shell 命令（还带阻塞的 ATA 读写），中断期间 IF=0，
既会丢键也会丢时钟。

**物理内存从"不踩自己"开始。** `pmm_init` 先遍历 GRUB 的内存图，把可用区
标记为"未使用"，然后显式保留 `0 – 1 MB`（BIOS/VGA）、内核映像
`0x100000 – __kernel_end`、位图自身、以及 multiboot 的 info/mmap 结构，
最后才允许分配。位图放在内核映像之后，所以不需要另找地方。

**FAT12 是完整实现而不是玩具。** BPB 逐项校验（0x55AA、512 字节扇区、簇大小为
2 的幂、簇数 < 4085……），簇由 FAT 表项统一分配，写入时按需链接多个簇并在末尾
写 `0xFFF`，删除时回收整条簇链，两份 FAT 表同步更新，所有扇区写入后 `ata_flush`。
文件名按 8.3 规范化（大写、非法字符拒绝），同名写入是"覆盖"而不是追加目录项。

**没有 libc 也要有可用的输出。** `printf` 自己实现可变参数（`stdarg.h` 是编译器
提供的内建头，不需要 libc），64 位除法用固定 64 次循环的二进制长除法，
避免链接 `__udivdi3`。

## 内存布局

| 区间 | 用途 |
| --- | --- |
| `0x00000000 – 0x000FFFFF` | 实模式/BIOS/VGA，PMM 永久保留 |
| `0x00100000 – __kernel_end` | 内核映像（代码/只读数据/数据/BSS/栈），PMM 永久保留 |
| `__kernel_end – 位图结束` | 物理页位图 |
| 其余 | 由 PMM 管理的 4 KB 页 |

## Shell 命令

| 命令 | 说明 |
| --- | --- |
| `help` | 列出命令 |
| `clear` | 清屏（也可 `Ctrl+L`） |
| `echo <text>` | 输出文本；`echo "hi" > a.txt` 写入文件 |
| `ls` | 列出根目录 |
| `cat <file>` | 显示文件内容（上限 64 KB） |
| `touch <file>` | 创建空文件 |
| `write <file> <text>` | 创建/覆盖文件 |
| `rm <file>` | 删除文件并回收簇 |
| `mkfile <file> <n>` | 生成 n 字节的测试文件（用于验证多簇读写） |
| `df` | 文件系统簇使用情况 |
| `mem` | 物理内存与分页统计 |
| `uptime` | 开机时长 |
| `history` | 历史命令（上下键翻阅） |
| `version` / `reboot` / `poweroff` | 版本、重启、关机 |
| `hello` / `520` / `1314` | 彩蛋 |

行编辑支持退格、`Ctrl+C` 取消当前行、`Ctrl+U` 清空当前行、`Ctrl+L` 清屏、
上下键翻阅历史。

## 测试

`make test` 会：

1. 用 `mkfs.fat -F 12 -s 1` 造一张 1.44 MB 的测试盘（512 字节簇，方便覆盖多簇）；
2. 无窗口启动 QEMU，用 monitor 的 `sendkey` 敲命令，用 `pmemsave 0xb8000`
   抓 VGA 文本并断言输出；
3. 两轮启动验证持久化：写文件 → 重启 → 文件还在 → 删除 → 簇被回收；
4. 用**独立的 Python FAT12 解析器**逐字节核对文件内容、簇链长度与 EOC、
   两份 FAT 表一致性，并跑 `fsck.fat -n` 确认镜像没有结构错误。

当前 53 项检查全部通过（含异常路径与重启持久化）。加 `--keep` 可以保留截图与测试镜像。

## 常见问题

- **`reboot` 之后 QEMU 直接退出，像关机一样**：这是 QEMU 的 `-no-reboot` 参数造成的，
  它把 guest 的复位请求当成"退出"。`make run` 已经不带该参数；`make debug`
  特意保留，方便三重故障时立即退出、留下 `-d int` 日志。手动启动时去掉 `-no-reboot` 即可。
- **没有 `disk.img`**：`make run` 会自动用 `make disk` 生成一张 64 MB FAT12 盘。
- **`df` 显示 0 个簇已用但仍然写不进文件**：说明根目录项用完或磁盘满，
  `df` 会同时给出簇占用与剩余空间。

## 版本号

`version.sh` 由 git 提交数推导：主版本 `(提交数+1)/100+1`，次版本 `(提交数+1)%100`，
修订号固定为 7，可用 `PATCH` 环境变量覆盖。它只输出、不修改源码，Makefile 通过
`VERSION ?= $(shell ./version.sh)` 使用，也可以在命令行覆盖：
`make VERSION=v9.9.9`。

## 路线图

1. **进程与调度**：TSS、内核线程、轮转调度、`fork/exit/wait`。
2. **用户态**：特权级切换、系统调用门、每进程页表。
3. **文件系统**：子目录、长文件名（VFAT LFN）、VFS 抽象层。
4. **可观测性**：串口日志（COM1）、内核符号表与栈回溯。

## 许可证

GPLv3，见 [LICENSE](LICENSE)。
