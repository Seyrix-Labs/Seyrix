# Phase 8G IPC audit

Status: original pre-implementation audit retained; resolved implementation and verified acceptance are documented in phase8g-design.md and phase8g-final-acceptance.md.

## Reused infrastructure

- `struct process` is a fixed-table process record. `process_create` allocates a
  fresh page-table root; PIDs increase monotonically and are not reused until
  the counter would overflow. `process_reap` waits for termination, zero thread
  members, zero I/O references, and an inactive address space before reclaiming
  mappings, descriptors and the address space.
- `process_terminate` is the common exit/fault cleanup path. Existing owned
  resources register cleanup there (`graphics_cleanup`, `tty_cancel`); new
  process-owned endpoints must be closed there, including deferred teardown
  after outstanding I/O references drain.
- `usercopy_from` and `usercopy_to` validate the entire user span and every
  mapped page with the owning process CR3, enforce user/write permissions, and
  copy with interrupts disabled. IPC must copy to bounded kernel storage before
  queue publication and must copy out only after a complete receive slot has
  been selected. Do not retain user pointers while blocked.
- Syscalls use the versioned `SEYRIX_ABI_VERSION` table and x86-64 SYSCALL
  register frame. `syscall_dispatch` chooses handlers by number. Existing
  syscall arguments are raw registers; pointer validation is the handler's
  responsibility.
- `arch_syscall_block` suspends with interrupts disabled through
  `thread_block_locked`, then restores the active user GS state. Graphics uses
  a waiter ID and rechecks its condition around the atomic block. Its IRQ path
  uses `thread_wake_event`, whose bounded round-robin request must remain intact.
- VFS descriptors are per-process (`fds[]`) and cleaned by `fd_cleanup` during
  reap. They are not a suitable IPC transport: file nodes and descriptor
  semantics do not express endpoint peer lifetime or message boundaries.

## Missing guarantees / design constraints

- There is no IPC endpoint table, per-process IPC handle table, capability
  transfer, peer lifecycle notification, or IPC cleanup hook.
- PID is a process-lifetime identifier, not an authorization capability.
  A design that accepts a PID and lets that alone open an endpoint fails the
  requested permission model.
- Handles must be validated against both their owning process and a
  non-repeating generation/capability value. Reusing a small array index alone
  would permit stale-handle attacks. Any opaque token generation must fail
  closed on exhaustion.
- A bounded static endpoint/queue pool is a suitable first implementation and
  makes resource exhaustion predictable. Define endpoint count, queue depth,
  payload cap, and total static memory before coding. Avoid heap-backed growth.
- Single-vCPU interrupt exclusion currently serializes process, scheduler and
  usercopy state. It is not an SMP synchronization design. Never hold a spinlock
  while blocking; update queue predicates and waiter IDs atomically with IF
  clear, release locks before sleeping, and always recheck predicates.
- Existing cancellation marks threads terminated and relies on reap after the
  syscall unwinds. IPC waits need explicit cancellation wakeups and must avoid
  dereferencing process records after teardown.
- Native applications are independently linked, loaded from VFS, and receive
  bounded argv. The build/initramfs scripts currently enumerate the Phase 8F
  app set explicitly; adding IPC apps requires a distinct build and packaging
  path and must not link them into the kernel.

## Audit conclusion

The kernel has reusable bounded process ownership, usercopy, syscall dispatch,
atomic blocking/wakeup, and deterministic process reaping. It does not yet have
the capability-establishment mechanism needed to safely authorize communication
between independently launched applications. The implementation must first
specify how a server explicitly publishes a one-time connection capability to
a client; PID knowledge alone cannot be used. No Phase 8G behavior is claimed
implemented or verified by this audit.

## Implementation resolution (2026-10-12)

The original audit above is retained as the starting-point evidence. Its
one-time listener/bearer-token suggestion was superseded by explicit endpoint
side movement at spawn. The resolved [design](phase8g-design.md) uses private
owner tables, no public endpoint lookup, an additive syscall without startup
stack changes, bounded queues/waiters, and immediate capability revocation even
when outstanding I/O defers address-space teardown. Production host and native
QEMU evidence is recorded in the report and final acceptance; the original audit
itself remains a record of the pre-implementation state.
