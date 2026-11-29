#!/usr/bin/env python3
"""Run x86 ELF programs through the real filesystem, loader and scheduler.

Reuse the USB suite's isolated UEFI/QMP harness; never change production images.
"""
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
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
                                 ('HELLO', 'hello from ELF file')]:
                offset = len(machine.text())
                machine.keys([('shift', True)])
                for key in name.lower():
                    machine.qmp('send-key', {'keys': [{'type': 'qcode', 'data': key}], 'hold-time': 30})
                    time.sleep(0.08)
                machine.keys([('shift', False)])
                machine.qmp('send-key', {'keys': [{'type': 'qcode', 'data': 'ret'}], 'hold-time': 30})
                machine.wait(marker, offset, timeout=15)
            print('PASS: x86 shared ELF loader, BSS, heap reuse/free, SYS_EXIT and next launch')
        finally:
            machine.close()


if __name__ == '__main__':
    main()
