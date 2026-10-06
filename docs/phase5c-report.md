# Phase 5C engineering report

PASS: tests/Phase5C.ps1 completed end to end under Windows PowerShell 5.1 on 2026-10-05. Its final rebuild restored the normal interactive ISO. The complete Phase0-5B regression chain and all interactive matrix/COM1-absent checks passed. No Phase 6 work was started.

## Implementation

The normal image boots a separate static Ring 3 /bin/sh. Keyboard IRQ1 feeds a
128-byte drop-newest FIFO; a permanent kernel worker performs canonical editing
and echo outside IRQ context. One framebuffer TTY provides reserved fd 0/1/2,
with no VFS pool slots or userspace kernel pointers. Small stdin reads preserve
line suffixes. Enter wakes a genuinely BLOCKED reader; idle HLT and concurrent
Ring 3 PIT progress are verified. Process termination clears reader ownership.
The existing validated framebuffer/font/pixel implementation supplies bounded
cells, carriage return, newline, erase, scrolling and screen clearing.

A reusable relocatable ELF libseyrix.o provides allocation-free string/memory,
signed syscall wrappers and simple stdout helpers. _start aligns the guarded
stack, calls main(void), then exit(return_code). hello and sh use this interface;
filetest uses the common CRT while retaining its lower-level assertions.
The original hello ABI probe is preserved as /bin/abihello and retains all
Phase5A checks and the exact 240-call lifecycle expectation.

Additive native syscall numbers are write=7, tty_clear=8, opendir=9, readdir=10,
spawn=11, wait=12. Numbers 0–6 retain behavior. Directory entries have a checked
144-byte public layout with 128-byte name, size, type and zero reserved field;
positions belong to each open handle. Ordinary open retains ISDIR behavior.
Spawn uses VFS/ELF validation and private process mappings/stacks. Numeric parent
ownership retains a child's status until wait; wait blocks atomically and reaps
threads before mappings/address space. Fault status is 128 + vector. Parent death
orphans children and clears wait ownership. No pointers to reaped children persist.
The architecture layer owns GS transitions across suspended syscall frames.

## Files created

- kernel/include/seyrix/{tty,keyboard}.h
- kernel/drivers/{tty,keyboard,ps2_keyboard}.c
- kernel/syscall/{tty_syscalls,process_syscalls}.c
- userland/libc/include/seyrix/libc.h; userland/libc/{string,stdio,syscalls}.c
- userland/crt/start.S
- userland/apps/{sh,abihello,ttytest,ttyfault,ttyprogress}/main.c
- tests/{Interactive,Phase5C}.ps1
- docs/{tty,keyboard,libc,shell,phase5c-report}.md

## Files modified for this phase

- kernel/core/main.c; kernel/arch/x86_64/syscall.c
- kernel/include/seyrix/{abi,framebuffer,process,scheduler,syscall,vfs}.h
- kernel/drivers/framebuffer.c; kernel/scheduler/scheduler.c
- kernel/process/process.c; kernel/fs/{vfs,initramfs}.c
- kernel/syscall/{syscall,file_syscalls}.c
- userland/apps/{hello,filetest}/main.c; userland/linker.ld
- scripts/{Build,New-Initramfs,Run-Qemu}.ps1
- tests/{Phase1,Phase2,Phase5A,Phase5B,Framebuffer,Inspect-Initramfs}.ps1
- README.md; docs/{architecture,build,processes,roadmap,syscalls,verification,vfs,userspace-elf}.md

The worktree already contained uncommitted Phase5A/5B files on entry. Those were
preserved and developed in place; this file inventory describes Phase5C edits,
not all differences from repository HEAD.

## Automated acceptance method

Interactive.ps1 boots the ordinary ISO with loopback QMP. HMP sendkey supplies
real PS/2 press/release transitions, including Enter, Backspace and Shift. No
shell-memory or TTY-queue text injection is used for interactive acceptance.
Framebuffer PPM pixels prove the greeting/prompt and clear behavior. A separate
COM1-absent run proves visible hello stdout and clear without serial hardware.
The queue's synthetic fill/drain assertions are supplemental kernel tests only.

