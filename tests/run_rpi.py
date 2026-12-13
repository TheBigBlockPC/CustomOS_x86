#!/usr/bin/env python3
"""Boot the Pi kernel with a QEMU raspi4b model that implements BCM2711 PCIe.

Build with bash build_rpi.sh first. QEMU bypasses VideoCore/EEPROM firmware;
This checks ARM startup, MMU, allocator, EMMC2 PIO, FAT, UART shell, and
the GPIO watchdog reset. Use --usb to also check PCIe xHCI keyboard input.
All disks use temporary snapshots; the built image is never changed.
"""
import argparse
import json
import os
from pathlib import Path
import select
import shutil
import struct
import sys
import subprocess
import tempfile
import time

sys.dont_write_bytecode = True
from pixels_display import wait_for_pixels

ROOT = Path(__file__).resolve().parents[1]


def boot(args, temporary, disk, label):
    command = [args.qemu, '-M', 'raspi4b', '-display', 'none', '-monitor', 'none',
               '-serial', 'stdio', '-no-reboot', '-kernel', str(args.kernel)]
    # Upstream's PCIe model has no link-training state machine; initialize its
    # link-status shadow to RC/PHY-up/DL-active, as real hardware reports.
    command += ['-S']
    qmp_path = temporary / (label + '.qmp')
    for suffix in ('.in', '.out'):
        os.mkfifo(str(qmp_path) + suffix)
    qmp_input = os.open(str(qmp_path) + '.in', os.O_RDWR | os.O_NONBLOCK)
    qmp_output = os.open(str(qmp_path) + '.out', os.O_RDWR | os.O_NONBLOCK)
    command += ['-qmp', 'pipe:' + str(qmp_path)]
    qtest_path = temporary / (label + '.qtest')
    for suffix in ('.in', '.out'):
        os.mkfifo(str(qtest_path) + suffix)
    qtest_input = os.open(str(qtest_path) + '.in', os.O_RDWR | os.O_NONBLOCK)
    qtest_output = os.open(str(qtest_path) + '.out', os.O_RDWR | os.O_NONBLOCK)
    command += ['-qtest', 'pipe:' + str(qtest_path)]
    if args.usb:
        command += ['-device', 'qemu-xhci,id=usb,bus=pcie.1,addr=0,msi=off,msix=off']
        if disk:
            if label == 'SDHC':
                command += ['-device', 'usb-hub,id=hub,bus=usb.0,port=1',
                            '-device', 'usb-kbd,id=keyboard,bus=usb.0,port=1.1']
            else:
                command += ['-device', 'usb-kbd,id=keyboard,bus=usb.0']
    if disk:
        command += ['-drive', f'if=none,id=pi,format=raw,file={disk},snapshot=on',
                    '-device', f'sd-card,drive=pi,bus={args.sd_bus}']
    transcript = bytearray()
    stderr = temporary / (label + '.stderr')
    with stderr.open('wb') as errors:
        process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=errors, cwd=ROOT, bufsize=0,
                                   env={**os.environ, 'TMPDIR': str(temporary)})
        qmp_buffer = bytearray()
        qmp_events = []
        def wait_for(marker, offset=0):
            deadline = time.monotonic() + args.timeout
            while marker not in transcript[offset:]:
                if process.poll() is not None:
                    raise RuntimeError(f'{label}: QEMU exited: {stderr.read_text()}')
                if time.monotonic() >= deadline:
                    raise RuntimeError(f'{label}: timeout waiting for {marker!r}')
                if select.select([process.stdout], [], [], 0.1)[0]:
                    transcript.extend(os.read(process.stdout.fileno(), 65536))
                if b'PANIC:' in transcript:
                    raise RuntimeError(f'{label}: kernel panic')

        def send(text, marker=b'FS > '):
            offset = len(transcript)
            process.stdin.write(text.encode() + b'\r')
            process.stdin.flush()
            wait_for(marker, offset)
            return transcript[offset:]

        def read_qmp():
            deadline = time.monotonic() + 5
            while b'\n' not in qmp_buffer:
                if time.monotonic() >= deadline:
                    raise RuntimeError(f'QMP timed out: {stderr.read_text()}')
                if select.select([qmp_output], [], [], 0.1)[0]:
                    qmp_buffer.extend(os.read(qmp_output, 65536))
                elif process.poll() is not None:
                    raise RuntimeError(f'QEMU exited: {stderr.read_text()}')
            line, _, remaining = qmp_buffer.partition(b'\n')
            qmp_buffer[:] = remaining
            return json.loads(line)

        def qmp(execute, arguments=None):
            request = {'execute': execute}
            if arguments is not None:
                request['arguments'] = arguments
            os.write(qmp_input, json.dumps(request).encode() + b'\n')
            while True:
                reply = read_qmp()
                if 'error' in reply:
                    raise RuntimeError(reply['error'])
                if 'event' in reply:
                    qmp_events.append(reply)
                if 'return' in reply:
                    return reply['return']

        def qtest(command):
            os.write(qtest_input, command.encode() + b'\n')
            assert select.select([qtest_output], [], [], 5)[0], 'QTest did not respond'
            assert os.read(qtest_output, 65536).strip() == b'OK'

        def send_keys(codes, marker=b'FS > '):
            offset = len(transcript)
            for code in codes:
                combination = code if isinstance(code, list) else [code]
                qmp('send-key', {'keys': [{'type': 'qcode', 'data': key} for key in combination],
                                 'hold-time': 30})
                time.sleep(0.07)  # Allow key release before the next key/report.
            wait_for(marker, offset)
            return transcript[offset:]

        def wait_for_gradient():
            screenshot = temporary / (label + '.ppm')
            deadline = time.monotonic() + args.timeout
            while time.monotonic() < deadline:
                qmp('screendump', {'filename': str(screenshot)})
                pixels = screenshot.read_bytes().split(b'\n', 3)[3]
                if len({pixels[i:i+3] for i in range(0, len(pixels), 3)}) >= 128:
                    return
                time.sleep(0.1)
            raise AssertionError('No graphics gradient')

        try:
            assert 'QMP' in read_qmp()
            qmp('qmp_capabilities')
            qtest('writel 0xfd504068 0xb0')
            # QEMU models the GPIO level via GPSET0/GPCLR0, even for an
            # input. Boot with GPIO17 held high to check that it can rearm.
            if not disk:
                qtest('writel 0xfe20001c 0x20000')
            qmp('cont')
            wait_for(b'> ')
            assert b'ARM64 HHDM active; low addresses unmapped' in transcript
            assert b'ARM64 instruction and data caches enabled' in transcript
            if args.usb:
                assert b'Pi PCIe USB host ready' in transcript
                assert b'xHCI: command/event rings running (polling)' in transcript
            if disk:
                assert b'EMMC2 SD ready' in transcript
                assert b'Root cluster: 2' in transcript
                if args.usb:
                    assert b'USB: boot keyboard ready' in transcript
                    send_keys(['f', 's', 'ret'])
                    listing = send_keys(['l', 'x', 'backspace', 's', 'ret'])
                else:
                    send('fs')
                    listing = send('ls')
                assert b'BIN/' in listing and b'data/' in listing and b'dev/' in listing
                send('cd /data')
                assert b'BIN/' not in send('ls')
                send('exit', b'\r\n> ')
                send('fat')
                listing = send('ls')
                assert b'README' in listing and b'KERNEL8' in listing and b'BIN' in listing
                contents = send('cat README')
                assert b'CustomOS Raspberry Pi 4 ARM64' in contents
                assert b'Use fs for the VFS and fat for the boot volume.' in contents
                assert b'arm_64bit=1' in send('cat CONFIG')
                send('cd BIN')
                listing = send('ls')
                assert b'HELLO' in listing and b'C_HELLO' in listing
                success = b'ARM64 program exited: 0x00\r\n'
                assert b'hello from ELF file' in send('exec HELLO', success)
                send('exit', b'\r\n> ')
                for _ in range(3):
                    assert b'hello from ELF file' in send('HELLO', success)
                if args.usb:
                    result = send_keys([['shift', key] for key in 'hello'] + ['ret'], success)
                    assert b'hello from ELF file' in result
                # The graphics demo has no yield or input syscalls in its loop.
                # Launching another program while it runs requires timer preemption.
                offset = len(transcript)
                process.stdin.write(b'C_HELLO\r')
                process.stdin.flush()
                wait_for(b'ARM64 framebuffer mapped', offset)
                wait_for_gradient()
                assert b'hello from ELF file' in send('HELLO', success)
                wait_for_gradient()
                # Escape still finds the graphics process after HELLO has exited.
                if args.usb:
                    send_keys(['esc'], success)
                else:
                    send('\x1b', success)
                offset = len(transcript)
                process.stdin.write(b'PIXELS\r')
                process.stdin.flush()
                wait_for(b'Drawing /BIN/PIXELS.RAW', offset)
                wait_for_pixels(lambda filename: qmp('screendump', {'filename': filename}),
                                temporary / (label + '-pixels.ppm'),
                                ROOT / 'build/rpi/boot/BIN/PIXELS.RAW',
                                ROOT / 'build/rpi/pixels_image.h', args.timeout)
                send('\x1b', success)
                if label == 'probes':
                    for _ in range(2):
                        assert b'VFS syscall checks passed' in send('VFSPROBE', success)
                    result = send('PROBE', success)
                    assert b'ARM64 syscall/BSS/heap checks passed' in result
                    fault = b'ARM64 program exited: 0xFFFFFFFFFFFFFFFF\r\n'
                    for name in ('KERNEL', 'RO', 'NX', 'FREED', 'PRIV'):
                        result = send(name, fault)
                        assert b'ARM64 program fault ESR/PC/FAR:' in result, name
                        assert b'hello from ELF file' in send('HELLO', success)
                    for name in ('TRUNC', 'BADISA', 'BADSEG', 'BADENTRY'):
                        assert b'ERROR:' in send(name, b'\r\n> '), name
                        assert b'hello from ELF file' in send('HELLO', success)
                if args.usb:
                    qmp('device_del', {'id': 'keyboard'})
                    while not any(event.get('event') == 'DEVICE_DELETED' and
                                  event.get('data', {}).get('device') == 'keyboard'
                                  for event in qmp_events):
                        qmp_events.append(read_qmp())
                    # UART input remains live after USB keyboard/hub removal.
                    send('fs')
                    send('exit', b'\r\n> ')
            else:
                if args.usb:
                    assert b'USB: no supported boot keyboard found' in transcript
                assert b'No usable storage drive' in transcript
                assert b'No mounted filesystem' in send('fat', b'\r\n> ')
                qtest('writel 0xfe200028 0x20000')  # GPIO17 low.
                send('fs')
                listing = send('ls')
                assert b'BIN/' in listing and b'data/' in listing and b'dev/' in listing
                qtest('writel 0xfe20001c 0x20000')  # GPIO17 high.
                while True:
                    event = read_qmp()
                    if event.get('event') == 'SHUTDOWN':
                        assert event['data']['reason'] == 'guest-reset', event
                        break
                assert process.wait(timeout=5) == 0
                print('PASS: GPIO17 triggers a watchdog reset after the pin returns low', flush=True)
            suffix = ' and USB keyboard/TTY checks' if args.usb and disk else ''
            print(f'PASS: Pi {label} boot and UART/filesystem checks{suffix}' +
                  ('; concurrent ELF programs, graphics and exit' if disk else ''), flush=True)
        except Exception:
            print(transcript.decode(errors='replace'), flush=True)
            raise
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            os.close(qmp_input)
            os.close(qmp_output)
            os.close(qtest_input)
            os.close(qtest_output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--qemu', default=os.environ.get('QEMU_AARCH64', 'qemu-system-aarch64'))
    parser.add_argument('--kernel', type=Path, default=ROOT / 'build/rpi/boot/kernel8.img')
    parser.add_argument('--image', type=Path, default=ROOT / 'build/rpi/customos-rpi4.img')
    parser.add_argument('--sd-bus', default='/generic-sdhci/sd-bus',
                        help='EMMC2 bus in raspi4b (not its default SDHCI bus)')
    parser.add_argument('--timeout', type=float, default=30)
    parser.add_argument('--usb', action='store_true',
                        help='type real HID reports through PCIe xHCI, directly and through a hub')
    parser.add_argument('--program-probes', action='store_true',
                        help='also test EL0 faults, BSS, heap, invalid pointers and malformed ELFs')
    args = parser.parse_args()
    if not args.kernel.is_file() or not args.image.is_file():
        parser.error('Run bash build_rpi.sh first')
    with tempfile.TemporaryDirectory(prefix='customos-pi-', dir='/tmp') as directory:
        temporary = Path(directory)
        boot(args, temporary, args.image.resolve(), 'SDSC')
        # QEMU presents a 256 MiB card as byte-addressed SDSC and a 4 GiB card
        # as sector-addressed SDHC. Keep the same FAT partition for both.
        sdhc = temporary / 'sdhc.img'
        shutil.copyfile(args.image, sdhc)
        with sdhc.open('r+b') as stream:
            stream.truncate(4 * 1024**3)
        boot(args, temporary, sdhc, 'SDHC')
        boot(args, temporary, None, 'no-card')
        if args.program_probes:
            tree = temporary / 'boot'
            shutil.copytree(ROOT / 'build/rpi/boot', tree)
            names = ('PROBE', 'KERNEL', 'RO', 'NX', 'FREED', 'PRIV')
            for number, name in enumerate(names):
                subprocess.run([os.environ.get('CLANG', 'clang'), '--target=aarch64-none-elf',
                                '-mcpu=cortex-a72', '-mgeneral-regs-only', '-ffreestanding',
                                '-fno-builtin', '-fno-stack-protector', '-fno-pic', '-fno-pie',
                                '-nostdlib', '-static', '-fuse-ld=lld', '-O2', f'-DPROBE={number}',
                                '-Wl,-e,_start', '-Wl,-Ttext=0x400000', '-Wl,-z,max-page-size=4096',
                                str(ROOT / 'src/programs/crt0.S'), str(ROOT / 'tests/rpi_program_probe.c'),
                                '-o', str(tree / 'BIN' / (name + '.ELF'))], check=True)
            subprocess.run([os.environ.get('CLANG', 'clang'), '--target=aarch64-none-elf',
                            '-mcpu=cortex-a72', '-mgeneral-regs-only', '-ffreestanding',
                            '-fno-builtin', '-fno-stack-protector', '-fno-pic', '-fno-pie',
                            '-nostdlib', '-static', '-fuse-ld=lld', '-O2',
                            '-Wl,-e,_start', '-Wl,-Ttext=0x400000', '-Wl,-z,max-page-size=4096',
                            '-I', str(ROOT / 'build/rpi'),
                            str(ROOT / 'src/programs/crt0.S'), str(ROOT / 'tests/vfs_probe.c'),
                            '-o', str(tree / 'BIN/VFSPROBE.ELF')], check=True)
            directory = tree / 'BIN/Long directory'
            directory.mkdir()
            (directory / 'Long pixels fixture.dat').write_bytes(b'hello world!')
            original = (tree / 'BIN/HELLO.ELF').read_bytes()
            (tree / 'BIN/TRUNC.ELF').write_bytes(original[:20])
            invalid = bytearray(original)
            struct.pack_into('<H', invalid, 18, 62)
            (tree / 'BIN/BADISA.ELF').write_bytes(invalid)
            invalid = bytearray(original)
            phoff = struct.unpack_from('<Q', invalid, 32)[0]
            # First PT_LOAD is the ELF headers; place its file range beyond EOF.
            struct.pack_into('<Q', invalid, phoff + 56 + 8, len(invalid) + 4096)
            (tree / 'BIN/BADSEG.ELF').write_bytes(invalid)
            invalid = bytearray(original)
            struct.pack_into('<Q', invalid, 24, 0x7000000)
            (tree / 'BIN/BADENTRY.ELF').write_bytes(invalid)
            sys.path.insert(0, str(ROOT))
            from make_fat32_image import build_image
            probe_image = temporary / 'probes.img'
            build_image(tree, probe_image)
            boot(args, temporary, probe_image, 'probes')


if __name__ == '__main__':
    main()
