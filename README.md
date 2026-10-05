# Seyrix

Seyrix is an independent operating-system project for x86-64. Phases 0 through 4 contain
a freestanding C17 kernel, architecture-specific Assembly, a Limine boot path,
and Windows-native PowerShell build and QEMU smoke-test scripts.

**Implemented:** COM1 diagnostics, panic and interrupt-disabled halt; verified
GDT/TSS/IDT, exception diagnostics, validated Limine memory information, usable-only
4 KiB physical frame allocation, Seyrix-owned four-level paging with map/unmap/query,
NX/write protection, guarded kernel/IST stacks, controller-backed IRQ ownership,
PIC routing, a periodic PIT clock, interrupt-safe spinlocks and a timer-woken idle
thread; round-robin kernel threads, guarded stacks, cooperative switching, PIT
preemption, block/wake and deferred stack reclamation; isolated Ring 3 processes,
user/kernel stacks, a temporary test gateway and contained user faults. No SMP.
**Scaffolding:** directories for future kernel subsystems and native userland.
**Planned:** production syscalls, ELF loading, POSIX compatibility, desktop, packages, and a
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
.\tests\Phase2.ps1 # Includes Phase 0/1 regressions and extended timer tests
.\tests\Phase3.ps1 # Scheduler stress plus complete Phase 0-2 regressions
.\tests\Phase4.ps1 # Userspace/isolation stress and complete Phase 0-3 suite
.\scripts\Run-Qemu.ps1 # Ctrl+C to stop
```

See [build instructions](docs/build.md), [architecture](docs/architecture.md),
[roadmap](docs/roadmap.md), and [executed verification](docs/verification.md).
Phase 4 is the current boundary. See [process design](docs/processes.md) and
[Phase 4 report](docs/phase4-report.md).

## Layout

```text
kernel/
  arch/x86_64/       Limine, UART, GDT/TSS/IDT, stubs, paging, linker script
  core/             Generic initialization, panic, logging, memory helpers
  include/seyrix/    Internal interfaces
  include/third_party/  Pinned Limine protocol header
  memory/           Physical frame allocator and mapping self-tests
  interrupts/       Exception diagnostics, IRQ ownership/dispatch and tests
  scheduler/        Kernel threads, round robin and scheduler verification
  process/           Processes, ownership and userspace verification
  syscall/ fs/ drivers/  Scaffolding
libc/               Scaffolding
userland/shell/ services/ apps/  Scaffolding
desktop/ ports/     Scaffolding
tools/              Boot configuration; downloaded Limine is ignored
scripts/            Windows-native build workflow
tests/              ELF inspection, QEMU smoke, Phase 1/2/3/4 verification
docs/               Architecture, conventions, plans, verification
```

UART implementation stays under `arch/x86_64`: its current implementation uses
x86 port I/O and the PC COM1 address. `drivers/` is reserved for later device
drivers. `.S` is assembled by Clang, so NASM and CMake are not required.

Normal boot runs memory/IRQ/timer and scheduler sanity/stress tests, enables interrupts after all
foundations are ready and enters `STI; HLT` idle. The 8259 PIC backend is isolated
behind a controller interface; the PIT provides approximately 100 Hz ticks.
See [interrupt and timer contracts](docs/interrupts.md). Fault images are explicit
build options; `Memory` also tests exhaustion and recovery. See
[memory ownership and limitations](docs/memory.md) and
[executed results and reproduction commands](docs/verification.md).
