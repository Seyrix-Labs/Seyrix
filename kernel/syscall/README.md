# Native syscall dispatch

`syscall.c` retains production entry invariants and version 1 dispatch.
`file_syscalls.c` copies bounded paths, resolves process-local descriptors,
validates user destination ranges and performs read-only VFS operations.
See `docs/syscalls.md` for the native ABI; no POSIX compatibility is claimed.
