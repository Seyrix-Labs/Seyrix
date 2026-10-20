# Processes and userspace

The kernel has one scheduler and separate process/thread objects. `process.c`
maintains 12 process slots, monotonic 64-bit PIDs, owned user mappings, a CR3 root,
termination state and a live-thread reference count. PIDs are never reused;
allocation stops before UINT64_MAX and never wraps. The exhaustion path is tested
by temporarily moving the allocator to its terminal value under disabled IRQs.
Kernel threads have no process reference. Each user thread carries its process,
entry RIP, user RSP, dedicated guarded kernel stack and gateway handshake state.
A process can own up to eight user threads and 1024 user mappings (Phase8D),
including up to 32 eager anonymous regions. Phase4 originally used 128 mappings.

## Address spaces and ownership

Each process owns a new four-level root and every lower-half page-table frame.
Creation copies supervisor-only upper-half PML4 entries from the kernel root.
These reference shared kernel subtrees: text remains RO/X, rodata RO/NX, data and
HHDM RW/NX where previously allowed. Kernel physical aliases remain supervisor-only.
Guard holes and DF/NMI/MC IST stacks are preserved. Existing kernel upper-half
subtrees are established before processes are created; adding a new kernel PML4
subtree while processes live would require explicit propagation in a later phase.

User page-table ancestors carry U/S; kernel ancestors never do. Leaf mappings
reject W+X, unaligned addresses/physical frames, duplicates and addresses outside
`[0x400000,0x80000000)`. User code is RO/X at 0x400000; RW/NX data is at 0x600000.
Isolation tests use private pages at 0x800000 and 0x900000. Stack slots start at
0x70000000, spaced 64 KiB apart. Each has one RW/NX page at base+4096,
unmapped lower/upper guards, and initial RSP=base+8192-8 (SysV entry alignment).
The remainder of each reserved slot stays unmapped. No stack growth or demand
paging exists. Process mapping rejects mappings into reserved stack guard space.

`process_map` remains the bounded one-page helper used by Phase 4 regression
probes. The production Phase 5A ELF loader allocates each segment page, zeros its
full frame, copies only file-backed bytes, applies final per-page permissions,
and records it in the same owned list. Its owned list is the source of truth for
teardown, including user stacks. User stacks remain process owned until
whole-process destruction. A failed thread creation may retain its
already-created user stack in that list until process destruction; it leaks no
untracked allocation. VMM owns only page-table frames, not the mapped user frames.
Missing table subtrees are constructed privately before publication; OOM rolls
back uncommitted table frames.

Scheduler switching runs with IF clear: select the next thread, activate its
process CR3 (kernel root for kernel threads), set TSS.RSP0, then switch kernel
contexts. Same-root switches avoid a CR3 reload. PCID/PGE are not enabled;
CR3 reloads flush translations. Shared mappings keep scheduler code, HHDM,
interrupt handlers and both old/new kernel stacks reachable across the reload.
Scheduler checks enforce active-root and current user RSP0 correspondence.

## Privilege boundary

GDT slots 3/4 provide Phase 4 IRET user code/data selectors 0x1b/0x23; slots
5/6 provide SYSRET-compatible data/code selectors 0x2b/0x33. Kernel selectors
stay 0x08/0x10 and the TSS is selector 0x38. TSS I/O permissions remain disabled
and DF IST1, NMI IST2 and MC IST3 are unchanged. Phase 4's initial entry uses
IRETQ; scheduled native programs use a validated syscall path. User applications
use general registers only; SIMD state is not initialized or preserved.

The independent bootstrap proof uses a permanent 64 KiB RW/NX kernel-image entry
stack; its suspended kernel continuation has a separate stack. This proof occurs
before scheduler initialization. Scheduled users use the existing scheduler's
64 KiB guarded kernel stacks. PIT and exceptions enter through TSS.RSP0, preserve
full GPR/privilege frames, execute with kernel DS/ES, and restore DS/ES for the
returning privilege. The ordinary IRQ dispatcher acknowledges the PIC before
scheduler switching. Every observed CPL3 IRQ verifies CPL0 execution, owning CR3,
correct trusted frame bounds and RSP0. PIT observations are counted separately.

## Phase 4-only regression gateway

Only IDT vector 128 has DPL3. `INT 128` accepts RAX=0x1234, replaces it with 0x5678,
and returns by IRETQ. The payload compares the result and then calls with RAX=1
to finish. Handshake state belongs to the thread, not the process. Entry validates
saved CS/SS, actual CPL0, frame bounds, owning CR3 and RSP0. This private gateway
is retained for Phase 4 regression probes; it is not the public native ABI and
the hello program does not call it. Production user code calls the version 1
SYSCALL table documented in `syscalls.md`.

## Native syscall and ELF path

The architecture layer enables EFER.SCE and configures STAR/LSTAR/FMASK. Entry
uses `swapgs` with an explicit kernel-GS invariant and moves immediately from the
untrusted user RSP to the current TSS.RSP0 kernel stack. Syscall dispatch runs
with IF clear. Return addresses and flags are checked; SYSRETQ handles safe state
and IRETQ handles the conservative fallback. Scheduler stack changes update both
TSS.RSP0 and the kernel-GS record.

The syscall table contains `exit`, `write_debug`, and `getpid`. User-copy validates
canonical userspace bounds, arithmetic, every mapped page, U/S permission, and
writable permission for copy-out. `write_debug` copies into a 256-byte kernel
buffer before logging. The debug channel is not stdout or a descriptor.

