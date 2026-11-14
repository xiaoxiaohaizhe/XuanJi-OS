# XuanJi-OS 构建脚本
#
#   make            构建内核
#   make iso        生成可引导 ISO
#   make run        在 QEMU 中运行（需要 disk.img）
#   make debug      以 gdb stub 模式运行（-s -S，端口 1234）
#   make test       无人值守的自动化冒烟测试
#   make disk       创建 64 MB FAT12 磁盘镜像（已存在则跳过）
#   make clean      清理构建产物

VERSION ?= $(shell ./version.sh 2>/dev/null || echo "v0.0.0-dev")

CXX      := g++
AS       := nasm
LD       := ld
GRUB     := grub-mkrescue
QEMU     := qemu-system-i386

BUILD_DIR := build
OBJ_DIR   := $(BUILD_DIR)/obj
ISO_DIR   := $(BUILD_DIR)/iso
KERNEL    := $(BUILD_DIR)/kernel.bin
ISO       := $(BUILD_DIR)/xuanji.iso
DISK      := disk.img

# -fno-pie/-fno-pic：Ubuntu 的 g++ 默认生成 PIE，静态内核链接会失败
# -fno-stack-protector/-fno-asynchronous-unwind-tables：内核里没有 libc 支持
# -fno-builtin：不要自作聪明地把循环换成 memcpy
CXXFLAGS := -m32 -std=c++17 -ffreestanding -nostdlib -fno-exceptions -fno-rtti \
            -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables \
            -fno-builtin -fno-omit-frame-pointer \
            -Wall -Wextra -Wshadow -Wundef -Wpointer-arith \
            -O2 -g -I kernel/include -MMD -MP -DVERSION=\"$(VERSION)\"

ASFLAGS := -f elf32 -g -F dwarf
LDFLAGS := -m elf_i386 -T linker.ld -z noexecstack --build-id=none

CXX_SOURCES := $(sort $(wildcard kernel/src/*.cpp))
ASM_SOURCES := $(sort $(wildcard kernel/src/*.asm))
OBJECTS     := $(OBJ_DIR)/boot.o \
               $(patsubst kernel/src/%.cpp,$(OBJ_DIR)/%.o,$(CXX_SOURCES)) \
               $(patsubst kernel/src/%.asm,$(OBJ_DIR)/%.o,$(ASM_SOURCES))
DEPS        := $(OBJECTS:.o=.d)

.PHONY: all iso run debug test disk clean distclean help

all: $(KERNEL)

help:
	@sed -n '3,11p' Makefile

$(OBJ_DIR)/boot.o: boot/multiboot/boot.asm
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(OBJ_DIR)/%.o: kernel/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(OBJ_DIR)/%.o: kernel/src/%.asm
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

$(KERNEL): $(OBJECTS) linker.ld
	@mkdir -p $(dir $@)
	$(LD) $(LDFLAGS) -o $@ $(OBJECTS)
	@grub-file --is-x86-multiboot $@ && echo "  multiboot header OK"
	@echo "  kernel: $@ ($$(stat -c%s $@) bytes, VERSION=$(VERSION))"

iso: $(ISO)

$(ISO): $(KERNEL) boot/grub/grub.cfg
	@rm -rf $(ISO_DIR)
	@mkdir -p $(ISO_DIR)/boot/grub
	@cp $(KERNEL) $(ISO_DIR)/boot/kernel.bin
	@cp boot/grub/grub.cfg $(ISO_DIR)/boot/grub/grub.cfg
	@$(GRUB) -o $@ $(ISO_DIR) >/dev/null 2>&1 || \
	  { echo "grub-mkrescue failed (install grub-pc-bin grub-common xorriso)"; exit 1; }
	@echo "  iso:    $@"

disk:
	@if [ ! -f $(DISK) ]; then \
	  dd if=/dev/zero of=$(DISK) bs=1M count=64 status=none; \
	  mkfs.fat -F 12 $(DISK) >/dev/null; \
	  echo "  disk:   $(DISK) created (64 MB, FAT12)"; \
	fi

run: $(ISO) disk
	$(QEMU) -cdrom $(ISO) -hda $(DISK) -m 256M -boot d -serial stdio

debug: $(ISO) disk
	$(QEMU) -cdrom $(ISO) -hda $(DISK) -m 256M -boot d -no-reboot -serial stdio -s -S

test: $(ISO) disk
	python3 tests/run_tests.py

clean:
	rm -rf $(BUILD_DIR)
	@echo "  cleaned $(BUILD_DIR)"

distclean: clean
	rm -f $(DISK)
	@echo "  removed $(DISK)"

-include $(DEPS)
