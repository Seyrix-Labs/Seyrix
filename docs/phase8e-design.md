# Phase 8E native application design

Date: 2026-10-11. Scope: freestanding native applications on the existing
single-vCPU x86-64 kernel. The prior loader, VFS, process table, scheduler,
syscall gateway, guarded stacks and owned-frame cleanup remain authoritative.
See the [native application development guide](native-application-development.md).

## ELF contract

Only little-endian ELF64 x86-64 ET_EXEC with System V OSABI 0, ABI version 0,
ELF version 1, zero header flags/padding, 64-byte ELF header and 56-byte program
headers is supported. Images are at most 16 MiB and have 1–128 program headers;
the program-header table starts at or after the ELF header. ET_DYN/PIE and ET_REL,
interpreters, dynamic sections described by PT_DYNAMIC, TLS and unknown program
header types are rejected. Only PT_LOAD, PT_NULL, PT_NOTE and PT_PHDR are accepted;
PHDR must describe the actual header table. No relocations are applied.
Section headers/debug tables are not used for loading. Build flags suppress
FP/SIMD, TLS, hosted startup and dynamic runtime dependencies.

Every header's file extent and address addition is checked before any user-frame
allocation. LOAD requires nonzero memory size, filesz <= memsz, readable flags,
no unknown permission bits, W^X and power-of-two/congruent alignment when >1.
Page-rounded segment extents must be disjoint, inside `[0x400000,0x80000000)`
and outside the complete eight-slot stack arena `[0x70000000,0x70080000)`.
Existing leaves and total owned-frame capacity are preflighted. Entry must fall
inside file-backed executable bytes, excluding BSS. Each fresh frame is zeroed,
its segment bytes copied via supervisor HHDM, then installed with final U/S,
RW and NX flags. RX, R/NX and RW/NX are supported; execute-only is unsupported.

VFS reads exactly the validated ELF header, full program-header table and all
file-backed LOAD bytes. Unused section/debug/trailing data is not mapped or
interpreted. This is a bounded streaming loader, not a 16 MiB kernel buffer.
Short/error reads or mapping/allocation failures unwind only new owned pages;
private empty table pruning is inherited from Phase 8D. Spawn additionally reaps
the failed private root/process, ensuring exact lifecycle recovery. Writable
filesystem contents are not snapshotted: no concurrent-write consistency claim
or hot deployment feature is made.

## Startup and arguments

Spawn syscall 11 now takes `(path, argc, argv)` in RDI/RSI/RDX. Legacy `spawn(path)`
sets argc=0 and argv=0; these remain valid and produce main(0, argv-with-null).
`spawn_args` accepts up to 16 pointers and 1,024 aggregate string bytes including
all NUL terminators. Kernel copies pointer words and strings from the parent
using existing validated usercopy before opening a file or creating a process.
Bad pointers return -FAULT; count/byte overflow returns -2BIG. No environment,
quoting, escaping or implicit argv[0] synthesis is provided by the syscall.
The shell includes the typed command as argv[0].

The scheduler allocates its existing guarded one-page RW/NX stack.
`process_startup` validates the copied vector again and writes through that
child's supervisor alias. It places strings at the top of the page and a
16-byte-aligned initial RSP below them:

| Address | Contents |
| --- | --- |
| RSP | 64-bit argc |
| RSP+8 | argv[0] pointer (when argc > 0) |
| RSP+8+8*argc | NULL argv terminator |
| above vector/padding | NUL-terminated argument strings |

All string pointers name the child's writable user stack; no parent or kernel
pointer is exported. Maximum metadata plus strings is 1,168 bytes before at
most 15 bytes of alignment padding. Remaining space serves a small runtime;
there is no stack growth and larger call frames can fault. `_start` clears RBP
and DF, loads argc into RDI and argv into RSI, aligns RSP, calls main, then exit.
The SysV C calling convention applies to native runtime functions.

Parent PID and user-thread creation are published together with IF clear;
a child cannot run and exit before its wait ownership is assigned. ELF VFS
reads may block using existing worker pins. A pending parent cancellation
prevents new child execution after the reads unwind. Exit/wait/fault status,
descriptor ownership, CR3 isolation, TSS and deferred reap remain unchanged.

## Filesystem and shell policy

Builtins take precedence. Absolute executable paths are used directly;
other command names resolve only to `/bin/name`. The shell passes whitespace
tokens (maximum 16, 255-byte line), waits for the child, displays nonzero status
and resumes. No current-directory or PATH search is implemented. Launch errors
include their signed error code alongside the existing unavailable message.

A filesystem may provide an `executable(node)` policy. Initramfs denies its
`/test/` subtree, giving an explicit read-only/no-execute fixture area. Other
initramfs regular files retain the prior readable-file policy. FAT32/SXFS have
no executable mode metadata and retain readable regular-file execution policy.
This is not Unix ownership/mode-bit support. Policy refusal returns -ACCESS;
directory, missing-file, read failure and invalid ELF errors remain distinct.
Storage write/format/mount gates are unchanged. Launch never formats or writes
the filesystem. SXFS launch testing is optional and is not required for this
read-only milestone.

## Build and verification

`Build-App.ps1` independently compiles the existing reusable libc, syscall
assembly and CRT with a supplied C source, links the existing fixed-address
linker script and calls `Validate-App.ps1` before publishing its ELF. Temporary
objects stay beneath the fixed build workspace and are removed only after the
resolved path check. Existing kernel builds retain their safety guards.
`New-Image.ps1 -Phase8E` explicitly adds nativehello, invalid-ELF and denied
fixtures; ordinary images retain their existing 13-entry archive.

`Phase8EHost.ps1` links production ELF/startup C with bounded Windows-native mock
PMM/VMM/VFS seams; it proves validation and byte initialization, not hardware
isolation. `Phase8EQemu.ps1` supplies real Ring 3/syscall/VFS/shell/lifecycle proof
at 64/128/256 MiB. `Phase8E.ps1` preserves earlier evidence, retains application,
ISO/kernel/archive, source hashes and logs, runs both, then invokes Phase8D's
configured complete regression chain. Finally it restores an ordinary ISO.
No GUI, networking, Wine, managed runtime, SMP or Phase8F work is included.
