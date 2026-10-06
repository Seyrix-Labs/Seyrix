# Development roadmap

Phase 0 — implemented: independent freestanding C17 kernel, Limine entry, serial,
panic, halt, Windows build scripts, real QEMU smoke tests, architecture documents.
Syscall, filesystem, drivers and userland remain scaffolding.

Phase 1 — implemented and verified in BIOS/QEMU: GDT/TSS/IDT, exception reports,
validated/copied Limine map, physical frame allocation, owned four-level paging,
NX/WP permissions and guarded kernel/IST stacks. Windows PowerShell 5.1 normal,
fault and memory tests pass; see verification.md. No GUI or userland.

Phase 2 — implemented: controller-backed hardware IRQs, PIC bootstrap routing,
PIT timer, monotonic time API, synchronization and ownership. See verification.md.

Phase 3 — implemented: single-CPU round-robin kernel threads, guarded stacks,
cooperative context switching, PIT preemption, explicit blocking/waking and deferred
reaping. See scheduler.md and phase3-report.md for verification and limits.

Phase 4 — implemented: isolated Ring 3 processes, private address spaces, guarded
user stacks, a temporary INT 128 test gateway, PIT userspace preemption, contained
faults and deferred process recovery. See processes.md and phase4-report.md.

Phase 5A — implemented: versioned Seyrix native syscall table (`exit`,
`write_debug`, `getpid`), checked user-copy, static ELF64 ET_EXEC loading from a
Limine module, and an independently built hello app. See `syscalls.md`,
`userspace-elf.md`, and `phase5a-report.md`.

Phase 5B — implemented: read-only root initramfs, generic VFS, process-local
descriptors, native open/close/read/seek, VFS ELF loading and exact lifecycle
recovery. See phase5b-report.md.

Phase 5C — implemented: one framebuffer TTY, PS/2 IRQ input, canonical stdin, stdout/stderr, minimal libc/CRT, directory enumeration, native shell and spawn/wait. See phase5c-report.md for measured verification. Writable storage and cwd remain deferred.

Phase 6A — USB keyboard implementation and automated verification delivered:
PCI discovery, xHCI DMA/rings/INTx, USB2 root-device enumeration, HID Boot
keyboard and shared TTY input. Physical hardware acceptance remains pending.
See phase6a-report.md. USB mouse and mass storage are explicitly deferred.

Broader Phase 6 — planned: POSIX semantics, dynamic loading, IPC/signals, sockets,
expanded device/input/audio support and software ports.

Phase 7 — planned: graphics/windowing, desktop, package management/repositories.

Phase 8 — planned: evidence-driven Wine feasibility and user-space port.

Each phase needs separate acceptance criteria and explicit scope approval.
Ordering may change with evidence; these are goals, not delivery promises.

Phase 5C adds the first interactive native userspace: one framebuffer-backed TTY,
IRQ-driven legacy keyboard, reserved stdio, write, opendir/readdir, spawn/wait,
minimal libc/CRT and /bin/sh. Broader Phase 6 remains deferred; only the separately
authorized Phase6A USB keyboard scope is being implemented.

Phase6B — in progress. Phase6B.1 delivers real-boot ACPI mapping/validation and BSP
LAPIC/IOAPIC/vector foundations. Phase6B.2 adds generic PCI config/ECAM and MSI/MSI-X allocation, with acceptance status in phase6b2-report.md. Modern PCI INTx routing remains Phase6B.3; broader xHCI portability and hubs remain deferred.
See phase6b1-report.md and phase6b-report.md for verification and stop boundaries.


