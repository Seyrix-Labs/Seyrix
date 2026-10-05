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

Phase 5 — planned: VFS, descriptors, simple storage, libc and shell, native tools.

Phase 6 — planned: POSIX semantics, dynamic loading, IPC/signals, sockets,
expanded device/input/audio support and software ports.

Phase 7 — planned: graphics/windowing, desktop, package management/repositories.

Phase 8 — planned: evidence-driven Wine feasibility and user-space port.

Each phase needs separate acceptance criteria and explicit scope approval.
Ordering may change with evidence; these are goals, not delivery promises.
