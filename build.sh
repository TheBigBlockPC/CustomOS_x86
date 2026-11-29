#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

flags=(
  -target x86_64-pc-windows-msvc
  -ffreestanding -fno-builtin -nostdlib
  -mno-red-zone -mgeneral-regs-only -fno-stack-protector
  -fuse-ld=lld
)

clang "${flags[@]}" \
  -Wl,-entry:efi_main -Wl,-subsystem:efi_application \
  -o bootx64.efi \
  src/main.c src/console_renderer.c src/console.c src/util.c src/display_mgr.c

clang "${flags[@]}" \
  -Wl,-entry:kernel_entry -Wl,-subsystem:native \
  -Wl,-base:0xffffffff80000000 -Wl,-fixed -Wl,-dynamicbase:no \
  -o kernel.exe \
  -DBUILD_KERNEL \
  src/boot.c \
  src/console_renderer.c \
  src/console.c \
  src/kernel.c \
  src/drivers/keyboard_ps2.c \
  src/input_subsystem.c \
  src/tty.c \
  src/memory.c \
  src/cpu.c \
  src/paging.c \
  src/util.c \
  src/gdt/gdt.c \
  src/gdt/gdt.S \
  src/interrupts/interrupts.c \
  src/interrupts/interrupts.S \
  src/panic.c \
  src/acpi.c \
  src/pcie.c \
  src/drivers/nvme.c \
  src/drivers/sata.c \
  src/block_storage.c \
  src/filesystem.c \
  src/vmm.c \
  src/hpet.c \
  src/syscall.c \
  src/tss.c \
  src/syscall_entry.S \
  src/dynamic_list.c \
  src/process.c \
  src/user_memory.c \
  src/file_descriptors.c \
  src/vfs.c \
  src/elf64.c \
  src/display_mgr.c  \
  src/interrupts/apic.c \
  src/interrupts/lapic_timer.c \
  src/drivers/usb/usb.c \
  src/drivers/usb/xhci.c

mkdir -p test_env/EFI/BOOT
mkdir -p test_env/BIN

clang --target=x86_64-unknown-linux-gnu -DSYS_EXIT=3 \
  -fuse-ld=lld -nostdlib -static -Wl,-e,_start -Wl,-Ttext=0x400000 \
  src/programs/hello_world.S -o test_env/BIN/HELLO.elf

user_flags=(--target=x86_64-unknown-linux-gnu \
    -ffreestanding \
    -fno-stack-protector \
    -fno-pic \
    -fno-pie \
    -mno-red-zone \
    -nostdlib \
    -static \
    -fuse-ld=lld \
    -Wl,-e,_start \
    -Wl,-Ttext=0x400000)
clang "${user_flags[@]}" src/programs/crt0.S src/programs/hello.c -o test_env/BIN/C_HELLO.elf
python3 src/programs/make_pixels.py test_env/BIN/PIXELS.RAW build/pixels-x86/pixels_image.h
clang "${user_flags[@]}" -I build/pixels-x86 src/programs/crt0.S src/programs/pixels.c -o test_env/BIN/PIXELS.elf
cp bootx64.efi kernel.exe test_env/EFI/BOOT/
