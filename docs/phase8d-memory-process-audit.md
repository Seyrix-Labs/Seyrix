# Phase 8D architecture audit

Audit date: 2026-10-11. This records the working tree before Phase 8D changes,
including the existing uncommitted Phase 8A–8C implementation. Historical
verification is evidence from reports, not a new execution of those tests.

| Capability | Classification | Source, invariant and required change |
| --- | --- | --- |
| Physical allocator | Implemented and verified | `kernel/memory/pmm.c`: eligible/allocated bitmaps, usable RAM only, rejects invalid/double frees. Phase1 Memory mode exhausts and recovers frames. Callers serialize with IF clear on one CPU. No allocation failure injection; use actual bounded exhaustion for new rollback tests. |
| Kernel VMM | Implemented and verified | `kernel/arch/x86_64/paging.c`: four levels, CR0.WP, NX, W^X, supervisor HHDM and device mappings. Missing subtrees are allocated before publication. Kernel empty tables intentionally retained. Kernel mappings added in new PML4 slots after process creation are unsupported. |
| User tables and teardown | Implemented but insufficiently tested | Same file: each root owns lower-half tables; upper half shares supervisor kernel subtrees. Destroy requires inactive root and no leaves. User unmap retains empty tables, preventing exact recovery before whole-space teardown. Add pruning and permission changes. |
| Process creation/frames | Implemented and verified | `kernel/process/process.c`, `kernel/include/seyrix/process.h`: 12 slots, monotonic PID, 128 exclusively owned frames, eager zero fill, failed map frees frame. Existing ELF rollback uses same owned list. Extend with bounded regions, do not replace ownership. |
| Regions | Missing | No multi-page anonymous region API, explicit region unmap or protect. Add whole-region operations with reserved stack exclusion, checked spans and rollback. Keep bounded capacity explicit. |
| User/kernel boundary | Implemented and verified | `vmm_user_map/query`, Phase4 private/kernel read/write/execute probes; `[0x400000,0x80000000)` only, U/S ancestors, no shared writable user pages. Low-level physical mapping is a privileged kernel interface. |
| Ring3 entry/return | Implemented and verified | `kernel/arch/x86_64/user.S`, `syscall.S`, `syscall.c`, `kernel/syscall/syscall.c`: trusted TSS.RSP0, swapgs, saved GPRs, return range/flags validation, SYSRET/IRET. No TLS or FP/SIMD. |
| Stacks/guards | Implemented and verified | `process_stack`, `kernel/scheduler/scheduler.c`: one user page in each reserved 64 KiB slot, lower/upper holes; 16-page guarded kernel stacks and deferred reap. Bootstrap proof has a permanent image stack exception. Failed thread creation retains tracked user stack until reap. |
| Fault containment | Implemented and verified | `kernel/interrupts/exceptions.c`, `process_fault`: CPL3 faults terminate process, CR2/error recorded; kernel faults, NMI/DF/MC remain fatal. Phase4 asserts exact PF errors and continued scheduler progress. Add human-readable error-bit decode; no demand paging. |
| Usercopy | Implemented but insufficiently tested | `kernel/memory/usercopy.c`: bounded canonical range, overflow checks, per-page U/S/write validation, supervisor alias copies. A later bad page can cause partial copy. Add full-range prevalidation and serialize transfers; preserve zero-length range semantics. |
| Syscall pointers | Implemented and verified | `kernel/syscall/{syscall,file_syscalls,tty_syscalls,process_syscalls}.c`: debug, open, mount, filesystem mutation/control, opendir/spawn paths copied with bounded lengths; read/write buffers checked; readdir copies kernel dirent. SXFS receives kernel copies from these handlers. File/TTY zero-length bypass behavior is established. No new syscalls required. Phase5A/B and 8C cover malformed pointers/rights. |
| Scheduler/lifecycle | Implemented and verified | `scheduler.c`, `process.c`, `fd.c`: IF-clear switching, membership references, inactive-CR3 reap, descriptor cleanup, parent PID/wait ownership. Phase4 100 exact-recovery cycles and Phase5B 20 descriptor-leaking exits. Mutation must refuse dead/pending or I/O-pinned processes. |
| Blocking I/O lifetime | Implemented and verified | `kernel/fs/io.c`, `fd.c`, `process.c`, syscall epilogue: workers use copied requests on blocked syscall stack; io_references defer cancellation and teardown, pending exit handled after guards unwind. Phase8C live fixtures exercise interruption; preserve this design. Explicitly require zero I/O references at reap. |

Additional audit finding: the existing ELF page installation bypasses
`process_map` and therefore its reserved stack-slot check. This path is **unsafe
or requiring redesign** for guard ownership: reject every segment overlapping
the reserved stack arena, and reject loading into dead, pending or I/O-pinned
processes. This is a correction to the existing loader's memory boundary only.

Diagnostic `sys_storage_info` and `sys_console_bench` workers hold global busy
state but originally did not pin their blocked caller. Forced cancellation could
strand the busy flag by preventing syscall unwind. Classification: **unsafe or
requiring redesign** for cancellation recovery. Extend the existing I/O reference
guard to these waits, including thread-creation failure rollback. Their workers
do not carry user pointers; the risk is stranded operation ownership.

Reviewed `docs/memory.md`, `docs/processes.md`, Phase4/5A/5B/5C reports and
Phase8C design/report/final acceptance, plus regression runners and actual source.
Existing evidence includes exact PMM recovery, PF error checks, descriptor
exhaustion and live worker interruption. New region and rollback evidence must
be collected on this changed tree. SMP, side channels, demand paging, stack growth,
and a general POSIX mmap contract remain outside the scope.
