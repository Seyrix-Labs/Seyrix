# Read-only Seyrix initramfs

SXR1 is a custom little-endian archive. It uses no compression, padding between
records, symlinks, permissions, checksums, or third-party parser. The kernel
requires a validated reserved Limine module range before giving the image to
the independent filesystem driver.

| Offset | Field |
| --- | --- |
| 0 | u32 magic `0x31525853` (bytes `SXR1`) |
| 4 | u32 entry count, 1–32 |
| 8 | Entry records, exactly 152 bytes each |

| Record offset | Field |
| --- | --- |
| 0 | 128-byte absolute path; NUL terminated, remaining bytes zero |
| 128 | u64 absolute data offset within image |
| 136 | u64 data size, at most INT64_MAX |
| 144 | u32 type: 0 regular, 1 directory |
| 148 | u32 reserved, must be zero |

Data starts immediately after the last record and follows record order with
no gaps or overlap. Every offset equals the previous end, including empty
directories. Directory size must be zero. The last data end must equal image
size. Bounded subtraction verifies extents before addition or dereference.
Duplicate paths, unsupported types, root records, unlisted parents, invalid
paths, nonzero padding/reserved fields and malformed ranges fail closed.
The root directory is supplied by the driver rather than archive metadata.
Validation completes before any vnode or root mount is published.

`scripts/Build.ps1` rebuilds hello and filetest independently, then invokes
`scripts/New-Initramfs.ps1`. Seven records contain `/bin`, `/etc`, `/test`,
`/bin/hello`, `/bin/filetest`, `/etc/seyrix-release`, and `/test/readme.txt`.
The text payloads are ASCII with LF endings:

```text
Seyrix Phase 5B
Read-only native file I/O works.
```

`New-Image.ps1` packages `build/initramfs.sxr` in `/boot/initramfs.sxr`.
Limine's required internal module request loads it; no dedicated hello module
is used. The kernel mounts it at `/`, opens `/bin/hello` through VFS and passes
that generic handle to the ELF loader. It subsequently does the same for
`/bin/filetest`. Loader and file syscalls have no Limine dependency.

The module bytes deliberately remain resident in reserved module memory.
Node and mount metadata are static; only open instances have transient
ownership. No archive bytes are copied into a heap. Process PMM baselines
exclude this intentional permanent reservation. No writable filesystem,
block storage, archive extraction, or userspace mount API is introduced.

`tests/Inspect-Initramfs.ps1` reopens the produced image, validates all records,
compares packaged executables byte-for-byte against current outputs and checks
text contents and ELF permissions. Kernel tests mutate independent synthetic
archives and exercise the production parser's rejection paths.
