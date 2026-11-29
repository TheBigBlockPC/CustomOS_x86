@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "CLANG=C:\Program Files\LLVM\bin\clang.exe"
::set "CLANG=C:\Users\j.naumann\appdata\Local\Programs\LLVM\bin\clang.exe"
set "FLAGS=-target x86_64-pc-windows-msvc -ffreestanding -fno-builtin -nostdlib -mno-red-zone -mgeneral-regs-only -fno-stack-protector -fuse-ld=lld"

"%CLANG%" %FLAGS% -Wl,-entry:efi_main -Wl,-subsystem:efi_application -o bootx64.efi src/main.c src/console_renderer.c src/console.c src/util.c src/display_mgr.c
if errorlevel 1 goto fail

"%CLANG%" %FLAGS% -DBUILD_KERNEL -Wl,-entry:kernel_entry -Wl,-subsystem:native -Wl,-base:0xffffffff80000000 -Wl,-fixed -Wl,-dynamicbase:no -o kernel.exe src/boot.c src/console_renderer.c src/console.c src/kernel.c src/drivers/keyboard_ps2.c src/input_subsystem.c src/tty.c src/memory.c src/cpu.c src/paging.c src/util.c src/gdt/gdt.c src/gdt/gdt.S src/interrupts/interrupts.c src/interrupts/interrupts.S src/panic.c src/acpi.c src/pcie.c src/drivers/nvme.c src/drivers/sata.c src/block_storage.c src/filesystem.c src/vmm.c src/hpet.c src/syscall.c src/tss.c src/syscall_entry.S src/elf64.c src/display_mgr.c src/interrupts/apic.c src/interrupts/lapic_timer.c src/drivers/usb/usb.c src/drivers/usb/xhci.c src/dynamic_list.c src/process.c src/user_memory.c src/vfs.c src/file_descriptors.c
if errorlevel 1 goto fail

mkdir test_env\BIN

"%CLANG%" --target=x86_64-unknown-linux-gnu -DSYS_EXIT=3 -fuse-ld=lld -nostdlib -static -Wl,-e,_start -Wl,-Ttext=0x400000 src/programs/hello_world.S -o test_env\BIN\HELLO.elf
if errorlevel 1 goto fail

"%CLANG%" --target=x86_64-unknown-linux-gnu -DSYS_EXIT=3 -fuse-ld=lld -nostdlib -static -Wl,-e,_start -Wl,-Ttext=0x400000 src/programs/crt0.S src/programs/hello.c -o test_env\BIN\C_HELLO.elf
if errorlevel 1 goto fail
python src/programs/make_pixels.py test_env\BIN\PIXELS.RAW build\pixels-x86\pixels_image.h
if errorlevel 1 goto fail
"%CLANG%" --target=x86_64-unknown-linux-gnu -ffreestanding -fno-stack-protector -fno-pic -fno-pie -fuse-ld=lld -nostdlib -static -Wl,-e,_start -Wl,-Ttext=0x400000 -I build\pixels-x86 src/programs/crt0.S src/programs/pixels.c -o test_env\BIN\PIXELS.elf
if errorlevel 1 goto fail
if not exist "test_env\EFI\BOOT" mkdir "test_env\EFI\BOOT"
copy /y bootx64.efi test_env\EFI\BOOT\ >nul
if errorlevel 1 goto fail
copy /y kernel.exe test_env\EFI\BOOT\ >nul
if errorlevel 1 goto fail
popd
exit /b 0

:fail
popd
exit /b 1
