# Read-only file layer

`vfs.c` owns path validation, the root mount interface and open handles.
`initramfs.c` implements SXR1 validation and filesystem operations without
Limine dependencies. `fs_test.c` exercises production parser rejection,
pool exhaustion, descriptor isolation and exact recovery.
See `docs/vfs.md` and `docs/initramfs.md` for ownership and fixed limits.
