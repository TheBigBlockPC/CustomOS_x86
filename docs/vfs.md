# Virtual filesystem

Enter `fs` at the shell to browse the VFS. Its root contains read-only FAT32
`/BIN` and writable RAMFS directories `/data` and `/dev`. The RAMFS directories
are available even without block storage. Use `ls`, `cd`, `cat`, `exec`, and
`exit`. Enter `fat` from the main prompt to inspect the boot volume outside
`/BIN`.

Run `PIXELS` from the main prompt. The demo reads `/BIN/PIXELS.RAW` through
the file syscalls and fits the image to the display while preserving its
aspect ratio. The normal x86 and Pi builds use Pillow to decode a local
`image.jpg` at the repository root. The raw file contains one red, green,
and blue byte per pixel at the JPEG's original resolution, in row order.
If `image.jpg` is absent, the builds package a generated test pattern.

## File descriptors and syscalls

Each process allocates monotonically increasing descriptor IDs starting at
2. FD 0 is console output. FD 1 is reserved. Closing a descriptor or exiting
a process releases its reference. Removing a directory unlinks its entire
tree. An already-open file remains accessible to its descriptor holders
until the last one closes it.

The ABI is in `src/vfs_abi.h`. User programs can use the wrappers in
`src/programs/syscall.h`.

| Syscall | Arguments | Result |
| --- | --- | --- |
| `SYS_OPEN` | Path pointer, unused | Descriptor or `UINT64_MAX` |
| `SYS_CLOSE` | FD, unused | 0 on success, 1 for an invalid FD |
| `SYS_READ` | FD, pointer to offset, buffer, and size | Read status |
| `SYS_FILE_WRITE` | FD, pointer to offset, buffer, and size | Write status |
| `SYS_CREATE` | Directory FD, pointer to name, flags, and initial size | 0 on success, `UINT64_MAX` otherwise |
| `SYS_REMOVE` | Directory FD, pointer to a name request | Remove status |
| `SYS_GET_SIZE` | FD, pointer to a size result | 0 on success, 1 for an invalid FD, 3 for invalid memory |

The file write operation on FD 0 uses the existing console output path and
returns a write status. The original `SYS_WRITE` keeps its byte-count result.
A successful read transfers the full requested range. A read past EOF returns
`VFS_READ_SIZE`. RAMFS writes can extend a file and zero-fill gaps. RAMFS files
are limited to 32 MiB each. Directory sizes are immediate child counts.

The kernel VFS API returns borrowed nodes from lookup, creation, and directory
iteration. A directory owns one reference for each linked child. Persistent
callers such as descriptor tables retain their own references.
