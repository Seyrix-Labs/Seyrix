# Phase 8G IPC design

Status: COMPLETE within the verified single-vCPU q35/TCG QEMU scope. Bootstrap, transport and final acceptance are verified; see phase8g-final-acceptance.md.

## Capability bootstrap and ABI

A process explicitly creates a connected pair, initially owning both sides.
`spawn_ipc(path, argc, argv, handle)` moves exactly one owned side into a newly
created child. The old parent handle is revoked. The child obtains the handle
through `ipc_inherited()`; ordinary `spawn` and `spawn_args` inherit nothing.
There is no global endpoint namespace, endpoint-open operation, PID grant,
listener registry, publicly addressable endpoint ID, or bearer token resolver.
Even disclosure of the exact live handle value cannot authorize another process.

Authorization requires membership in the caller's private handle table plus a
matching endpoint-side token and owner. Tokens are non-reused generation values,
not secrets; exhaustion at the positive signed 64-bit boundary fails closed.
Internal endpoint pool indices never appear in the user ABI. Moving a capability
also wakes and invalidates any old owner's blocked operations on that handle.

The existing argv/startup stack and ABI version 1 are retained. New additive
syscalls 23 (IPC operations) and 24 (explicit IPC spawn) extend the table to 25
entries; graphics remains syscall 22. No previously implemented call changes.
The ELF loader and bounded argument-copy path remain shared with ordinary spawn.

Spawn validates ownership before loading and again under IF exclusion. All
fallible loading/startup/thread allocation occurs before transfer. With IF clear,
a successful thread creation is followed by transfer and parent relationship
publication before the child can run. A failed spawn preserves the parent's
handle and destroys the failed child. The fresh child has an empty handle table,
so the final move requires no allocation. Parent cancellation during filesystem
I/O revokes IPC immediately, and the final ownership recheck refuses inheritance.

## Bounded transport

16 endpoints, two FIFO directions per endpoint, eight messages per direction,
256 payload bytes, and eight handles per process. Messages are fixed 272-byte
records (version/type/length/reserved plus payload). Endpoint storage is exactly
74,496 bytes on x86-64; handle storage adds 136 bytes per process, or 1,632 bytes
for the existing 12-process table. Five 64-bit counters add 40 bytes. No transport
heap allocations or mappings occur. Kernel syscall frames hold one 272-byte
copied send record. Each endpoint has eight sender and eight receiver waiter
slots per side, matching the maximum threads per process.

Send validates the full user record, version, reserved field, flags and length
before publishing. It copies once into kernel-owned storage before sleeping and
zeros unused payload bytes. Receive copies the entire selected record only after
full user-span/write validation; a failed copy leaves the FIFO untouched. No
user memory is borrowed while blocked. Receive's destination address is
revalidated on each eventual copy; the kernel never dereferences it directly.

Blocking is the default; IPC_NONBLOCK returns AGAIN on full/empty queues. Each
wait atomically registers its thread ID and checks the predicate with IF clear,
uses the existing GS-aware syscall block, then removes its registration and
revalidates ownership and queue state. Wake-all handles competing threads by
rechecking predicates and reblocking. IPC uses ordinary thread_wake and does not
change graphics event priority, round-robin scheduling, or IRQ behavior.

## Lifetime and failure contract

Close revokes one side, wakes all senders/receivers, and discards messages destined
for that closed side. The surviving peer can drain already queued incoming
messages, then receives PIPE; all sends to a closed peer return PIPE. Closing
both sides zeroes queue and waiter storage and frees the pool slot. Stale/foreign
handles return BADF. Invalid flags/framing return INVAL; bad spans return FAULT;
handle-table exhaustion returns MFILE; endpoint-pool exhaustion returns NOSPC.

The common process_terminate path calls ipc_cleanup even when worker I/O delays
address-space teardown. IPC never pins a process or retains a pointer to an
endpoint across sleep. Scheduler cancellation retires other process threads;
peer waits wake and revalidate. Reaping still waits for members, I/O references,
and inactive address space. This implements the current single-vCPU IF-based
synchronization contract, not an SMP protocol.

## Acceptance and non-goals

Focused host tests compile production transport and spawn code; native app and
isolated kernel QEMU tests establish Ring 3 behavior. Required acceptance covers
security, malformed copies, bounded resources, failed spawn rollback, both block
paths, peer close/fault, orphan and forced cancellation, multiple waiters, deferred
I/O cleanup, repeated exact PMM/process/thread/IPC recovery, and 64/128/256 MiB
profiles followed by relevant regressions. No completion claim precedes evidence.

The kernel fixture is linked only in regression builds. ipcserver/ipcclient are
independently compiled using Build-App.ps1, never linked into the kernel, and
packaged only when New-Image.ps1 -Phase8G is selected. Phase 8H/9A, shared memory,
GUI protocols, compositor, and physical storage changes are out of scope.
