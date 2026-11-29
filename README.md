# CustomOS

Run `bash build.sh` on Linux or `build.bat` on Windows to build `bootx64.efi`
and `kernel.exe`. Both x86 UEFI files are copied to `test_env/EFI/BOOT`. The EFI
loader reads the kernel from that boot volume and maps it at `0xffffffff80000000`.
The handoff preserves the framebuffer console, final UEFI memory map, and ACPI
RSDP. The kernel creates its own allocator, stack, and page tables.

Run `bash build_rpi.sh` to build the Raspberry Pi 4 ARM64 SD image at
`build/rpi/customos-rpi4.img`. See [the Pi build and boot guide](docs/raspberry-pi.md).

On Windows, run `run.bat` with Python 3 and QEMU installed. The script uses
Python's standard library to rebuild `fat32.img` from `test_env` before launch;
it needs neither administrator rights nor WSL. QEMU is expected at
`C:\Program Files\qemu`.

Memory/exception APIs, validation instructions, and the foundation review are in
[docs/foundation.md](docs/foundation.md). Run `python3 tests/run_foundation.py` for
host regression checks and QEMU NVMe/SATA boot tests.

The periodic local APIC timer API and HPET calibration are described in
[docs/timers.md](docs/timers.md). Run `python3 tests/run_timer_host.py` for the
timer driver host checks.

Run `python3 tests/run_elf_x86.py` to verify ELF loading, BSS, heap reuse,
process exit, VFS syscalls, and repeated launches through the x86 shell.

Use `fs` to browse the VFS and `PIXELS` to run the file-to-framebuffer demo.
See the [VFS and syscall guide](docs/vfs.md).
