#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
if (($#)); then
  echo "Usage: bash build_rpi.sh (optional RPI_FIRMWARE_DIR=/path/to/firmware/boot)" >&2
  exit 2
fi

out=build/rpi
boot="$out/boot"
cache="$out/firmware"
firmware_revision=12eeaa12865869b07db760f4bbb7507ec6f1976c
clang_bin=${CLANG:-clang}
objcopy_bin=${OBJCOPY:-aarch64-linux-gnu-objcopy}
for tool in "$clang_bin" ld.lld "$objcopy_bin" python3 sha256sum flock; do
  command -v "$tool" >/dev/null || { echo "Missing build tool: $tool" >&2; exit 1; }
done
mkdir -p "$boot/overlays" "$boot/BIN"
exec 9>"$out/.build.lock"
flock 9
stage=$(mktemp -d "$out/.staging.XXXXXX")
trap 'rm -rf -- "$stage"' EXIT

flags=(--target=aarch64-none-elf -mcpu=cortex-a72 -mgeneral-regs-only
       -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie
       -nostdlib -fuse-ld=lld -O2 -g -DBUILD_KERNEL -DPLATFORM_RPI)
"$clang_bin" "${flags[@]}" -Qunused-arguments -c src/debug/core.c -o "$stage/debug_core.o"
"$clang_bin" "${flags[@]}" -Wl,-T,src/platform/rpi/kernel.ld \
  -Wl,-Map,"$out/kernel8.map" -o "$out/kernel8.elf" \
  src/platform/rpi/start.S src/debug/start.S "$stage/debug_core.o" src/platform/rpi/platform.c src/platform/rpi/paging.c \
  src/kernel.c src/memory.c src/vmm.c src/util.c src/filesystem.c src/block_storage.c \
  src/drivers/emmc.c src/console.c src/console_renderer.c src/display_mgr.c \
  src/platform/rpi/program.c src/platform/rpi/interrupts.c src/platform/rpi/cache.c \
  src/platform/rpi/i2c.c src/platform/rpi/lcd.c \
  src/elf64.c src/process.c src/user_memory.c src/dynamic_list.c src/syscall.c src/vfs.c src/file_descriptors.c \
  src/input_subsystem.c src/tty.c src/platform/rpi/pcie.c \
  src/drivers/usb/usb.c src/drivers/usb/xhci.c
"$objcopy_bin" -O binary "$out/kernel8.elf" "$stage/kernel8.img"

user_flags=(--target=aarch64-none-elf -mcpu=cortex-a72
            -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie
            -nostdlib -static -fuse-ld=lld -O2 -Wl,-e,_start
            -Wl,-Ttext=0x400000 -Wl,-z,max-page-size=4096)
"$clang_bin" "${user_flags[@]}" src/programs/hello_world.S -o "$boot/BIN/HELLO.ELF"
"$clang_bin" "${user_flags[@]}" src/programs/crt0.S src/programs/hello.c -o "$boot/BIN/C_HELLO.ELF"
python3 src/programs/make_pixels.py "$boot/BIN/PIXELS.RAW" "$out/pixels_image.h"
"$clang_bin" "${user_flags[@]}" -I "$out" src/programs/crt0.S src/programs/pixels.c -o "$boot/BIN/PIXELS.ELF"
"$clang_bin" "${user_flags[@]}" src/programs/crt0.S src/programs/lcd_demo.c -o "$boot/BIN/LCD_DEMO.ELF"

# Keep all firmware from one revision; never package a mismatched ELF/DAT pair.
manifest="$PWD/src/platform/rpi/firmware.sha256"
firmware_dir=${RPI_FIRMWARE_DIR:-$cache}
if [[ -z ${RPI_FIRMWARE_DIR:-} ]]; then
  mkdir -p "$cache/overlays"
  while read -r hash file; do
    if (cd "$cache" && sha256sum --check --status <<< "$hash  $file"); then continue; fi
    curl --fail --location --retry 2 --connect-timeout 15 --max-time 120 \
      "https://raw.githubusercontent.com/raspberrypi/firmware/$firmware_revision/boot/$file" \
      -o "$cache/$file.tmp"
    mv "$cache/$file.tmp" "$cache/$file"
  done < "$manifest"
fi
(cd "$firmware_dir" && sha256sum --check "$manifest")
publish_boot_file() {
  if cmp -s "$1" "$2"; then return; fi
  cp "$1" "$stage/boot-file"
  mv -fT "$stage/boot-file" "$2"
}
while read -r _ file; do publish_boot_file "$firmware_dir/$file" "$boot/$file"; done < "$manifest"
publish_boot_file src/platform/rpi/config.txt "$boot/config.txt"
printf 'CustomOS Raspberry Pi 4 ARM64\r\nUse fs for the VFS and fat for the boot volume.\r\nUse ls, cd NAME, cat NAME and exit over UART or a USB keyboard.\r\n' > "$boot/README.TXT"
printf 'Run HELLO, C_HELLO, PIXELS or LCD_DEMO from the main prompt.\r\nEsc stops the latest graphics program.\r\n' >> "$boot/README.TXT"
# Replace the TFTP-served kernel in one rename so readers see a complete image.
mv -fT "$stage/kernel8.img" "$boot/kernel8.img"
python3 -B - "$boot" "$out/customos-rpi4.img" <<'PY'
import sys
from pathlib import Path
from make_fat32_image import build_image
build_image(Path(sys.argv[1]), Path(sys.argv[2]))
PY
echo "Pi 4 image ready: $out/customos-rpi4.img (256 MiB)"
