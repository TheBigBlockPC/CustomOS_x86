# Raspberry Pi 4 Model B

Run `bash build_rpi.sh` on Linux. The build uses Clang, LLD, AArch64 GNU
objcopy, Python 3, sha256sum, and flock. It produces a 256 MiB MBR/FAT32 microSD image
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

## 20×4 I²C LCD

The kernel probes for an HD44780-compatible 20×4 display with a PCF8574 or
PCF8574A backpack at address `0x27` or `0x3f`. It expects RS, R/W, E, and
active-high backlight on P0–P3, and D4–D7 on P4–P7.
[HD44780U datasheet](https://cdn-shop.adafruit.com/datasheets/HD44780.pdf)
[PCF8574 datasheet](https://www.ti.com/lit/ds/symlink/pcf8574.pdf)

Connect SDA to GPIO2 (physical pin 3), SCL to GPIO3 (physical pin 5), and
connect grounds. For a 5 V backpack with pull-ups to 5 V, use a bidirectional
I²C level shifter between the Pi and the backpack. The Pi side uses 3.3 V.

When the display initializes at boot, the kernel adds two fixed-size files.
Reads return the last successfully written bytes, initially spaces for text
and zeros for CGRAM.

| File | Size | Offset and contents |
| --- | ---: | --- |
| `/dev/lcd/text` | 80 bytes | `row * 20 + column` for zero-based positions. Writes continue onto the next visible row. Every byte is an LCD character code, including `0x00`–`0x07` for custom glyphs. |
| `/dev/lcd/cgram` | 64 bytes | `glyph * 8 + row` for eight 5×8 glyph slots. The low five bits of each byte set the dots for one row, with bit 4 at the left. Partial writes update the addressed rows. |

Use the existing offset-based VFS read and write syscalls. A nonempty write
that extends past the end of either file fails. At the shell prompt, run
`LCD_DEMO` to define two glyphs and draw text at several offsets, including a
write across the first row boundary. The BSC1 I²C driver is available to
kernel drivers. [BCM2711 peripherals](https://pip-assets.raspberrypi.com/categories/545-raspberry-pi-4-model-b/documents/RP-008248-DS-1-bcm2711-peripherals.pdf?disposition=inline#page=25)

## Direct Ethernet boot and Pico serial bridge

Connect the Pi 4's built-in Ethernet port directly to a dedicated Ethernet
interface on the Linux host. The scripts use an isolated `192.168.77.0/24`
subnet. Replace `enp7s0` below with the interface that's connected to the Pi.
Run the host script on the dedicated link since it provides DHCP and TFTP.

On hosts using NetworkManager, create a static profile once. It restores the
server address when the Pi reconnects after a power cycle.

```bash
nmcli connection add type ethernet ifname enp7s0 con-name customos-pi-boot \
    connection.autoconnect-priority 100 ipv4.method manual \
    ipv4.addresses 192.168.77.1/24 ipv4.never-default yes ipv6.method disabled
nmcli connection up customos-pi-boot
```

For an unmanaged interface, bring it up with `sudo ip link set enp7s0 up` and
assign `192.168.77.1/24` with `sudo ip addr replace 192.168.77.1/24 dev enp7s0`.

```bash
./build_rpi.sh
sudo ./host_kernel.sh enp7s0
```

Keep `host_kernel.sh` running in a separate terminal or background it after
authenticating with `sudo`. It uses `dnsmasq` to serve `build/rpi/boot` and
hands out Pi boot addresses on that interface. Run `./build_rpi.sh` again to
publish a new kernel. The next boot picks up the new image without a server
restart, and downloads in progress can finish with the previous image.

If the Pi boot diagnostics show `net: down`, run `ip -br link show enp7s0`
on the host. `NO-CARRIER` means the Ethernet link is down. Check the cable,
the link LEDs, and the Pi's power. Once the link is up, look for
`192.168.77.1/24` in `ip -br -4 addr show enp7s0` and a `DHCPDISCOVER` in
the server log when the Pi attempts network boot. A zero gateway on the Pi
is expected on this direct link.

Set `BOOT_ORDER=0xf12` in the Pi 4's EEPROM configuration for Ethernet first
and microSD fallback. From Raspberry Pi OS, use `sudo -E rpi-eeprom-config --edit`,
save the setting, and reboot to apply it. The Pi gets the boot
firmware and kernel over Ethernet. Leave a CustomOS microSD card inserted if
you want the kernel to find `/BIN` and the other FAT files at runtime.
[Raspberry Pi EEPROM boot order](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html#BOOT_ORDER)

Build the RP2040 Pico firmware with Git, CMake, Ninja, and the `arm-none-eabi`
toolchain. The Pico SDK fetches its matching `picotool` on the first build.

```bash
mkdir -p build/deps
git clone --depth 1 --branch 2.2.0 https://github.com/raspberrypi/pico-sdk.git build/deps/pico-sdk
git -C build/deps/pico-sdk submodule update --init --depth 1 lib/tinyusb
cmake -S pico_bridge -B build/pico_bridge -G Ninja -DPICO_BOARD=pico
cmake --build build/pico_bridge
```

Hold BOOTSEL while connecting the Pico to the host and copy
`build/pico_bridge/customos_pico_bridge.uf2` to the `RPI-RP2` drive. With both
boards powered off, wire their 3.3 V signals as follows, then power the Pi and
reconnect the Pico over USB.

| Pico | Pi 4 physical pin | Signal |
| --- | --- | --- |
| GP0 | 10 (GPIO15) | Pico TX → Pi RX |
| GP1 | 8 (GPIO14) | Pi TX → Pico RX |
| GP2 | 11 (GPIO17) | Active-high reset request |
| GND | 6 (GND) | Common ground |

Run `./serial.sh` to send a USB CDC break and immediately follow the Pi's
115200-baud serial console. The Pico turns the break into a 100 ms pulse on
GP2. Press Ctrl+C to exit. If several bridges are attached, specify the USB
device path with `./serial.sh /dev/ttyACM0`. For the first boot, use
`./serial.sh --no-reset` and power-cycle the Pi to load the reset-aware kernel.
Subsequent resets work once that kernel has started its core 3 monitor.

### Ethernet framebuffer viewer

Core 3 samples the 640×480 HDMI scanout in RGB24 and broadcasts frames over
the direct link using EtherType `0x88b5`. It owns the
GENET transmit queue and continues monitoring GPIO17 during capture and
transmission. The viewer shows complete frames. A sample taken during a
screen update can contain parts of two refreshes.

Run the viewer as your desktop user. It uses GTK 3 and PyGObject (`python3-gi`,
`python3-gi-cairo`, and `gir1.2-gtk-3.0` on Debian or Ubuntu). The capture command needs
privileges to read Ethernet frames.

```bash
sudo tcpdump -i enp7s0 -p -B 8192 -s 0 -U -w - 'ether proto 0x88b5' |
    /usr/bin/python3 src/debug/viewer.py --pcap
```

Resize the window to scale the framebuffer while keeping its 4:3 aspect ratio.
Type in the window and press Enter to send commands through the Pico. The
Pi draws its responses on the framebuffer and mirrors them in the serial
log below. Use **Reset Pi** to reboot and **Connect Serial** to reopen a
disconnected Pico. Pass `--serial-port /dev/ttyACM0` to choose a device.
Close `serial.sh` before opening the window so it can claim the serial port.
Close the window or press Ctrl+C in the launching terminal to stop the
pipeline. Add `--snapshot frame.ppm` to the viewer
command to save the next complete frame and exit. On a host where the viewer
already has `CAP_NET_RAW`, pass `--interface enp7s0` for direct capture.

## Kernel and drivers

- The firmware loads the AArch64 bootstrap at physical `0x80000`. Core 0
  enters EL1 and brings up the shared high-half kernel. Cores 1 and 2 stay
  parked. Core 3 has a 4 KiB stack in reserved low RAM and polls GPIO17 with
  the MMU off. It arms the BCM2711 watchdog for a full reset when the pin goes
  high after being low, even if core 0 has locked up.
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
  are reserved. The scheduler runs on core 0.

## Verification

Run `python3 tests/run_rpi.py --usb --program-probes` with an ARM QEMU build
that models the Pi 4's BCM2711 PCIe controller. Set `QEMU_AARCH64` to select a
local emulator. The tests cover cardless boot, both SD addressing modes,
UART and USB keyboard input, FAT reads, concurrent ELF programs, graphics
preemption, system calls, fault recovery, and a GPIO17 watchdog reset. The
harness supplies PCIe link status because QEMU does not model link training. Run
`python3 tests/run_rpi_pcie_host.py` for link and firmware failure cases.
Physical EEPROM boot, HDMI output, and real card and USB transfers still
require validation on a Pi 4.
