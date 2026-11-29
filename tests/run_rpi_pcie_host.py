#!/usr/bin/env python3
"""Test the Pi PCIe setup with MMIO/time mocks; no ARM instructions are executed."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / 'src/platform/rpi/pcie.c').read_text()
first = source.index('static uint32_t host_read(')
last = source.index('static void host_update(', first)
source = source[:first] + source[last:]
with tempfile.TemporaryDirectory(prefix='customos-pcie-') as directory:
    temporary = Path(directory)
    (temporary / 'rpi_pcie_model.inc').write_text(source)
    binary = temporary / 'rpi-pcie-host'
    subprocess.run(['clang', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-DPLATFORM_RPI', '-D__aarch64__',
                    '-I', str(temporary), '-I', str(ROOT / 'src/platform/rpi'),
                    '-I', str(ROOT / 'src'), str(ROOT / 'tests/rpi_pcie_host.c'),
                    '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True,
                   env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
