# Phase 5B engineering report

Executed 2026-10-05 on Windows under PowerShell 5.1.19041.7725. Phase 5B
acceptance passed. Phase 5C was **not started**. The uncommitted Phase 5A
repository state was preserved as the development baseline; no existing
regression test was weakened or removed.

## Architecture and delivery

The generic VFS owns central bounded path validation, the root mount interface
and 64 reusable open instances. Filesystem lookup/read-at callbacks operate on
immutable vnodes; archive parsing and metadata live exclusively in the
initramfs driver. No VFS or descriptor source depends on Limine. Each open
instance owns a separate offset. Each process owns 32 descriptor slots, with
0–2 reserved and empty and 3–31 usable. Deferred process reap closes all slots
before destroying the process. Mount, nodes and reserved backing bytes are
intentionally permanent; transient open handles are reclaimed without a heap,
PMM allocations or reference counts.

The SXR1 archive uses an 8-byte little-endian header and 152-byte records,
bounded NUL-terminated absolute paths, explicit directories, type/size/data
offset fields and contiguous data. Invalid metadata fails before mount
publication. Duplicate paths are rejected. The final image is 23,097 bytes
and contains seven records: three directories, two independently linked ELF
executables and two text files. Hello is 8,904 bytes; filetest is 13,072 bytes.

ABI version 1 adds stable numbers 3=open, 4=close, 5=read, 6=seek. Read-only
flags zero are accepted; other flags return ROFS. Paths allow at most 127 ASCII
bytes plus NUL. Absolute paths are required; empty/relative paths, dot/dot-dot
components, repeated/trailing separators, backslashes, spaces and non-ASCII
bytes are rejected. SEEK_SET/CUR/END use signed offsets and constrain results
to [0,file size]. Read validates the entire requested user destination before
delivery, stages bytes in a bounded kernel buffer and advances only delivered
bytes. Zero-length read checks the descriptor but ignores its buffer.

Boot mounts the validated Limine initramfs at `/`, opens `/bin/hello` through
VFS, and loads it through `elf_load_file`. This adapter and the memory-based
Phase 5A fixture adapter share one validator/mapping implementation. ELF
headers and segment bytes use generic offset reads; no archive-specific ELF
path exists. All original ELF negative fixtures remain. The bounded header
buffer admits at most 128 program headers; process mappings retain their
128-page limit. After hello's original 20 runs and exact 240-syscall check,
the same loader runs `/bin/filetest` 20 times through production SYSCALL/SYSRET.

See [VFS contracts](vfs.md), [archive layout](initramfs.md),
[native syscall ABI](syscalls.md), [ELF loader](userspace-elf.md) and
[process ownership](processes.md).

## Actual verification

