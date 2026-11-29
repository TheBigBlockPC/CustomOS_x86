#!/usr/bin/env python3
"""Exercise the generic storage manager with missing and failing controllers."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='customos-storage-') as directory:
    for defines in ([], ['-DDISABLE_NVME']):
        binary = str(Path(directory) / 'storage-host')
        subprocess.run(['clang', '-O2', '-Wall', '-Wextra', '-Werror', *defines,
                        str(ROOT / 'tests/block_storage_host.c'), '-o', binary], check=True)
        subprocess.run([binary], check=True)
