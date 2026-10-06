# Phase 4 engineering report

Date: 2026-10-04. Status: **COMPLETE — actual QEMU acceptance and complete Phase4 wrapper passed.**
Scope: processes and userspace only. Phase 5 has not been started.

## Files created

| File | Purpose |
|---|---|
| kernel/include/seyrix/process.h | Process object, explicit mapping ownership, userspace layout and interfaces |
| kernel/process/process.c | PID allocation, mapping/stack ownership, lifecycle, gateway validation, contained faults and deterministic runtime tests |
| kernel/arch/x86_64/user.S | Auditable initial IRETQ, independent probe continuation and integer-only embedded payloads |
| tests/Phase4.ps1 | Actual entry point for the complete Phase 0–4 regression suite |
| docs/phase4-report.md | This engineering report and executed results |

## Files modified in Phase 4

| File | Reason |
|---|---|
| kernel/arch/x86_64/paging.c | Private user roots/tables, user leaf/ancestor permissions, activation, unmap and table destruction |
| kernel/include/seyrix/vmm.h | Explicit address-space APIs and valid user range |
| kernel/arch/x86_64/descriptors.c | DPL3 code/data, validation, RSP0 access and only one DPL3 IDT gate |
| kernel/arch/x86_64/interrupts.S | INT 128 dispatch, user IRQ validation and kernel/user data-selector restoration |
| kernel/interrupts/exceptions.c | Contain recoverable CPL3 faults before the existing kernel fatal path |
| kernel/scheduler/scheduler.c | User thread ownership/context, CR3/RSP0 switching, invariant checks, cancellation and membership release |
| kernel/include/seyrix/scheduler.h | User-thread and process integration interfaces |
| kernel/core/main.c | Independent CPL3 proof before scheduling; Phase4 tests after preserved Phase3 tests |
| scripts/Build.ps1 | Compile process C and architecture userspace assembly with the existing strict flags |
| tests/Smoke.ps1 | Require userspace/isolation markers, statistics and resource equality on live images |
| README.md | Current implementation boundary and Phase4 reproduction command |
| docs/processes.md | Implemented process/address-space/privilege/lifecycle contracts |
| docs/roadmap.md | Phase4 scope and current status |
| docs/verification.md | Phase4 executed verification record |
| kernel/scheduler/README.md | Describe the single scheduler's userspace extension |

The checkout already contained uncommitted Phase3 work, including scheduler C/header,
context assembly, PIT changes, Phase3 tests and documentation. Those were preserved.
They are not newly created Phase4 files even where Git still shows them untracked.

## Process architecture

Processes are independent objects with PID, owned CR3, termination state, an
explicit list of owned virtual/physical page pairs, stack-slot count, live thread
membership, gateway statistics and last fault information. The scheduler's thread
objects refer to their owner and carry user RIP/RSP, a trusted kernel stack and
per-thread gateway state. Kernel threads have no process owner.

The fixed pool contains 12 processes; each supports eight user stacks/threads and
24 mappings. PIDs increase monotonically, are never reused, and allocation fails
before wraparound. A terminal-value injection under IF clear verifies exhaustion.
Process termination cancels other READY/BLOCKED members; the current thread exits
through the existing scheduler. A two-member process tests READY/BLOCKED teardown,
stale wake rejection and rejection of new threads/mappings on terminated owners.

## Address-space architecture

Each process owns a four-level page-table root and all private lower-half tables.
Upper-half PML4 entries share the existing supervisor kernel subtrees. Kernel text
is RO/X, rodata RO/NX, data/HHDM RW/NX where permitted; physical kernel aliases,
guards and IST mappings retain existing protections. User mappings set U/S through
all private table levels; kernel PML4 entries stay supervisor-only.

Allowed user pages lie in [0x400000,0x80000000). Code starts at 0x400000 (RO/X), data
at 0x600000 (RW/NX), and private test pages at 0x800000/0x900000. Eight stack slots
begin at 0x70000000, 64 KiB apart. Each maps one RW/NX page at base+4096 with lower
and upper guards, initial RSP=base+8192-8, and no automatic growth. Reserved stack
guard space cannot be mapped through the process API. W+X, duplicate, unaligned,
out-of-range and kernel-address mappings are rejected.

CR3 changes with IF clear before changing kernel stack when the next owner differs.
Kernel threads select the kernel root; same-process switches avoid reloads.
Shared mappings keep both stacks, scheduler, handlers and HHDM reachable throughout.
CR3 reload handles TLB invalidation; there is no PCID or global translation support.

## Privilege architecture

At the Phase 4 baseline, GDT slots 3/4 provided DPL3 long-mode code/data, user
CS=0x1b and SS=0x23, with TSS selector 0x28. Phase 5A added dedicated SYSRET
descriptors and moved the TSS selector to 0x38; the Phase 4 IRET selectors remain
unchanged. GDT validation checks DPL and long-mode code flags. TSS.RSP0 follows
the scheduled thread's trusted kernel stack; existing
DF IST1, NMI IST2, MC IST3 and disabled I/O bitmap policy remain intact.

