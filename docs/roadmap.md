# Development roadmap

Phase 0 — implemented: independent freestanding C17 kernel, Limine entry, serial,
panic, halt, Windows build scripts, real QEMU smoke tests, architecture documents.
Scaffold directories have no implemented subsystem behavior.

Phase 1 — recommended, requires approval: single-CPU fault diagnostics and owned
memory foundation. Add GDT/TSS/IDT and exception reporting; request/copy the Limine
memory map; implement a physical page allocator; establish owned four-level page
tables and a guarded kernel stack. Verify fault reporting and allocator invariants
in QEMU. Keep serial as the diagnostic channel. No scheduling, GUI or userland.

Phase 2 — planned: timer/interrupt routing, kernel synchronization and single-CPU
threads with a basic scheduler. Verify context switching and blocking/wakeup.

Phase 3 — planned: ring 3, validated ELF loading, minimal syscalls, user-copy and
process lifecycle. Test isolation and invalid syscall arguments.

Phase 4 — planned: VFS, descriptors, simple storage, libc and shell, native tools.

Phase 5 — planned: POSIX semantics, dynamic loading, IPC/signals, sockets,
expanded device/input/audio support and software ports.

Phase 6 — planned: graphics/windowing, desktop, package management/repositories.

Phase 7 — planned: evidence-driven Wine feasibility and user-space port.

Each phase needs separate acceptance criteria and explicit scope approval.
Ordering may change with evidence; these are goals, not delivery promises.