Command:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tests/Phase5B.ps1
```

The wrapper completed with exit code 0 after deleting the build tree. It ran
the complete Phase5A → Phase4 → Phase3 → Phase2 → Phase1 chain, all strict
builds, kernel/hello ELF inspections, fault/panic/negative controls, PMM
exhaustion, extended timer and unrouted IRQ tests, and every existing
64/128/256 MiB matrix. It then rebuilt, inspected the archive and both
packaged executables, and ran the dedicated Phase 5B matrix. Its `finally`
rebuilt the normal kernel, user executables, initramfs and BIOS boot ISO.

| RAM MiB | PMM baseline | PMM final | Hello runs/calls | Filetest runs/calls | Remaining handles | New user faults | Invariant failures |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 64 | 15,526 | 15,526 | 20 / 240 | 20 / 7,920 | 0 | 0 | 0 |
| 128 | 31,877 | 31,877 | 20 / 240 | 20 / 7,920 | 0 | 0 | 0 |
| 256 | 64,579 | 64,579 | 20 / 240 | 20 / 7,920 | 0 | 0 | 0 |

PMM equality and zero handles are asserted inside the kernel after **every**
filetest reap, then independently checked in the wrapper's saved evidence.
Each filetest performs 100 open/read/close repetitions (2,000 per boot), then
fills all 29 usable slots, checks exhaustion, closes/reuses slot 7, and exits
with 29 descriptors deliberately still open (580 automatically reclaimed
descriptors over 20 cycles). A separate kernel test fills all 64 global handles,
checks pool exhaustion, closes them all and tests two-process descriptor
isolation and termination recovery. The representative 128 MiB Phase 4
regression still reports 134 processes created/terminated/reaped and zero
invariant failures; its PMM baseline and final both equal 31,877.

The userspace application compares the entire release payload against
`Seyrix Phase 5B\n`, prints it, seeks to zero and compares the second read.
It reads and checks every byte of `Read-only native file I/O works.\n` in
three-byte chunks and checks repeated EOF. The wrapper requires exactly 20
actual release outputs and 20 completed assertion messages. Archive inspection
compares both packaged ELF byte arrays against freshly built outputs and
verifies their static non-W+X LOAD segments and executable entries. Acceptance
therefore depends on content, return values, ownership counts and PMM counts,
not diagnostic markers alone.

Adversarial production-path assertions cover root/directory/missing/empty
paths; relative/dot/dot-dot/repeated/trailing separators; overlong and
unterminated paths; a regular-file prefix; rejected flags; invalid descriptors,
fd==limit, double close, read after close, slot reuse/exhaustion and independent
open offsets; zero/larger-than-file/small/EOF reads; valid cross-page delivery,
mapped-to-unmapped destinations, executable/nonwritable and kernel pointers,
overflow ranges/lengths and unchanged positions after rejected buffers;
SET/CUR/END, negative results including INT64_MIN, addition overflow and
unsupported whence. Invalid input returns native errors without a kernel panic
or an additional user fault.

Twenty synthetic malformed archive fixtures execute the real driver validator:
magic/header and record/data truncation, overflowing size, traversal, unsupported
type, overlapping/out-of-bounds offsets, duplicate path, missing termination,
reserved/padding bytes, relative/root paths, invalid counts, directory data,
trailing separator and missing parent. They fail closed without mounting or
allocating handles. Existing ELF/security/page-permission tests remain intact.

Evidence resides in `build/verification/phase5b-suite.log`,
`phase5a-suite.log`, `phase1-suite.log`, `phase2-suite.log`, and
`Phase5B-{64,128,256}-{serial,registers,qemu}.log`, alongside the original
normal/fault/timer/Phase5A matrices. QEMU register checks retain CPL0 idle,
owned CR3, CR0.WP, EFER.NXE, TSS/IDT and interrupt-state verification.
The independent framebuffer layout regression passed all 66 cases and glyph
coverage. BIOS/QEMU is the tested boot path; physical hardware and UEFI are
not claimed by this acceptance.

Supplementary `tests/Framebuffer.ps1` passed displayed-framebuffer and no-VGA
serial-fallback boots, including all normal regression checks. Then
`tests/NoSerialFramebuffer.ps1` passed with COM1 removed: its final screenshot
matched the verified serial boot byte-for-byte. Both completed with exit code
0 against the normal image. Evidence includes `framebuffer-serial.log`,
`no-framebuffer-serial.log`, `framebuffer.ppm`, `no-serial-framebuffer.ppm` and
the saved no-COM1 QEMU command/log. The final image remains normal; artifact
sizes and SHA-256 hashes are saved in `build/verification/phase5b-artifacts.json`.

## File inventory relative to the supplied baseline

Created (15 files):

- `kernel/include/seyrix/vfs.h`, `initramfs.h`, `fd.h`.
- `kernel/fs/vfs.c`, `initramfs.c`, `fs_test.c`.
- `kernel/process/fd.c`, `kernel/syscall/file_syscalls.c`.
- `userland/apps/filetest/main.c`.
- `scripts/New-Initramfs.ps1`.
- `tests/Inspect-Initramfs.ps1`, `tests/Phase5B.ps1`.
- `docs/vfs.md`, `docs/initramfs.md`, `docs/phase5b-report.md`.

Modified (20 files):

- `kernel/arch/x86_64/boot.c`, `kernel/core/main.c`.
- `kernel/include/seyrix/abi.h`, `boot.h`, `elf.h`, `process.h`.
- `kernel/process/process.c`, `kernel/process/elf.c`.
- `kernel/syscall/syscall.c`, `kernel/syscall/README.md`, `kernel/fs/README.md`.
- `scripts/Build.ps1`, `scripts/New-Image.ps1`.
- `README.md`, `docs/architecture.md`, `docs/processes.md`, `docs/roadmap.md`,
  `docs/syscalls.md`, `docs/userspace-elf.md`, `docs/verification.md`.

Other pre-existing dirty Phase 5A files were preserved. Build outputs include
`seyrix-kernel.elf`, `hello.elf`, `filetest.elf`, `initramfs.sxr` and `seyrix.iso`.
Build removes prior deliverables before compiling; a failure cannot silently
reuse those outputs. Packaging fails for missing required executables. The
kernel remains freestanding C17/x86-64 assembly with strict warnings and the
Windows-native PowerShell toolchain; no new hosted kernel/runtime dependency
or forbidden build platform was introduced.

## Known limits and stop boundary

One permanent root mount, one read-only driver, 32 archive entries, 64 global
handles, 29 usable descriptors per process, 127-byte absolute ASCII paths,
128 ELF program headers and 128 owned process pages. Kernel VFS callers must
be serialized; current boot loading has no concurrent VFS clients and syscall
bodies are non-preemptible on the single CPU. No writable storage, block
drivers, file writes, fstat, cwd/chdir, stdin/stdout/stderr, pipes, TTY, shell,
libc, public exec/fork, credentials, networking, dynamic linking, GUI or SMP
was added. There is no POSIX compatibility claim. Phase 5C was **not started**.
