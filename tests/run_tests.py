#!/usr/bin/env python3
"""XuanJi-OS 冒烟测试。

做法：启动 QEMU（无窗口，monitor 走 stdio），用 `sendkey` 模拟键盘输入，
在检查点用 `pmemsave 0xb8000` 抓 VGA 文本，解码成 80x25 的字符串后断言输出；
结束后用独立的 Python FAT12 解析器 + fsck.fat 校验磁盘镜像。

用法:
    python3 tests/run_tests.py            # 完整测试
    python3 tests/run_tests.py --keep     # 保留截图与镜像，便于人工排查
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(REPO, "build", "xuanji.iso")
WORK = os.path.join(REPO, "build", "test")
DISK = os.path.join(WORK, "disk.img")
VGA_ADDR = 0xB8000
VGA_SIZE = 80 * 25 * 2
BOOT_TIMEOUT = 90

# sendkey 键名映射（未列出的可打印 ASCII 直接用字符本身）
KEYMAP = {
    " ": "spc",
    ".": "dot",
    ",": "comma",
    "-": "minus",
    "=": "equal",
    "/": "slash",
    "\\": "backslash",
    ";": "semicolon",
    "'": "apostrophe",
    "[": "bracket_left",
    "]": "bracket_right",
    "`": "grave_accent",
    "\n": "ret",
    ">": "shift-dot",
    "<": "shift-comma",
    '"': "shift-apostrophe",
    ":": "shift-semicolon",
    "_": "shift-minus",
    "+": "shift-equal",
    "?": "shift-slash",
    "|": "shift-backslash",
    "!": "shift-1",
    "@": "shift-2",
    "#": "shift-3",
    "$": "shift-4",
    "%": "shift-5",
    "^": "shift-6",
    "&": "shift-7",
    "*": "shift-8",
    "(": "shift-9",
    ")": "shift-0",
    "{": "shift-bracket_left",
    "}": "shift-bracket_right",
    "~": "shift-grave_accent",
}


def key_name(ch):
    if ch in KEYMAP:
        return KEYMAP[ch]
    if ch.isalpha() and ch.isupper():
        return "shift-" + ch.lower()
    return ch


class Qemu:
    def __init__(self):
        self.proc = None

    def start(self, allow_reboot=False):
        os.makedirs(WORK, exist_ok=True)
        argv = [
                "qemu-system-i386",
                "-display", "none",
                "-serial", "none",
                "-monitor", "stdio",
                "-m", "256M",
                "-boot", "d",
                "-no-reboot",
                "-cdrom", ISO,
                "-hda", DISK,
        ]
        if allow_reboot:
            argv.remove("-no-reboot")
        self.proc = subprocess.Popen(
            argv,
            stdin=subprocess.PIPE,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def command(self, text):
        if not self.alive():
            raise RuntimeError("QEMU 已退出（很可能是三重故障）")
        self.proc.stdin.write((text + "\n").encode())
        self.proc.stdin.flush()

    def type_text(self, text, delay=0.04):
        for ch in text:
            self.command("sendkey " + key_name(ch))
            time.sleep(delay)

    def screen(self, tag):
        path = os.path.join(WORK, f"screen-{tag}.bin")
        self.command(f'pmemsave {VGA_ADDR} {VGA_SIZE} "{path}"')
        time.sleep(0.4)
        with open(path, "rb") as handle:
            data = handle.read()
        rows = []
        for row in range(25):
            line = []
            for col in range(80):
                offset = (row * 80 + col) * 2
                char = data[offset] if offset < len(data) else 0x20
                line.append(chr(char) if 32 <= char < 127 else " ")
            rows.append("".join(line).rstrip())
        return rows

    def wait_for(self, needle, tag, timeout=BOOT_TIMEOUT):
        deadline = time.time() + timeout
        rows = []
        while time.time() < deadline:
            rows = self.screen(tag)
            if needle in "\n".join(rows):
                return rows
            time.sleep(1.0)
        raise AssertionError(
            f"等待超时：屏幕上没有出现 {needle!r}\n" + "\n".join(rows)        )

    def stop(self):
        if self.alive():
            try:
                self.command("quit")
            except RuntimeError:
                pass
        if self.proc is not None:
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()


class Checks:
    def __init__(self):
        self.passed = 0
        self.failed = 0

    def ok(self, condition, message, screen=None):
        if condition:
            self.passed += 1
            print(f"  PASS  {message}")
        else:
            self.failed += 1
            print(f"  FAIL  {message}")
            if screen:
                print("-------- 屏幕内容 --------")
                print("\n".join(screen))
                print("--------------------------")

    def contains(self, screen, needle, message):
        text = screen if isinstance(screen, str) else "\n".join(screen)
        self.ok(needle in text, message, screen)


# ---------------- FAT12 独立解析（不依赖内核代码） ----------------


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


class Fat12Image:
    def __init__(self, path):
        with open(path, "rb") as handle:
            self.data = handle.read()
        self.bytes_per_sector = u16(self.data, 11)
        self.sectors_per_cluster = self.data[13]
        self.reserved = u16(self.data, 14)
        self.num_fats = self.data[16]
        self.root_entries = u16(self.data, 17)
        self.total_sectors = u16(self.data, 19) or u32(self.data, 32)
        self.fat_size = u16(self.data, 22)
        self.root_start = self.reserved + self.num_fats * self.fat_size
        self.root_sectors = (self.root_entries * 32 + self.bytes_per_sector - 1) // self.bytes_per_sector
        self.data_start = self.root_start + self.root_sectors
        self.cluster_count = (self.total_sectors - self.data_start) // self.sectors_per_cluster
        self.cluster_bytes = self.bytes_per_sector * self.sectors_per_cluster

    def fat_entry(self, index, fat_index=0):
        base = (self.reserved + fat_index * self.fat_size) * self.bytes_per_sector
        offset = base + index * 3 // 2
        value = self.data[offset] | (self.data[offset + 1] << 8)
        return (value >> 4) if index % 2 else (value & 0xFFF)

    def chain(self, start):
        clusters = []
        current = start
        while 2 <= current < 0xFF8 and len(clusters) < self.cluster_count + 2:
            clusters.append(current)
            current = self.fat_entry(current)
        return clusters, current

    def cluster_offset(self, cluster):
        return (self.data_start + (cluster - 2) * self.sectors_per_cluster) * self.bytes_per_sector

    def root_entries_list(self):
        base = self.root_start * self.bytes_per_sector
        entries = []
        for index in range(self.root_entries):
            offset = base + index * 32
            raw = self.data[offset:offset + 32]
            if len(raw) < 32 or raw[0] == 0x00:
                break
            if raw[0] == 0xE5:
                continue
            name = raw[0:8].decode("ascii", "replace").rstrip()
            ext = raw[8:11].decode("ascii", "replace").rstrip()
            entries.append(
                {
                    "name": f"{name}.{ext}" if ext else name,
                    "attr": raw[11],
                    "cluster": u16(raw, 26),
                    "size": u32(raw, 28),
                }
            )
        return entries

    def find(self, name):
        for entry in self.root_entries_list():
            if entry["name"].upper() == name.upper():
                return entry
        return None

    def free_cluster_count(self):
        return sum(1 for index in range(2, self.cluster_count + 2) if self.fat_entry(index) == 0)


def expected_bytes(size):
    """与 shell 里 mkfile 的填充规则保持一致。"""
    out = bytearray(size)
    for i in range(size):
        column = i % 48
        if column == 47:
            out[i] = 0x0A
        elif column < 5:
            out[i] = ord("A") + column
        else:
            out[i] = ord("a") + (i // 48) % 26
    return bytes(out)


def fsck_clean(path):
    if shutil.which("fsck.fat") is None:
        return True, "fsck.fat 未安装，跳过"
    result = subprocess.run(
        ["fsck.fat", "-n", path], capture_output=True, text=True
    )
    output = (result.stdout + result.stderr).strip()
    return result.returncode == 0, output


def make_disk():
    os.makedirs(WORK, exist_ok=True)
    if os.path.exists(DISK):
        os.remove(DISK)
    # 1.44 MB + 每簇 1 扇区：40000 字节的文件会跨 79 个簇，
    # 这样多簇写入、簇链链接与回收都能被真正覆盖到。
    subprocess.run(
        ["dd", "if=/dev/zero", f"of={DISK}", "bs=512", "count=2880", "status=none"],
        check=True,
    )
    subprocess.run(["mkfs.fat", "-F", "12", "-s", "1", DISK], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def round_one(checks):
    print("\n[第 1 轮] 启动、help、uptime、写文件、列出、读取")
    qemu = Qemu()
    qemu.start()
    try:
        screen = qemu.wait_for("Type 'help'", "boot")
        checks.contains(screen, "XuanJi-OS", "启动横幅出现")
        checks.ok(
            screen[0].startswith("XuanJi-OS v"), "第一行是版本横幅"
        )
        checks.ok(screen[1].startswith("====="), "第二行是分隔线")
        checks.ok(
            screen[2] == "Type 'help' for a list of commands.",
            "第三行直接是提示，没有多余空行",
        )
        checks.ok(screen[3].startswith(">"), "第四行是提示符")
        checks.ok(
            not any("Interrupts" in row for row in screen),
            "启动日志没有多余的中断提示行",
        )

        qemu.type_text("uptime\n")
        time.sleep(0.8)
        first = "\n".join(qemu.screen("uptime-a"))
        time.sleep(2.2)
        qemu.type_text("uptime\n")
        time.sleep(0.8)
        second = "\n".join(qemu.screen("uptime-b"))
        checks.ok(first != second, "PIT 中断在走：uptime 数值有变化")

        qemu.type_text("help\n")
        time.sleep(0.6)
        screen = qemu.screen("help")
        checks.contains(screen, "Commands:", "help 输出命令列表")
        checks.contains(screen, "uptime", "help 列出 uptime")

        qemu.type_text("uptime\n")
        time.sleep(0.6)
        screen = qemu.screen("uptime")
        checks.contains(screen, "Uptime:", "uptime 正常执行（关键回归）")

        qemu.type_text("write test.txt hello world\n")
        time.sleep(0.8)
        screen = qemu.screen("write")
        checks.contains(screen, "Wrote 11 bytes to test.txt", "write 写入 11 字节")

        qemu.type_text("touch empty.txt\n")
        time.sleep(0.6)

        qemu.type_text("ls\n")
        time.sleep(0.8)
        screen = qemu.screen("ls")
        checks.contains(screen, "TEST.TXT", "ls 列出 TEST.TXT")
        checks.contains(screen, "EMPTY.TXT", "ls 列出 EMPTY.TXT")
        checks.contains(screen, "11 B", "ls 显示文件大小")

        qemu.type_text("cat test.txt\n")
        time.sleep(0.8)
        screen = qemu.screen("cat")
        checks.contains(screen, "hello world", "cat 读回文件内容")

        qemu.type_text("cat nope.txt\n")
        time.sleep(0.8)
        screen = qemu.screen("cat-missing")
        checks.contains(screen, "no such file", "cat 不存在的文件有错误提示")

        qemu.type_text("df\n")
        time.sleep(0.8)
        screen = qemu.screen("df")
        checks.contains(screen, "clusters used", "df 报告簇使用情况")

        qemu.type_text("mkfile big.bin 40000\n")
        time.sleep(4.0)
        screen = qemu.screen("mkfile")
        checks.contains(screen, "Created big.bin (40000 bytes)",
                        "mkfile 写出 40000 字节（79 个簇）")

        qemu.type_text("cat big.bin\n")
        time.sleep(6.0)
        screen = qemu.screen("cat-big")
        checks.ok(qemu.alive(), "cat 大文件后虚拟机仍然存活")
        checks.ok(screen[-1].strip() == ">", "cat 大文件后提示符恢复", screen)

        verdict, output = fsck_clean(DISK)
        checks.ok(verdict, f"第 1 轮结束时 fsck.fat 无错误 {output if not verdict else ''}")

        image = Fat12Image(DISK)
        entry = image.find("TEST.TXT")
        checks.ok(entry is not None, "镜像里能解析出 TEST.TXT")
        if entry:
            checks.ok(entry["size"] == 11, f"TEST.TXT 大小正确（{entry['size']}）")
            clusters, last = image.chain(entry["cluster"])
            expected = (entry["size"] + image.cluster_bytes - 1) // image.cluster_bytes
            checks.ok(len(clusters) == max(expected, 1),
                      f"簇链长度与文件大小匹配（{len(clusters)} 簇）")
            checks.ok(last >= 0xFF8, f"簇链以 EOC 结束（0x{last:03X}）")
            stored = image.data[image.cluster_offset(clusters[0]):][:entry["size"]]
            checks.ok(stored == b"hello world", "磁盘上实际存放了正确内容")

        big = image.find("BIG.BIN")
        checks.ok(big is not None, "镜像里能解析出 BIG.BIN")
        if big:
            checks.ok(big["size"] == 40000, f"BIG.BIN 大小正确（{big['size']}）")
            clusters, last = image.chain(big["cluster"])
            checks.ok(len(clusters) == 79,
                      f"40000 字节跨 79 个簇（实际 {len(clusters)}）")
            checks.ok(last >= 0xFF8, f"多簇链以 EOC 结束（0x{last:03X}）")
            checks.ok(len(set(clusters)) == len(clusters), "簇链没有重复簇")
            content = b"".join(
                image.data[image.cluster_offset(c):][:512] for c in clusters
            )[:40000]
            checks.ok(content == expected_bytes(40000),
                      "多簇文件内容与写入时逐字节一致")
            fat0 = [image.fat_entry(c, 0) for c in clusters]
            fat1 = [image.fat_entry(c, 1) for c in clusters]
            checks.ok(fat0 == fat1, "两份 FAT 表内容一致")

        empty = image.find("EMPTY.TXT")
        checks.ok(empty is not None and empty["size"] == 0, "EMPTY.TXT 是 0 字节")

        checks.ok(qemu.alive(), "第 1 轮结束时虚拟机仍然存活")
    finally:
        qemu.stop()


def round_two(checks):
    print("\n[第 2 轮] 同一镜像重启：数据持久化、删除、簇回收")
    qemu = Qemu()
    qemu.start()
    try:
        qemu.wait_for("Type 'help'", "boot2")

        qemu.type_text("ls\n")
        time.sleep(0.8)
        screen = qemu.screen("ls2")
        checks.contains(screen, "TEST.TXT", "重启后文件仍然存在（持久化）")

        qemu.type_text("rm test.txt\n")
        time.sleep(0.8)
        screen = qemu.screen("rm")
        checks.contains(screen, "Deleted: test.txt", "rm 删除成功")

        qemu.type_text("rm big.bin\n")
        time.sleep(4.0)
        screen = qemu.screen("rm-big")
        checks.contains(screen, "Deleted: big.bin", "删除 79 个簇的大文件")

        qemu.type_text("mkfile again.bin 1000\n")
        time.sleep(3.0)
        screen = qemu.screen("mkfile-again")
        checks.contains(screen, "Created again.bin (1000 bytes)",
                        "删除后重新写文件（2 个簇）")

        qemu.type_text("clear\n")
        time.sleep(0.5)
        qemu.type_text("ls\n")
        time.sleep(0.8)
        screen = qemu.screen("ls3")
        checks.ok("TEST.TXT" not in "\n".join(screen), "删除后 ls 不再显示 TEST.TXT", screen)
        checks.contains(screen, "EMPTY.TXT", "其他文件未受影响")

        qemu.type_text("cat test.txt\n")
        time.sleep(0.8)
        screen = qemu.screen("cat-deleted")
        checks.contains(screen, "no such file", "删除后 cat 报不存在")

        checks.ok(qemu.alive(), "第 2 轮结束时虚拟机仍然存活")

        verdict, output = fsck_clean(DISK)
        checks.ok(verdict, f"删除后 fsck.fat 无错误 {output if not verdict else ''}")

        image = Fat12Image(DISK)
        checks.ok(image.find("TEST.TXT") is None, "镜像里 TEST.TXT 目录项已清除")
        free = image.free_cluster_count()
        again = image.find("AGAIN.BIN")
        checks.ok(again is not None and again["cluster"] == 2,
                  "释放的簇从编号 2 开始被复用")
        checks.ok(free == image.cluster_count - 2,
                  f"除 AGAIN.BIN 的 2 个簇外全部空闲（空闲 {free}/{image.cluster_count}）")
    finally:
        qemu.stop()


def round_three(checks):
    print("\n[第 3 轮] 异常处理：故意触发缺页，确认不再三重故障")
    qemu = Qemu()
    qemu.start()
    try:
        qemu.wait_for("Type 'help'", "boot3")

        qemu.type_text("fault\n")
        time.sleep(2.0)
        screen = qemu.screen("fault")
        checks.contains(screen, "CPU EXCEPTION 14", "缺页异常被 IDT 捕获")
        checks.contains(screen, "Page Fault", "异常名称正确")
        checks.contains(screen, "cr2=fff00000", "CR2 指向出错地址")
        checks.contains(screen, "KERNEL PANIC", "进入 panic 并停机")
        checks.ok(qemu.alive(), "机器停机而不是复位重启（没有三重故障）")
    finally:
        qemu.stop()



def round_four(checks):
    print("\n[第 4 轮] reboot：复位后重新引导，且磁盘内容保留")
    qemu = Qemu()
    qemu.start(allow_reboot=True)
    try:
        qemu.wait_for("Type 'help'", "boot4")
        qemu.type_text("touch keep.txt\n")
        time.sleep(1.0)
        screen = qemu.screen("before-reboot")
        checks.contains(screen, "Created: keep.txt", "重启前创建文件成功")

        qemu.type_text("reboot\n")
        time.sleep(6.0)
        checks.ok(qemu.alive(), "reboot 没有让虚拟机退出（能重新引导）")

        rows = qemu.wait_for("Type 'help'", "after-reboot", timeout=60)
        checks.contains(rows, "XuanJi-OS", "复位后重新打印启动横幅")
        checks.ok(
            any(row.startswith(">") for row in rows), "重新引导后回到提示符"
        )

        qemu.type_text("ls\n")
        time.sleep(1.2)
        screen = qemu.screen("after-reboot-ls")
        checks.contains(screen, "KEEP.TXT", "重启后文件仍在（数据持久化）")
    finally:
        qemu.stop()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--keep", action="store_true", help="保留截图与测试镜像")
    args = parser.parse_args()

    if not os.path.exists(ISO):
        sys.exit(f"找不到 ISO：{ISO}，请先执行 make iso")

    if shutil.which("qemu-system-i386") is None:
        sys.exit("找不到 qemu-system-i386")

    make_disk()
    checks = Checks()
    try:
        round_one(checks)
        round_two(checks)
        round_three(checks)
        round_four(checks)
    finally:
        if not args.keep:
            shutil.rmtree(WORK, ignore_errors=True)

    print(f"\n结果：{checks.passed} 通过，{checks.failed} 失败")
    return 0 if checks.failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
