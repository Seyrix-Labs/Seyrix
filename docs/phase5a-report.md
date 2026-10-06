# Phase 5A engineering report

**Result: PASS.** Phase 5A was implemented without starting Phase 5B. The
production path now boots an independent static ELF64 module, loads it into an
isolated process, enters Ring 3, dispatches the native SYSCALL ABI, safely copies
user data, handles malformed user pointers, and exits through deferred teardown.

## Implementation

- The x86-64 architecture layer configures EFER.SCE, STAR, LSTAR, and FMASK. The
  SYSCALL entry saves user RSP without touching the user stack, switches through
  a deliberate swapgs record to current TSS.RSP0, captures the return state, and
  validates it before SYSRETQ or IRETQ. The kernel GS record is kept in step with
  TSS.RSP0. Phase 5A requires user GS_BASE=0 because TLS is deferred; user SIMD
  state is also deferred and user builds use `-mgeneral-regs-only`.
- ABI version 1 assigns syscall numbers 0/1/2 to exit/write_debug/getpid. The
  register ABI is RAX plus RDI, RSI, RDX, R10, R8, R9. Errors are negative native
  codes; unknown calls return `-NOSYS`. No Linux/POSIX compatibility is claimed.
- User-copy validates user bounds and overflow, consults the caller's page tables
  for every page, requires U/S and writable permission for copy-out, and copies
  through supervisor HHDM aliases. The debug syscall copies at most 256 bytes to
  a kernel buffer before logging.
- The static ELF64 loader accepts little-endian x86-64 ET_EXEC with PT_LOAD only
  and rejects malformed/dynamic/interpreter-dependent or unsupported mappings.
  It zeroes each new frame, copies file contents, preserves segment permissions,
  rejects W+X/overlap/out-of-range entries, and rolls back load-owned frames on
  failure. Limine supplies `build/hello.elf` as `/boot/hello.elf`; the executable
  is not linked into kernel `.rodata`.
- The app checks getpid (including the six-argument wrapper register shuffle),
  unknown syscall handling, kernel/unmapped/out-of-range/overflow pointers,
  mapped-to-unmapped and two-page buffers, zero and over-limit lengths, and BSS
  zeroing. The kernel self-test verifies copy-in/copy-out permissions including
  executable-page write rejection. ELF rejection tests cover malformed magic,
  class, endianness, machine, truncated headers/tables, dynamic/interpreter
  headers, `p_filesz > p_memsz`, W+X, address range, overlap, and invalid entry.

## Executed verification

`tests/Phase5A.ps1` completed successfully from a clean build. It ran the complete
Phase 0–4 regression scripts, then repeated Phase 5A acceptance at 64, 128, and
256 MiB. The wrapper rebuilt and restored the normal boot ISO at completion. The
final run used Windows PowerShell 5.1.19041.7725, Clang/LLD 22.1.3, xorriso
1.5.8.pl01, and QEMU 11.0.50 with BIOS/q35/TCG and one vCPU. The complete
wrapper also passed under PowerShell 7.6.5.

Representative final 128 MiB boot results:

| Check | Observed result |
| --- | ---: |
| Phase 4 ticks / user switches | 1626 / 346 |
| Phase 4 CR3 switches / gateway test transitions | 584 / 246 |
| Phase 4 contained user faults / user PIT interrupts | 10 / 856 |
| Phase 4 processes created, terminated, reaped | 134 / 134 / 134 |
| Phase 4 PMM baseline / final | 31891 / 31891 frames (`0x7c93`) |
| Phase 4 invariant failures | 0 |
| Phase 5A independent ELF load/run/exit/reap cycles | 20 |
| Phase 5A native syscall dispatches | 240 |
| Phase 5A diagnostic hello messages | 20 |
| Phase 5A contained user faults | 0 |
| Phase 5A PMM baseline / final | 31891 / 31891 frames (`0x7c93`) |

ELF inspection reported four non-W+X kernel LOAD segments and two non-W+X hello
LOAD segments with entry `0x400000`. The QEMU smoke test checked actual serial
results, final CPU state, CR0.WP, EFER.NXE, owned CR3, TSS selector, and Phase 0–5A
markers. The repeated process loop checks PMM equality after every cycle, not just
at the final print.

Evidence is saved under `build/verification/`: `phase5a-suite.log`,
`Phase5A-{64,128,256}-{serial,registers,qemu}.log`, and the nested Phase 0–4
suite logs. The latest normal kernel/ELF/ISO were rebuilt by the wrapper.

## Limits

Only BIOS/QEMU execution was verified; UEFI and physical-hardware execution were
not repeated in this phase. ELF loading is limited to the documented static
subset and boot module. User GS TLS, SIMD/FPU state, SMEP/SMAP, VFS, descriptors,
libc, shell, public exec, POSIX behavior, dynamic linking, and all Phase 5B work
remain deferred. The INT 128 gateway remains only for Phase 4 regression probes;
the native hello program uses SYSCALL. Phase 5B was **not started**.
