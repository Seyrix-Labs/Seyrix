# Read-only file layer

`vfs.c` owns path validation, the root mount interface and open handles.
`initramfs.c` implements SXR1 validation and filesystem operations without
Limine dependencies. `fs_test.c` exercises production parser rejection,
pool exhaustion, descriptor isolation and exact recovery.
See `docs/vfs.md` and `docs/initramfs.md` for ownership and fixed limits.

Phase7B adds `fat32.c`, a bounded ASCII 8.3 read-only block-backed driver, and
`io.c`, the serialized worker adapter for sleeping disk operations from native
syscalls. Explicit mounting replaces `/` and keeps initramfs at `/initramfs`.
See `docs/phase7b-report.md` for validation, lifecycle, path semantics and tests.
