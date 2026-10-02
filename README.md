# Calyx

Calyx is an independent operating-system project for x86-64. Phases 0 and 1 contain
a freestanding C17 kernel, architecture-specific Assembly, a Limine boot path,
and Windows-native PowerShell build and QEMU smoke-test scripts.

**Implemented:** COM1 diagnostics, panic and interrupt-disabled halt; verified
GDT/TSS/IDT, exception diagnostics, validated Limine memory information, usable-only
4 KiB physical frame allocation, Calyx-owned four-level paging with map/unmap/query,
NX/write protection, and guarded kernel/IST stacks. No userspace, scheduler or
enabled maskable hardware interrupts yet.
**Scaffolding:** directories for future kernel subsystems and native userland.
**Planned:** protected processes, POSIX compatibility, desktop, packages, and a
user-space Wine port. None of those are implemented.

From PowerShell in this directory:

```powershell
.\scripts\Fetch-Limine.ps1
.\scripts\Validate-Tools.ps1
.\scripts\Configure.ps1
.\scripts\Build.ps1
.\tests\Inspect-Elf.ps1
.\scripts\New-Image.ps1
.\tests\Smoke.ps1
.\tests\Phase1.ps1 # Clean build and full verification; restores normal ISO
.\scripts\Run-Qemu.ps1 # Ctrl+C to stop
```

See [build instructions](docs/build.md), [architecture](docs/architecture.md),
[roadmap](docs/roadmap.md), and [executed verification](docs/verification.md).
Phase 1 is the current boundary. Phase 2 has not begun.

## Layout

```text
kernel/
  arch/x86_64/       Limine, UART, GDT/TSS/IDT, stubs, paging, linker script
  core/             Generic initialization, panic, logging, memory helpers
  include/calyx/    Internal interfaces
  include/third_party/  Pinned Limine protocol header
  memory/           Physical frame allocator and mapping self-tests
  interrupts/       Exception diagnostics
  scheduler/ syscall/ fs/ drivers/  Scaffolding
libc/               Scaffolding
userland/shell/ services/ apps/  Scaffolding
desktop/ ports/     Scaffolding
tools/              Boot configuration; downloaded Limine is ignored
scripts/            Windows-native build workflow
tests/              ELF inspection, QEMU smoke, full Phase 1 verification
docs/               Architecture, conventions, plans, verification
```

UART implementation stays under `arch/x86_64`: its current implementation uses
x86 port I/O and the PC COM1 address. `drivers/` is reserved for later device
drivers. `.S` is assembled by Clang, so NASM and CMake are not required.

Normal boot runs small memory sanity tests and halts. Fault images are explicit
build options; `Memory` also tests exhaustion and recovery. See
[memory ownership and limitations](docs/memory.md) and
[executed results and reproduction commands](docs/verification.md).