The VFS-backed ELF loader accepts static ELF64 little-endian x86-64 ET_EXEC images
with PT_LOAD segments. It rejects dynamic/interpreter images, unsupported
headers, malformed extents, overlap, out-of-range mappings, W+X, and an invalid
entry point. Exact load rollback and runtime rejection cases are covered by the
Phase 5A self-test. The preserved abihello ELF calls getpid, unknown
syscall, malformed-pointer and cross-page write checks, then exits. Twenty
load/run/exit/reap cycles verify exact PMM recovery.

## Faults and lifetime

Recoverable CPL3 exceptions are contained before entering the kernel fatal
exception path. Page faults record CR2/vector/error, terminate all process threads,
and switch away. NMI, double fault and machine check keep strict fatal treatment.
Kernel exceptions retain the existing diagnostics and interrupt-disabled halt.
Cancellation marks other READY/BLOCKED members TERMINATED. The running member
exits via the scheduler; its stack is never freed while executing.

Thread reaping frees non-current kernel stacks and releases process membership.
Process reaping waits for zero members and an inactive CR3, unmaps/frees every
owned page, walks/frees private tables and then clears the process slot. Shared
kernel tables are never freed. Idle also performs deferred reaping. Kernel callers
must release process pointers before reaping; this phase has no external handles.

## Verification and scope

The regression boot runs the independent proof, all Phase3 tests and Phase4 mixed stress:
1600+ PIT ticks, two non-yielding user workers, a CPU-bound kernel worker, and 20
create/run/terminate/reap sequences during that workload. Workers make progress
before either invokes the gateway. Then private-memory rejection in both
directions, kernel read/write/execute, code write protection, NX data/stack, real
PUSH across the lower stack guard, and upper-guard access are checked against exact
CR2/PF errors. Owner/kernel sentinels remain unchanged. After contained faults,
100 successful user lifecycle cycles prove continued execution and exact recovery.
A two-thread process verifies READY/BLOCKED cancellation and stale wake rejection.

Run `tests/Phase4.ps1`: it invokes the existing complete Phase3/2/1 suites, ELF
inspection, fault/panic/negative controls, extended timer tests and 64/128/256 MiB
boots. Smoke checks require Phase4 markers, minimum statistics, matching lifecycle
counts, zero invariant failures and equal PMM baseline/final counts.

Run `tests/Phase5A.ps1` for Phase 0–4 regressions plus Phase 5A checks at
64/128/256 MiB. See `phase5a-report.md` for actual results. SMP, PCID, demand
paging, credentials, TLS, FP/SIMD, SMEP/SMAP, and broad userspace multithreading
remain deferred. Phase 5C adds the native interactive mechanisms below.

## Phase 5B descriptor ownership

Each process embeds 32 descriptor pointers, initialized by process creation.
VFS slots 0–2 remain empty; interactive processes carry a separate TTY stdio capability. Regular allocation uses 3–31 lowest-first. Each slot
exclusively owns an open handle and offset; no pointer crosses the ABI. Bad
lookup/close returns BADF and closing permits slot reuse. Reap closes all slots
before clearing the process and destroying its CR3, including exit/fault/cancel
paths. Cleanup is deferred until the process has no live member stacks and its
CR3 is inactive. Terminated processes cannot issue new production syscalls.

Boot loads /bin/hello and /bin/filetest through generic VFS reads. Every filetest
cycle leaves 29 descriptors open deliberately; boot verifies zero open handles
and exact PMM baseline after reap. Two kernel-created processes separately test
slot isolation. Run tests/Phase5B.ps1 for the complete regression chain.

## Phase 5C children and wait ownership

Normal interactive process creation installs reserved TTY stdio capability.
Children retain a numeric parent PID and a waiter thread ID, never a userspace
or persistent parent pointer. The existing fixed 12-slot process table and
16-slot scheduler remain. Spawn rollback closes the executable handle, reclaims
ELF mappings and removes failed processes. The executable handle is closed
before a child is scheduled.

A parent's child slot remains until wait consumes status; idle skips children
with parent ownership. Termination wakes the waiter and clears any owned TTY
reader ID. Parent death removes parent/waiter ownership from children, allowing
idle cleanup after their termination. Wait runs with interrupts disabled,
atomically publishes its waiter, and suspends via the scheduler. Before
suspension a syscall restores ordinary GS state, then restores kernel syscall
GS on resume. Deferred thread reap precedes process frame/address-space reap.

## Phase 8G endpoint ownership

Each process has eight private IPC handle slots and an optional inherited handle.
Explicit `spawn_ipc` moves one side after fallible ELF/startup/thread allocation
and before the child can run. Ordinary spawn inherits none; argv and the existing
startup stack layout are unchanged. PID relationships do not authorize IPC.
The common termination path revokes all IPC sides at cancellation request,
including when worker I/O delays final teardown. Peer waits wake immediately;
process/mapping reap still follows the existing lifetime guards. See
[IPC design](phase8g-design.md) and [native API](native-ipc-api.md).

## Phase 9A Aero process model

The explicit Phase 9A demonstration starts `aerocomp` from the shell's existing
graphics grant. The compositor owns the display lease and creates two clients
with `spawn_ipc`. Those children receive only their moved IPC endpoint and no
graphics capability; ordinary shell `spawn` behavior remains unchanged. IPC
payloads are copied and bounded, with no shared memory or cross-process address
mapping. `WAIT` accepts `SEYRIX_WAIT_NOHANG` and `wait_nonblock(pid)` returns
`-AGAIN` while an owned child is still running, allowing the compositor to
reap exited applications without blocking its event loop. See
[Aero compositor](aero-compositor.md).