`user.S` builds SS:RSP/RFLAGS/CS:RIP and uses IRETQ with RFLAGS=0x202 and cleared
GPRs. Payloads use no floating-point/SIMD. The bootstrap proof uses a permanent
64 KiB kernel-image RW/NX entry stack separate from its suspended continuation;
scheduled users use the existing 64 KiB guarded scheduler stacks.

Interrupt entry saves all GPRs and the CPU privilege frame, selects kernel DS/ES,
and returns through IRETQ with appropriate DS/ES. User IRQ/gateway validation
checks saved CPL3 CS/SS, actual CPL0, frame bounds, current CR3 and TSS.RSP0.

## Temporary kernel gateway

Only software interrupt vector 128 is DPL3. RAX=0x1234 returns RAX=0x5678; the
payload checks that value before invoking RAX=1 to terminate the test process.
The first operation returns normally to the expected userspace continuation.
Handshake state is per thread. The gateway never dereferences a userspace pointer.
Invalid user requests are contained; broken kernel invariants still panic.
This is a temporary test mechanism, **not a production syscall ABI**. No syscall
table, I/O, file or process-management userspace API has been added.

## Scheduler integration and fault containment

The existing four-tick round robin schedules kernel and user threads. User context
is initially entered from the existing trampoline; later execution resumes from
full interrupt frames on its kernel stack. PIT acknowledgement remains in the IRQ
controller path before switching. Current-root/RSP0 assertions verify correspondence.

Recoverable CPL3 exceptions record vector/error/CR2, terminate the offending
process and switch away. Kernel faults retain strict fatal diagnostics; NMI/DF/MC
remain fatal even when interrupting userspace. Afterwards, healthy userspace and
kernel scheduling continue. Faulting kernel stacks and active roots are never
freed from the fault handler.

## Security and isolation results

All of these were checked under QEMU, including exact page-fault error bits and
fault addresses rather than completion markers alone:

| Probe | Result | PF error |
|---|---|---|
| Supervisor kernel data read | Rejected; offending process dies | 0x05 |
| Supervisor kernel data write | Rejected; kernel sentinel unchanged | 0x07 |
| Kernel code execution | Rejected; kernel survives | 0x15 |
| Private page belonging to another process, write | Rejected; owner's sentinel unchanged | 0x06 |
| Private page belonging to another process, read | Rejected; owner's sentinel unchanged | 0x04 |
| User writable data execution | NX enforced | 0x15 |
| User stack execution | NX enforced | 0x15 |
| User executable code write | Read-only enforced | 0x07 |
| PUSH below user stack mapped page | Lower guard fault at 0x70000ff8 | 0x06 |
| User stack upper guard write | Unmapped guard fault at 0x70002000 | 0x06 |
| W+X and invalid mappings | Rejected before publication | No mapping |

Private-page owners remain live during both attack tests, with distinct private
mappings and unchanged sentinels. Attack processes also have their own private
mapping. Worker progress at the common data VA in separate roots confirms their
independent physical data ownership. Two different CR3 values alone are not used
as the isolation acceptance test.

## Resource management and stress

Ownership is explicit: process mapping lists own user data/code/stacks; VMM owns
private table frames; threads own their kernel stack frames. Thread reap releases
membership; process reap waits for no members and inactive CR3, frees every owned
mapping and all private tables, then clears bookkeeping. Shared kernel tables are
never freed. Empty shared kernel tables are retained as in Phase1/3.

The permanent bootstrap proof stack is part of the kernel image and predates the
PMM baseline. Baselines also include established kernel paging, IST and idle stacks.
No unexplained loss is accepted. A failed user-thread allocation may leave its
tracked user stack until whole-process reap; it is still explicitly owned.

The mixed interval includes two non-yielding CPU user workers, one non-yielding
kernel worker, PIT scheduling, address-space switching and 20 healthy process
recreations/gateway handshakes. Both workers make progress before either enters
the gateway. After the isolation faults, 100 further healthy process cycles check
exact baseline recovery on every iteration. Idle HLT/wake remains verified by
Phase3 and final QMP inspection.

Representative executed 128 MiB run (Phase2-Normal-128 final restored image; counts per boot):

| Statistic | Observed |
|---|---:|
| Phase4 elapsed ticks | 1626 |
| Total context switches, cumulative including Phase3 | 41884 |
| Switches selecting user threads | 346 |
| Switches selecting kernel threads, cumulative | 41538 |
| CR3 changes from scheduler | 584 |
| Ring3 test gateway entries | 246 |
| PIT IRQs observed while CPL3 | 856 |
| Contained user faults | 10 |
| Processes created / terminated / reaped | 134 / 134 / 134 |
| PMM baseline / final free frames | 31930 / 31930 |
| Invariant failures | 0 |

