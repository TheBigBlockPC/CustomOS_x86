#!/usr/bin/env python3
"""Run x86 ELF programs through the real filesystem, loader and scheduler.

Reuse the USB suite's isolated UEFI/QMP harness; never change production images.
"""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
from pixels_display import wait_for_pixels

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('usb_test', ROOT / 'src/drivers/usb/test_keyboard.py')
harness = importlib.util.module_from_spec(spec)
spec.loader.exec_module(harness)

PROBE = r'''
#include "programs/syscall.h"
static volatile unsigned char bss[8193];
int main(void) {
    for (unsigned i=0; i<sizeof(bss); i++) if (bss[i]) return 1;
    if (sys_add(19,23) != 42) return 2;
    for (unsigned i=0; i<32; i++) {
        unsigned char* a=sys_alloc(7);
        unsigned char* b=sys_alloc(8191);
        a[0]=11; b[8190]=22;
        sys_free(a);
        unsigned char* c=sys_alloc(4096);
        if (a!=c || c[0] || b[8190]!=22) return 3;
        sys_free(c); sys_free(b); sys_free(a);
    }
    sys_write("shared ELF probe passed\n",23);
    return 0;
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='customos-elf-', dir='/tmp') as directory:
        temporary = Path(directory)
        host = temporary / 'vfs-host'
        subprocess.run(['clang', '-DBUILD_KERNEL', '-ffreestanding', '-fno-builtin',
                        '-fsanitize=address,undefined', '-g', '-o', str(host),
                        *[str(ROOT / 'src' / source) for source in
                          ('vfs.c', 'file_descriptors.c', 'dynamic_list.c', 'util.c')],
                        str(ROOT / 'tests/vfs_host.c')], check=True)
        subprocess.run([str(host)], check=True,
                       env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
        disk = harness.build(temporary)
        binary_dir = temporary / 'test_env/BIN'
        binary_dir.mkdir(exist_ok=True)
        probe = temporary / 'program.c'
        probe.write_text(PROBE)
        flags = ['clang', '--target=x86_64-unknown-linux-gnu', '-ffreestanding',
                 '-fno-stack-protector', '-fno-pic', '-fno-pie', '-mno-red-zone',
                 '-nostdlib', '-static', '-fuse-ld=lld', '-Wl,-e,_start', '-Wl,-Ttext=0x400000']
        subprocess.run([*flags, str(ROOT / 'src/programs/hello_world.S'),
                        '-o', str(binary_dir / 'HELLO.ELF')], check=True)
        subprocess.run([*flags, '-I', str(ROOT / 'src'), str(ROOT / 'src/programs/crt0.S'),
                        str(probe), '-o', str(binary_dir / 'PROBE.ELF')], check=True)
        subprocess.run([sys.executable, str(ROOT / 'src/programs/make_pixels.py'),
                        str(binary_dir / 'PIXELS.RAW'), str(temporary / 'pixels_image.h')], check=True)
        subprocess.run([*flags, '-I', str(temporary), str(ROOT / 'src/programs/crt0.S'),
                        str(ROOT / 'tests/vfs_probe.c'),
                        '-o', str(binary_dir / 'VFSPROBE.ELF')], check=True)
        (binary_dir / 'PIXELS.elf').unlink(missing_ok=True)
        subprocess.run([*flags, '-I', str(temporary), str(ROOT / 'src/programs/crt0.S'),
                        str(ROOT / 'src/programs/pixels.c'),
                        '-o', str(binary_dir / 'PIXELS.ELF')], check=True)
        directory = binary_dir / 'Long directory'
        directory.mkdir()
        (directory / 'Long pixels fixture.dat').write_bytes(b'hello world!')
        # FAT names are case-insensitive; replace the harness's copied HELLO.elf.
        for name in ('HELLO.elf', 'PROBE.elf'):
            (binary_dir / name).unlink(missing_ok=True)
        sys.path.insert(0, str(ROOT))
        from make_fat32_image import build_image
        build_image(temporary / 'test_env', disk)
        machine = harness.Machine(temporary, disk, 'elf',
                                  ['qemu-xhci,id=xhci', 'usb-kbd,bus=xhci.0'])
        try:
            for name, marker in [('HELLO', 'hello from ELF file'),
                                 ('PROBE', 'shared ELF probe passed'),
                                 ('VFSPROBE', 'VFS syscall checks passed'),
                                 ('VFSPROBE', 'VFS syscall checks passed'),
                                 ('PIXELS', 'Drawing /BIN/PIXELS.RAW'),
                                 ('HELLO', 'hello from ELF file')]:
                offset = len(machine.text())
                machine.keys([('shift', True)])
                for key in name.lower():
                    machine.qmp('send-key', {'keys': [{'type': 'qcode', 'data': key}], 'hold-time': 30})
                    time.sleep(0.08)
                machine.keys([('shift', False)])
                machine.qmp('send-key', {'keys': [{'type': 'qcode', 'data': 'ret'}], 'hold-time': 30})
                machine.wait(marker, offset, timeout=30)
                if name == 'PIXELS':
                    wait_for_pixels(lambda filename: machine.qmp('screendump', {'filename': filename}),
                                    temporary / 'pixels.ppm', binary_dir / 'PIXELS.RAW',
                                    temporary / 'pixels_image.h', 10)
            print('PASS: x86 shared ELF loader, BSS, heap reuse/free, SYS_EXIT, VFS syscalls and repeated launches')
        finally:
            machine.close()


if __name__ == '__main__':
    main()