The keyboard session covers help, root listing, release contents, info, pwd,
echo, hello, filetest, unknown/empty commands, repeated whitespace, shifted
letters, path punctuation, digits, empty backspace, 255-character valid input,
256-character rejection, too many arguments, screen clear and shell exit.
Native ttytest checks stdout/stderr, fd direction/close errors, invalid fds,
kernel/unmapped/cross-page/mapped-to-unmapped buffers, zero/excessive write sizes,
ROFS, directory type/EOF/destination errors and independent enumeration positions.
It checks invalid/missing/directory/malformed executable paths, invalid/reaped
wait PIDs, normal/fault child exits, process exhaustion and 30 additional launch
cycles. A CPU-bound Ring 3 child progresses while its parent's stdin is blocked.
Actual program output multiplicity, resource counts and scheduler state are
validated, in addition to source-line assertions.

## Known limitations

One TTY and one waiting reader; no foreground ownership or virtual terminals.
Input arriving while a completed line is unread is discarded. A 255-character
edit limit and 16 shell arguments are fixed; there is no quoting or expansion.
The backend targets translated legacy PS/2 with a basic US layout; physical
keyboard/hardware qualification was not performed. No USB keyboard is supported.
Children receive no argc/argv/environment; only synchronous foreground launch
is offered. Files remain read-only. Diagnostic ELF probes remain in /bin.
/etc/seyrix-release deliberately preserves the Phase5B regression fixture.
The minimal libc is neither ISO C nor POSIX and has no allocator or printf.
The library is a relocatable ELF aggregation because the existing native tool
bundle has Clang/LLD but no llvm-ar; no extra tool/runtime was introduced.
All Phase6 features remain deferred.

## Executed verification and measured results (2026-10-05)

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/Phase5C.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File tests/FramebufferLayout.ps1
```

Both commands returned exit code 0. The complete wrapper ran a clean strict build, every Phase0-5B regression, ELF/initramfs inspection, 64/128/256 MiB interactive tests and the COM1-absent framebuffer test. FramebufferLayout passed 66 cases and complete banner glyph coverage. All build/test scripts also parsed in Windows PowerShell 5.1.

| RAM MiB | PMM baseline frames | PMM final frames | Keyboard IRQs | Timer ticks | Stdin blocks | Blocked ticks | User IRQs during stdin wait |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 64 | 15484 | 15484 | 1713 | 3421 | 42 | 3389 | 16 |
| 128 | 31835 | 31835 | 1713 | 3451 | 42 | 3416 | 16 |
| 256 | 64537 | 64537 | 1713 | 3421 | 42 | 3387 | 16 |

Every interactive run measured 68 processes created, terminated and reaped; 66 successful waits; 62 actual hello outputs; 10 concurrent children at process exhaustion; zero open VFS handles; zero occupied process slots; and exactly three permanent kernel threads (bootstrap, idle, keyboard worker). One deliberate child #UD was contained, producing wait status 134 while the parent survived. Hardware input dropped zero bytes. Queue overflow assertions separately verified one deliberate drop. No invariant panic occurred. QMP register captures proved CPL0 idle HLT while the shell waited.

| Regression stage | Result |
|---|---|
| Phase0/1 clean build, ELF, normal RAM matrix, faults/guards/WP/NX, malformed boot, OOM, panic, missing compiler, mismatched-smoke rejection | PASS |
| Phase2 IRQ/controller ownership, extended PIT/EOI, unrouted-vector rejection, restoration matrix | PASS |
| Phase3 cooperative/preemptive scheduling, block/wake, guarded stack integrity, idle, lifecycle recovery | PASS |
| Phase4 CPL3 isolation, user faults, register/preemption integrity, 100 process cycles, PMM recovery | PASS |
| Phase5A original ABI/usercopy probe, exact 240 syscall count, ELF negatives, 20 lifecycle cycles | PASS at 64/128/256 MiB |
| Phase5B archive negatives, VFS/fd isolation and exhaustion, file contents, pointer/seek errors, 20 filetest cycles and exact recovery | PASS at 64/128/256 MiB |
| Phase5C real keyboard, framebuffer, shell, libc/CRT, native negative tests, spawn/wait, concurrent progress and recovery | PASS at 64/128/256 MiB |
| Phase5C COM1 absent: greeting, hello stdout and clear checked in framebuffer pixels | PASS |

Evidence: build/verification/phase*-suite.log, Phase5A/Phase5B RAM serial/register/QEMU logs, build/phase5c-*-serial.log, idle-register captures and framebuffer PPM files. Machine-readable counts and restored artifact sizes/SHA256 hashes are in build/verification/phase5c-counts.json and phase5c-artifacts.json.

The normal ISO was rebuilt after acceptance with no regression flag; all library/CRT/application objects and ELF outputs were freshly compiled/linked. No tests were weakened. Phase 6 was NOT started.
