# Architecture and decisions

Status: the Phase 0 kernel is implemented; all other components below are plans.

Calyx owns its kernel implementation. Limine supplies only the initial loader
and boot handoff; no existing kernel, hosted runtime, Windows API, Linux, Cosmos,
or WSL forms any part of the kernel. Development tools may be installed anywhere
on Windows; their install directory does not become a target dependency.

The planned design is a modular monolithic kernel. Memory management, scheduling,
syscalls, VFS, IPC, and core device drivers will execute in ring 0, with explicit
internal interfaces. This avoids introducing a distributed kernel protocol before
there is evidence that it is needed. Services, shell, desktop, applications, libc,
and compatibility layers will execute in protected user space.

`kernel/arch/x86_64` owns CPU instructions, boot protocol integration, link layout,
and early PC UART access. Core code uses `calyx/arch.h` and cannot directly issue
port I/O. The serial interface is deliberately an early-boot interface, not a
general console framework. There are no allocations, interrupts, locks, or device
registries in Phase 0. The directory split anticipates ownership without adding
empty implementations or claiming interfaces are stable.

Decisions:

- C17 and ELF64 System V AMD64 calling convention, explicit cross target.
- Higher-half kernel linked at `0xffffffff80000000`; KASLR disabled for bring-up.
- Distinct page-aligned RX, R, and RW load segments; boot requests remain writable
  because Limine updates the revision tag. No W+X load segment.
- Clang integrated assembler for a small `.S` file; inline Assembly confined to
  port I/O and CPU pause. NASM may be introduced when there is a concrete need.
- Limine v10.0.0 binary commit pinned, base revision 3. Protocol and host binaries
  are third-party boot components, not kernel foundations.
- Direct PowerShell compilation: no CMake dependency for five source files.
- BIOS CD boot is the tested baseline. The ISO includes EFI boot assets; UEFI
  and hardware support require separate verification.
- Serial mandatory, framebuffer deferred to avoid fonts and graphics code.

No public ABI is frozen. Later changes need explicit versioning and decisions,
particularly before distributing native applications.
