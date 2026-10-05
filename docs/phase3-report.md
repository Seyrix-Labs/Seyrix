# Phase 3 engineering report

Verified on 2026-10-04 with BIOS/QEMU q35, TCG, one x86-64 CPU. Phase 4 was not begun.

## Files created

- `kernel/include/seyrix/scheduler.h`: kernel thread/preemption API and saved context.
- `kernel/scheduler/scheduler.c`: scheduler, lifecycle, guarded stacks and boot tests.
- `kernel/arch/x86_64/context.S`: SysV switch boundary and asynchronous register probe.
- `tests/Phase3.ps1`: full regression entry point.
- `docs/scheduler.md`: architecture, invariants and hardening limits.
- `docs/phase3-report.md`: this report.

## Files modified

- `kernel/core/main.c`: adopt bootstrap, run scheduler verification, block into idle.
- `kernel/arch/x86_64/interrupts.S`: eligible post-acknowledgement scheduling hook.
- `kernel/arch/x86_64/pit.c`: notify scheduler of existing PIT ticks.
- `scripts/Build.ps1`: compile new C17 and assembly sources under existing strict flags.
- `tests/Smoke.ps1`: scheduler acceptance markers/statistics and 90-second timeout.
- `kernel/scheduler/README.md`, `README.md`, `docs/roadmap.md`, `docs/verification.md`: Phase 3 status and documentation.

## Implemented and verified

Single-core round robin among READY threads, permanent bootstrap and idle records,
unique non-recycled IDs, RUNNING/BLOCKED/TERMINATED states, controlled entry/return/
exit trampoline, explicit cooperative yield and block/wake, deferred reaping.
Ordinary threads own sixteen PMM pages in guarded writable/NX VMM stack ranges.
Bootstrap keeps its already verified Phase 1 stack. The switch saves SysV callee
registers/RSP/RIP; IRQ frames preserve the full asynchronous GPR/flags context.
Four existing PIT ticks form a quantum. Switching happens after EOI and dispatch
cleanup with IF clear, only for eligible interrupted contexts. Nested per-thread
preemption disable defers switching while allowing ticks. Idle uses STI/HLT and
runs only when no normal thread is READY. Reaping excludes the active stack.
See scheduler.md for the detailed safety rules and lifecycle.

## Commands executed and exact results

- `scripts/Build.ps1`: PASS, C17 with warnings treated as errors; no compiler warnings.
- `scripts/New-Image.ps1`: PASS, bootable ISO created.
- `tests/Smoke.ps1 -TimeoutSeconds 90`: PASS, initial 128 MiB scheduler boot.
- `tests/Phase2.ps1 -SkipClean`: PASS, exit code 0. This transitively executed the
  complete Phase 1/0 suite and all new scheduler acceptance checks.
- `git diff --check`: PASS after removing added trailing blank lines.

The complete suite performed 21 positive QEMU checks and the expected mismatched
image negative control. Normal boots passed at 64, 128 and 256 MiB in both the
Phase 1 suite and final Phase 2 restoration. All ten scheduler-bearing boots
(normal, PMM-exhaustion and extended-timer images) passed the new acceptance checks.
The Phase3 wrapper delegates to the verified Phase2 suite; the wrapper itself
was not separately invoked. A clean rebuild was not requested in this run:
SkipClean retained tools/evidence, but Build recompiles every listed source and
relinks every image, so no old object was used in place of changed source.

Phase 0–2: PASS for boot ordering, ELF/static/no-W+X checks, tool validation,
missing-compiler rejection, panic halt, mismatched-image rejection, divide error,
invalid opcode, unmapped page fault, lower guard fault, double-fault IST delivery,
read-only write fault, NX instruction fault, missing/malformed boot responses,
PMM allocation/free/isolation/reservations/invalid and double free/exhaustion/full
recovery, VMM map/unmap/query/alias/remap/permissions/guard, IRQ ownership/removal/
vectors/masks/cascade, timer shutdown/restart/exclusive ownership, hardware masking,
IF restoration, nested spinlocks, physical delivery/EOI, monotonic time, HLT wake,
unrouted interrupt rejection and extended physical timer delivery beyond 3,000 ticks.

Phase 3: PASS for 30,000 cooperative worker iterations with private stack data;
asynchronous live register sentinels; three non-yielding CPU-bound workers with
progress; explicit blocking/resume/duplicate and stale wake rejection; 100 normal
return/terminate/reap cycles with exact PMM free-frame recovery; nested preemption
disable over twelve ticks; monotonic time throughout stress; actual idle HLT and
eight-tick timer wake. No detected corruption, invariant violation or unexpected
stall. Faults/panics occurred only in their intended fault-test images.

## Final normal-boot stress statistics

Ticks below cover the preemptive test and subsequent disable/idle tests, not total
boot ticks. Switch/yield counters cover all scheduler tests. Worker iterations are
CPU-dependent; switch counts are deterministic in these observed runs.

| RAM MiB | Test ticks | Context switches | Preemptive switches | Cooperative yields | Idle halts | CPU worker iterations (0, 1, 2) |
| --- | --- | --- | --- | --- | --- | --- |
| 64 | 3220 | 41214 | 801 | 40204 | 8 | 2706721285, 2704883111, 201304554 |
| 128 | 3220 | 41214 | 801 | 40204 | 8 | 2678066473, 2671461799, 200299222 |
| 256 | 3220 | 41214 | 801 | 40204 | 8 | 2644272831, 2643269638, 198788336 |

## Implemented but not fully verified

Stack allocation has rollback and fixed-capacity/ID-exhaustion rejection, but
scheduler-specific forced OOM, capacity saturation and 64-bit ID exhaustion were
not injected. Lower guards and NX stack mappings are implemented; deliberate
faults on individual ordinary-thread guards were not added. Physical hardware,
UEFI boot and floating-point thread state were not tested. No claim is made for
these paths beyond code inspection and the existing memory/protection regressions.

## Planned/deferred and limitations

Fourteen ordinary threads maximum, one CPU, shared CR3, no per-thread TLS or FP
state (existing general-register-only ABI). No join/wait queues or atomic
condition/block API: callers must coordinate explicit wake/block to avoid lost
wakeups. Entry arguments remain caller-owned. VMM retains reusable page tables;
stack frames are recovered exactly. Deferred hardening includes upper guards,
stack poisoning/watermarks, explicit allocation-failure injection and ordinary
thread guard-fault images. No userspace, processes, syscalls, SMP or Phase 4 work.

## Evidence

`build/phase3-regression-run.log` is the outer suite output. Complete transcripts
are `build/verification/phase1-suite.log` and `phase2-suite.log`. Per-test serial,
QEMU, register and PIC snapshots are preserved in `build/verification`, including
`Phase2-Normal-{64,128,256}-serial.log` and `Extended-Timer-serial.log`.
The deliverable `build/seyrix.iso` was restored to the normal image and verified
at all three memory sizes.
