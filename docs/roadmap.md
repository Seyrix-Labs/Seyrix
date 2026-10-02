# Development roadmap

Phase 0 — implemented: independent freestanding C17 kernel, Limine entry, serial,
panic, halt, Windows build scripts, real QEMU smoke tests, architecture documents.
Scheduler, syscall, filesystem, drivers and userland remain scaffolding.

Phase 1 — implemented and verified in BIOS/QEMU: GDT/TSS/IDT, exception reports,
validated/copied Limine map, physical frame allocation, owned four-level paging,
NX/WP permissions and guarded kernel/IST stacks. Windows PowerShell 5.1 normal,
fault and memory tests pass; see verification.md. No scheduling, GUI or userland.

Phase 2 — implemented: controller-backed hardware IRQs, PIC bootstrap routing,
PIT timer, monotonic time API, synchronization and ownership. See verification.md.

Phase 3 — planned, not started: single-CPU kernel threads and a basic scheduler,
guarded per-thread stacks, context switching, timer preemption and sleep/wakeup.
Verify register/state preservation, lifecycle and idle transitions first.

Phase 4 — planned: ring 3, validated ELF loading, minimal syscalls, user-copy and
process lifecycle. Test isolation and invalid syscall arguments.

Phase 5 — planned: VFS, descriptors, simple storage, libc and shell, native tools.

Phase 6 — planned: POSIX semantics, dynamic loading, IPC/signals, sockets,
expanded device/input/audio support and software ports.

Phase 7 — planned: graphics/windowing, desktop, package management/repositories.

Phase 8 — planned: evidence-driven Wine feasibility and user-space port.

Each phase needs separate acceptance criteria and explicit scope approval.
Ordering may change with evidence; these are goals, not delivery promises.
