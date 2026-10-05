# Phase 4 processes and userspace

The kernel has one scheduler and separate process/thread objects. `process.c`
maintains 12 process slots, monotonic 64-bit PIDs, owned user mappings, a CR3 root,
termination state and a live-thread reference count. PIDs are never reused;
allocation stops before UINT64_MAX and never wraps. The exhaustion path is tested
by temporarily moving the allocator to its terminal value under disabled IRQs.
Kernel threads have no process reference. Each user thread carries its process,
entry RIP, user RSP, dedicated guarded kernel stack and gateway handshake state.
A process can own up to eight user threads and 24 user mappings.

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

`process_map` allocates/zeros a PMM frame, copies a bounded embedded image through
the supervisor HHDM alias, then installs final permissions. Its owned list is the
source of truth for teardown, including user stacks. User stacks remain process
owned until whole-process destruction. A failed thread creation may retain its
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

GDT slots 3/4 are DPL3 long-mode code and data (selectors 0x1b/0x23).
Kernel selectors and TSS selector 0x28 remain unchanged. TSS I/O permissions
remain disabled and DF IST1, NMI IST2 and MC IST3 are unchanged. User initial entry
is isolated in `user.S`: sanitized GPRs, SS:RSP, RFLAGS=0x202, CS:RIP, IRETQ.
The payloads use integer/GPR instructions only. No FP/SIMD state is promised.

The independent bootstrap proof uses a permanent 64 KiB RW/NX kernel-image entry
stack; its suspended kernel continuation has a separate stack. This proof occurs
before scheduler initialization. Scheduled users use the existing scheduler's
64 KiB guarded kernel stacks. PIT and exceptions enter through TSS.RSP0, preserve
full GPR/privilege frames, execute with kernel DS/ES, and restore DS/ES for the
returning privilege. The ordinary IRQ dispatcher acknowledges the PIC before
scheduler switching. Every observed CPL3 IRQ verifies CPL0 execution, owning CR3,
correct trusted frame bounds and RSP0. PIT observations are counted separately.

## Temporary test gateway

Only IDT vector 128 has DPL3. `INT 128` accepts RAX=0x1234, replaces it with 0x5678,
and returns by IRETQ. The payload compares the result and then calls with RAX=1
to finish. Handshake state belongs to the thread, not the process. Entry validates
saved CS/SS, actual CPL0, frame bounds, owning CR3 and RSP0. There are no pointers,
yield calls, syscall table, file operations or production syscall ABI.
Invalid user operations terminate the offending process; broken kernel invariants
panic. The second successful operation terminates the whole test process.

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

Normal boot runs the independent proof, all Phase3 tests and Phase4 mixed stress:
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

See phase4-report.md for observed execution evidence. SMP, PCID, ELF loading,
production syscalls, user-copy, demand paging, credentials, TLS, FP/SIMD, SMEP/SMAP
and broad userspace multithreading are deferred. Phase5 is not implemented.
