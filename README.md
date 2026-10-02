# Calyx

Calyx is an independent operating-system project for x86-64. Phase 0 contains
a freestanding C17 kernel, architecture-specific Assembly, a Limine boot path,
and Windows-native PowerShell build and QEMU smoke-test scripts.

**Implemented:** COM1 serial initialization/output, boot protocol revision check,
minimal panic, and interrupt-disabled CPU halt. There is no user space yet.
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
.\scripts\Run-Qemu.ps1 # Ctrl+C to stop
```

See [build instructions](docs/build.md), [architecture](docs/architecture.md),
[roadmap](docs/roadmap.md), and [executed verification](docs/verification.md).
Phase 0 is the current boundary; later phases require explicit approval.

## Layout

```text
kernel/
  arch/x86_64/       Limine entry, I/O, UART, CPU Assembly, linker script
  core/             Architecture-independent boot message and panic
  include/calyx/    Internal interfaces
  include/third_party/  Pinned Limine protocol header
  memory/ interrupts/ scheduler/ syscall/ fs/ drivers/  Scaffolding
libc/               Scaffolding
userland/shell/ services/ apps/  Scaffolding
desktop/ ports/     Scaffolding
tools/              Boot configuration; downloaded Limine is ignored
scripts/            Windows-native build workflow
tests/              ELF inspection and real QEMU boot smoke test
docs/               Architecture, conventions, plans, verification
```

UART implementation stays under `arch/x86_64`: its current implementation uses
x86 port I/O and the PC COM1 address. `drivers/` is reserved for later device
drivers. `.S` is assembled by Clang, so NASM and CMake are not required in Phase 0.
