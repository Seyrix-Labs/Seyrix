# Scheduler

Phase 3 provides single-core round-robin kernel threads, guarded PMM/VMM stacks,
cooperative yield, PIT preemption, explicit block/wake, idle and deferred reaping.
Phase 4 extends this same scheduler with process-owned user threads, private CR3
activation, per-thread TSS.RSP0 and deferred process membership release.
See [scheduler design](../../docs/scheduler.md) and
[process design and verification](../../docs/processes.md).
