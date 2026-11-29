# Raspberry Pi 4 Model B

Run `bash build_rpi.sh` on Linux. The build uses Clang, LLD, AArch64 GNU
objcopy, Python 3, and sha256sum. It produces a 256 MiB MBR/FAT32 microSD image
at `build/rpi/customos-rpi4.img` and leaves the raw kernel, ELF symbols, and
linker map under `build/rpi/`. `CLANG` and `OBJCOPY` can override the tool paths.

The first build uses curl to fetch the Pi 4 firmware and device tree. Firmware
files are cached and checked against `src/platform/rpi/firmware.sha256`.
For an offline build, set `RPI_FIRMWARE_DIR` to the `boot` directory of the pinned
firmware revision. The same checksums apply. [Pinned Raspberry Pi firmware](https://github.com/raspberrypi/firmware/tree/12eeaa12865869b07db760f4bbb7507ec6f1976c/boot)

Write the image to a microSD card with an image writer and boot a Raspberry Pi
4 Model B configured for SD boot. Connect HDMI and a USB boot-protocol keyboard
before powering on. The console also mirrors to 3.3 V UART at 115200 baud, 8N1,
on GPIO14/TXD (pin 8), GPIO15/RXD (pin 10), and ground (pin 6). The firmware
configuration reserves PL011 for UART by disabling Bluetooth. [Raspberry Pi boot configuration](https://www.raspberrypi.com/documentation/computers/config_txt.html)

At the prompt, enter `fs` to browse the VFS or `fat` to inspect the SD card's
boot files. Inside `fat`, use `cat README` to read the boot-volume notes.
Enter `HELLO` for the assembly demo, `C_HELLO` for the graphics demo, or
`PIXELS` to draw a file through the VFS. The shell accepts new commands
while programs are running. Esc closes the most recently launched graphics
program. [VFS guide](vfs.md)

## Kernel and drivers

- The firmware loads the AArch64 bootstrap at physical `0x80000`. It parks the
  secondary cores, enters EL1, and brings up the shared high-half kernel.
  Normal RAM and the kernel back buffer are write-back cacheable. Mailbox,
  scanout, and xHCI DMA pages use noncacheable mappings. Device registers use
  Device memory. The ELF loader synchronizes the instruction cache before
  running newly loaded code.
- BCM2711's GIC-400 and the ARM generic timer drive the 60 Hz display and
  scheduler tick. User processes run at EL0 in separate TTBR0 address spaces.
  SVC uses the existing syscall numbers with the number in x8, arguments in
  x0/x1, and return value in x0. Preemption saves both general and SIMD
  registers. EL0 faults are reported to the console and terminate the process.
  [BCM2711 device tree](https://github.com/raspberrypi/linux/blob/rpi-6.12.y/arch/arm/boot/dts/broadcom/bcm2711.dtsi)
  [Arm Generic Timer](https://documentation-service.arm.com/static/66c4754f32f35b31ceb317ff)
- EMMC2 provides 4-bit, up to 25 MHz microSD reads through the shared
  4096-byte block-storage API. Each read transfers eight sectors. The driver
  supports byte-addressed SDSC and sector-addressed SDHC/SDXC cards. The FAT
  shell and ELF loader use this same block-storage interface.
- The Pi's BCM2711 PCIe root port brings up its onboard VL805 and reuses the
  shared xHCI/HID keyboard driver. Keyboard enumeration happens at boot.
  The physical allocator manages low ARM RAM below 1 GiB, bounded by the
  firmware's memory report. The first 16 MiB and any overlapping firmware DTB
  are reserved. The port uses one CPU, as does the x86 scheduler.

## Verification

Run `python3 tests/run_rpi.py --usb --program-probes` with an ARM QEMU build
that models the Pi 4's BCM2711 PCIe controller. Set `QEMU_AARCH64` to select a
local emulator. The tests cover cardless boot, both SD addressing modes,
UART and USB keyboard input, FAT reads, concurrent ELF programs, graphics
preemption, system calls, and fault recovery. The harness supplies PCIe link status
because QEMU does not model link training. Run
`python3 tests/run_rpi_pcie_host.py` for link and firmware failure cases.
Physical EEPROM boot, HDMI output, and real card and USB transfers still
require validation on a Pi 4.