Process count includes one independent proof, one two-member cancellation test,
two CPU workers, 20 mixed recreations, ten negative probes and 100 lifecycle cycles.
Gateways include two calls for the independent proof and each healthy executed
process. CR3 statistics count scheduler activation changes; independent bootstrap
activation/restoration is intentionally excluded. IRQs and switches can vary with
QEMU timing. Per-run serial evidence records the exact values.

## Regression results

Complete wrapper invocation: `./tests/Phase4.ps1 -SkipClean` (PowerShell, Windows).
Every source is rebuilt for each image; SkipClean preserves existing evidence.

- Phase0 — **PASS**: strict build and ELF/security inspection, boot ordering, panic, missing
  compiler and mismatched-smoke negative controls.
- Phase1 — **PASS**: PMM allocation/exhaustion/recovery, VMM, RO/NX, guards, kernel faults,
  double-fault IST and malformed/missing boot responses.
- Phase2 — **PASS**: IRQ ownership/removal, PIC masks/acknowledgement, timer ownership,
  monotonic time, interrupt-state restoration/spinlocks, timer HLT wake and
  extended timer delivery/unrouted IRQ image.
- Phase3 — **PASS**: 30,000 cooperative iterations, asynchronous GPR sentinels, CPU-bound
  PIT preemption, nested preemption-disable, block/wake, 100 stack lifecycle
  cycles with exact recovery and scheduler idle.
- Phase4 — **PASS**: independent CPL3/gateway proof; private spaces; non-yielding user
  preemption; all isolation/NX/guard probes; contained faults; process recovery;
  mixed recreation; PID exhaustion and multi-member cancellation.

**All phases PASS.** The actual Phase4 wrapper returned exit code 0 after the
Phase1, Phase2 and Phase3 suite completion messages and its own completion marker.
The final normal ELF/ISO was restored and tested at 64, 128 and 256 MiB. Serial/register/PIC evidence is saved under
`build/verification/`; normal boot RAM coverage is 64/128/256 MiB.

## Known limitations and deferred work

Runtime coverage is BIOS/q35, TCG, one CPU, 64/128/256 MiB. No UEFI, physical hardware,
SMP, PCID, FP/SIMD, SMEP/SMAP or larger-memory claim is made. Multiple threads per
process are represented and teardown-tested; extensive simultaneous userspace
multithreading is not tested. The blocked teardown test sets a member BLOCKED
inside a privileged test helper; no blocking userspace ABI exists.

PID exhaustion is injected, not tested by running 2^64 creations. Deep arbitrary
OOM/fault injection, allocation failure at every table depth and malicious gateway
argument fuzzing are inspected rather than exhaustively runtime-tested. Kernel
invariants panic on corruption; ordinary illegal userspace operations are contained.
The independent proof entry stack has no guard page; all scheduled user/kernel
stacks retain guards. Adding a new kernel PML4 subtree while processes live would
need propagation; current mappings use pre-established shared subtrees.

No ELF loader, production syscalls, user-copy, credentials, external process handles,
per-thread early user-stack reclamation, stack growth, TLS, signal machinery,
filesystem, libc, shell or Phase5 work exists. All are deferred deliberately.

## Evidence locations

- build/verification/phase1-suite.log and phase2-suite.log: executed build, ELF,
  normal/fault/panic/negative-control and extended timer regression transcripts.
- build/verification/Phase2-Normal-64-{serial,registers,pic,qemu}.log
- build/verification/Phase2-Normal-128-{serial,registers,pic,qemu}.log
- build/verification/Phase2-Normal-256-{serial,registers,pic,qemu}.log
- build/verification/Extended-Timer-{serial,registers,pic,qemu}.log
- build/verification/{Divide,InvalidOpcode,PageFault,Guard,StackOverflow,
  WriteProtect,NoExecute,Memory,Panic,Unrouted}-serial.log

Final 64/128/256 MiB PMM baseline/final counts were respectively 15579/15579,
31930/31930 and 64632/64632. All three observed 1626 Phase4 ticks, 346 user switches,
584 scheduler CR3 changes, 246 gateway entries, ten contained user faults and
134/134/134 lifecycle counts. The bootstrap proof explicitly logged CS=0x1b,
SS=0x23, trusted frame=0xffffffff80034f50 and RSP0=0xffffffff80035000;
CPL0 execution is asserted at every user IRQ/gateway entry.

The earlier independent QEMU probe passed before any scheduler integration was
implemented. An initial integrated test run caught a harness ordering bug (owners
were reaped before sentinel inspection); the owners now stay alive throughout
both probes. The completed regression suite ran the corrected tests.
