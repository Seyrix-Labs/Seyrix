# Native application development

Seyrix applications use freestanding C17/x86-64 assembly and its native ABI.
Windows PowerShell, the configured Windows Clang and LLD are sufficient; no
WSL, Linux runtime, glibc, C# or dynamic linker is required.

From the repository root:

```powershell
./scripts/Build-App.ps1 -Source ./userland/apps/nativehello/main.c
# Or compile your single translation unit to a chosen output:
./scripts/Build-App.ps1 -Source C:/apps/example.c -Output C:/apps/example.elf
```

The reusable runtime is `userland/libc`, `userland/lib/syscall.S` and
`userland/crt/start.S`; declarations live in `userland/libc/include/seyrix/libc.h`.
The existing full build also produces reusable `build/libseyrix.o`.
The linker script is `userland/linker.ld`: fixed entry `_start` at 0x400000,
page-separated RX text/rodata and RW/NX data/BSS, with two LOAD segments.
Build-App regenerates runtime objects so no previous kernel build is needed.
It validates the linked ELF before copying it to the requested output; a failed
invocation leaves any previous published output unchanged and reports failure.

```c
#include <seyrix/libc.h>
int main(int argc, char **argv) {
    (void)puts("Hello from my Seyrix application");
    for (int i = 0; i < argc; ++i) { (void)puts(argv[i]); }
    return 0;
}
```

`_start` reads the native startup vector, calls main using SysV registers and
calls exit with its return value. `argv[argc]` is NULL. argc may be zero for a
legacy path-only spawn; do not unconditionally dereference argv[0]. Up to 16
arguments and 1,024 bytes including terminators are supported. Strings and the
pointer vector belong to the child's guarded one-page stack. Keep local arrays
and call depth small; there is no automatic stack growth.

Runtime functions include exit/getpid, open/close/read/write/seek, basic console
output (print/puts/putchar/print_integer), string/memory helpers, spawn/spawn_args
and wait. The Aero C++ runtime supplies its own `new`/`delete` allocator: a
16 KiB coalescing heap for small allocations plus tracked reclaimable regions
through syscall 25 for larger allocations. Native processes remain capped at
1,536 owned pages and 32 mapped regions; region allocation is private to the
calling process and frees require the exact allocation base. The generic C
runtime still does not provide hosted `malloc`, `printf`, errno, environment,
constructors, TLS or FP/SIMD support. `read` returns a byte count or zero at
EOF; write returns bytes written; other wrappers return signed results directly. Negative values are
Seyrix errors, not a hosted OS errno. Standard descriptors are 0 stdin, 1 stdout
and 2 stderr for native console processes. `open` is read-only; `open_write`
still obeys filesystem and physical storage authorization.

The syscall instruction uses RAX for number/result and RDI, RSI, RDX, R10, R8,
R9 for six arguments. RCX/R11 are clobbered. Constants are defined in
`kernel/include/seyrix/abi.h`. Important calls are exit=0, getpid=2, open=3,
close=4, read=5, seek=6, write=7, spawn=11 and wait=12. Spawn takes path, argc,
argv and returns PID; `spawn(path)` explicitly passes zero arguments. Wait
returns the child's signed exit status, or a negative CHILD error when it is
not an unreaped owned child. Existing unrecoverable user faults report 134.

To run the supplied independent example in the read-only acceptance image:

```powershell
./scripts/Build.ps1
./scripts/Build-App.ps1 -Source ./userland/apps/nativehello/main.c
./scripts/New-Image.ps1 -Phase8E
./scripts/Run-Qemu.ps1
```

In the native shell:

```text
nativehello alpha beta
/bin/nativehello status
nativehello fault
```

These print arguments, return status 23, and deliberately fault respectively.
Builtins have priority; bare names use `/bin/`, absolute paths are used directly.
The shell supports whitespace tokenization only and waits before prompting.
Read-only initramfs `/test/` is denied for execution; readable regular files
elsewhere are candidates. FAT32/SXFS have no executable mode bits and permit
readable regular candidates. Invalid ELF returns -8, missing file -2, denied
execution -13, bad argument pointer -14 and oversized argument vector -7.

App source changes need no kernel source edits and the app-only build never
relinks the kernel. Deployment remains an explicit image-packaging step: the
current initramfs embeds the ELF, so recreate the initramfs/ISO after app changes.
Its module is separate from kernel text; the kernel ELF need not be recompiled
when unchanged. There is no tested installer or hot deployment. For additional
apps, explicitly add their ELF to the initramfs packaging list; kernel source
does not need changing. This phase's fixture switch packages nativehello only.

Only static ELF64 ET_EXEC is supported, with at most 128 headers, 16 MiB file,
4 MiB owned-page budget including stack and private user addresses below 2 GiB.
The app validator reserves one frame for the initial stack. PT_LOAD pages must
not overlap or be W+X. PIE, dynamic linking/interpreters, TLS and unknown program
header types are rejected. See [design](phase8e-design.md) for exact constraints.

```powershell
./tests/Phase8E.ps1                 # complete configured acceptance/regressions
./tests/Phase8E.ps1 -SkipRegression # app matrix only; not full acceptance
```

Evidence is retained under `build/verification/phase8e`. Acceptance is restricted
to single-vCPU q35/TCG QEMU; no physical hardware or writable deployment is claimed.

Phase 8G's independent `ipcserver` and `ipcclient` examples use this same app-only
compiler/linker pipeline. `New-Image.ps1 -Phase8G` explicitly packages their ELFs
plus a malformed-ELF negative fixture. Kernel text never embeds either app.
See [native IPC API](native-ipc-api.md) for parent-to-child capability inheritance.

Phase 9A introduced `aerocomp`, `aero-one`, and `aero-two` through the same
native pipeline. Phase 9B adds dragging, resizing, stacking, focus, window
controls, and a capability-negotiated client resize message. The compositor
and app protocol are described in [Aero compositor](aero-compositor.md).
`scripts/Build-Phase9A.ps1` continues to build the demo and update the canonical
`build/seyrix.iso`; normal boot remains the existing shell.
`tests/Phase9B.ps1` runs host regressions and the BIOS/UEFI QEMU acceptance
matrix.
