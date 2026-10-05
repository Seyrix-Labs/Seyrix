# Architecture and decisions

Status: Phases 0–2 boot, CPU/memory and interrupt/timer foundations are implemented.
Scheduling, processes, syscalls and compatibility layers remain plans.

Seyrix owns its kernel implementation. Limine supplies only the initial loader
and boot handoff; no existing kernel, hosted runtime, Windows API, Linux, Cosmos,
or WSL forms any part of the kernel. Development tools may be installed anywhere
on Windows; their install directory does not become a target dependency.

The planned design is a modular monolithic kernel. Memory management, scheduling,
syscalls, VFS, IPC, and core device drivers will execute in ring 0, with explicit
internal interfaces. This avoids introducing a distributed kernel protocol before
there is evidence that it is needed. Services, shell, desktop, applications, libc,
and compatibility layers will execute in protected user space.

`kernel/arch/x86_64` owns CPU instructions, boot protocol integration, link layout,
and early PC UART access. Core code uses `seyrix/arch.h` and cannot directly issue
port I/O. The serial interface is deliberately an early-boot interface, not a
general console framework. Hardware descriptor layouts, exception entry stubs
and page-table formats also live under `arch/x86_64`. `interrupts/exceptions.c`
owns serial fault reports; `memory/pmm.c` owns frame allocation; `core/main.c`
orders initialization through subsystem interfaces. No device registry exists.

Decisions:

- C17 and ELF64 System V AMD64 calling convention, explicit cross target.
- Higher-half kernel linked at `0xffffffff80000000`; KASLR disabled for bring-up.
- Distinct page-aligned RX, R, and RW load segments; boot requests remain writable
  because Limine updates the revision tag. No W+X load segment.
- Clang integrated assembler for CPU helpers and exception stubs. Privileged
  instructions live under `arch/x86_64`; generic boot code contains explicit
  Assembly fault-injection test hooks only.
- Limine v10.0.0 binary commit pinned, base revision 3. Protocol and host binaries
  are third-party boot components, not kernel foundations.
- Direct PowerShell compilation with explicit sources and strict warnings.
- BIOS CD boot is the tested baseline. The ISO includes EFI boot assets; UEFI
  and hardware support require separate verification.
- Serial mandatory, framebuffer deferred to avoid fonts and graphics code.
- Code/data selectors 0x08/0x10, future user slots 0x18/0x20, TSS selector 0x28.
  The IDT contains 256 present ring-0 interrupt gates.
- Stubs save 15 GPRs and the long-mode CPU frame, clear DF, align the C call
  stack and normalize error codes. CPU error-code vectors: 8, 10–14, 17, 21,
  29, 30. Other vectors receive synthetic zero. Exceptions halt; routed IRQs return.
- Double fault, NMI and machine check have separate guarded IST stacks.
  Maskable interrupts stay disabled until owned paging, IRQ routing and the PIT
  clock are ready. PIC is isolated behind a controller interface; IRQ dispatch
  owns callback lifetime and EOI. See `interrupts.md` for contracts and limitations.
- Owned four-level supervisor paging, 4 KiB leaves, NX required, CR0.WP enabled.
  See `memory.md` for ownership, reservations and stack layout.

No public ABI is frozen. Later changes need explicit versioning and decisions,
particularly before distributing native applications.
