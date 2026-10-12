# Phase 8E executable audit

Audited 2026-10-11 before implementation, against the dirty working tree.
Phase 8D audit, design, report and acceptance were read first.

The existing loader in `kernel/process/elf.c` supports static ELF64 little-endian
x86-64 ET_EXEC, at most 128 program headers, private user pages, zero-filled
BSS, RX/RW/NX permissions, W^X, entry validation and owned-frame rollback.
It reads headers and segment bytes through `vfs_read_at`, rather than copying
the whole file. PT_INTERP and unrecognized types (including DYNAMIC/TLS) fail.
Page collisions fail in VMM, but overlap preflight only covers byte extents.
Non-load header extents, OSABI and header flags need stricter validation.

`Build.ps1` already compiles independent user ELF files with Clang/LLD and
freestanding libc/startup. `New-Initramfs.ps1` packages them into a read-only
SXR1 module; they are not linked into kernel text. Kernel proof programs are
separate embedded assembly fixtures. Ordinary shell and regression native apps
are loaded through VFS; read-only FAT32 and isolated SXFS share this interface.

`native_syscall` opens a path, creates a private process, loads ELF, closes the
executable and creates a user thread. Failure terminates/reaps the child.
Scheduler creates a guarded one-page RW/NX stack, uses private CR3/TSS.RSP0 and
enters Ring 3 through the existing assembly gateway. Startup currently calls
`main(void)` with no arguments. Parent PID is published after thread creation,
which needs atomic publication. Wait retains the child until its parent consumes
the signed exit status; faults terminate with existing fault status and cleanup.
Descriptors and blocked worker references retain Phase 8D ownership semantics.

Shell builtins already take precedence; other names resolve to `/bin/name`,
absolute paths are used directly, and spawn/wait returns control to the shell.
Arguments are parsed but discarded. Spawn ABI currently takes only a path.
The build pipeline lacks an app-only entry point and post-link strict validation.

VFS has no Unix mode bits, identities or executable permission field. All regular
readable files are launch candidates; filesystem read/write restrictions remain
authoritative. A denied executable policy must be explicit rather than claiming
Unix permission checks exist. No full POSIX, PIE, dynamic linking, TLS, FP/SIMD,
stack growth, hot deployment or physical write authorization is provided.
