# Phase 3: scheduler and kernel threads

Single CPU, one address space, SysV x86-64 kernel ABI. No Phase 4 features.

## Architecture and lifecycle

`scheduler.c` owns a bounded table of 16 thread records. Slot 0 represents the
already executing bootstrap context; its existing Phase 1 stack is permanent.
Slot 1 is permanent idle. Fourteen slots are available for ordinary threads.
IDs are monotonic 64-bit values, never reused; allocation rejects exhaustion
rather than wrapping. A successful create publishes READY only after all stack
pages and initial context are valid. Creation also starts the thread.

Each allocated thread owns sixteen PMM frames mapped writable, supervisor-only,
NX, above an unmapped lower guard page. Slots use fixed, disjoint virtual ranges
starting at 0xffffffffb0000000, spaced 128 KiB apart. The first entry observes
SysV RSP modulo 16 = 8. Mapping failure rolls back owned frames and mappings.
VMM retains empty page tables for reuse according to its existing contract.

Round robin scans at most sixteen slots after the current slot. It skips idle
while any normal READY thread exists. RUNNING transitions to READY on yield or
preemption, BLOCKED on block, TERMINATED on exit. Wake accepts only a living
BLOCKED ID; stale IDs cannot wake a recycled slot. Exactly one allocated thread
must be RUNNING and match `current`. New threads enter a controlled trampoline,
enable interrupts, call their entry with its argument, then automatically exit.

`context.S` contains the architecture boundary. The saved stack image contains
RBX, RBP, R12-R15 and return RIP; `thread_context` contains its RSP. A cooperative
call follows SysV preservation rules. Asynchronous preemption suspends the IRQ
return call on the interrupted thread's own stack: the existing interrupt frame
preserves all GPRs, RIP, RSP, segment selectors and RFLAGS. The switch eventually
returns to that call, then the existing restoration and IRET resume interrupted
execution. No separate shared IRQ stack is used. SSE/x87/AVX are not thread state:
the kernel remains compiled with `-mgeneral-regs-only`. All threads share CR3
and existing segment bases; per-thread TLS and address spaces are absent.

## Preemption invariants

PIT configuration is unchanged. Its handler increments time and scheduler quantum.
A four-tick quantum requests scheduling. Assembly invokes the scheduler only
AFTER IRQ dispatch, PIC EOI, acknowledgement accounting and dispatch cleanup,
and only if the interrupted RFLAGS had IF set. The hook itself runs with IF clear.
Consequently no partially acknowledged IRQ or global dispatch state is left
active while another thread executes. Other threads may receive IRQs while an
older acknowledged IRQ-return frame is suspended.

All scheduler and PMM/VMM stack mutations execute with local IF clear. The switch
also runs with IF clear; resumed cooperative calls restore their own saved IF,
new trampolines enable IF, and IRQ returns restore interrupted RFLAGS. Yield and
block reject IF-clear callers, including ordinary IRQ handlers and irqsave lock
holders. They also reject a nonzero per-thread preemption-disable depth.

The per-thread counter is distinct from interrupt masking and spinlock ownership.
Nested preemption disable leaves IRQ delivery/time active; quantum expiration
stays pending until the outermost enable with IF set or an eligible IRQ return.
Do not yield/block/exit while preemption is disabled. Do not invoke scheduling
from NMI, machine-check, exception paths, or IRQ handlers. This is a single CPU
contract, not an SMP synchronization design.

Idle reaps, disables IRQs, and uses the existing atomic STI/HLT operation. An IRQ
return selects any newly READY normal thread immediately when idle is current.
Idle is never included in normal round-robin competition. Bootstrap blocks
permanently after verification so idle becomes the final execution context.

Exit marks TERMINATED and switches away without freeing the active stack.
Explicit reaping and idle reclaim only non-current terminated ordinary slots,
unmap their sixteen leaves, return their sixteen PMM frames, and clear the record.
Bootstrap/idle stacks cannot be exited or reaped. There is no join API yet.

## Verification

Boot self-tests first run with timer scheduling disabled: three workers each
perform 10,000 iterations with 32 volatile stack-local sentinels and yields.
Only after these pass is timer scheduling enabled. Tests cover block/wake,
duplicate wake rejection, stale IDs, and 100 create/return/terminate/reap cycles
with exact PMM recovery. Three CPU-bound workers execute without voluntary yield
for at least 3,200 PIT ticks. Two run compiled arithmetic; the third holds live
GPR sentinels in assembly and checks them throughout asynchronous interruptions.
Every worker must progress. Monotonic nanoseconds are checked during stress.
Nested preemption disable is exercised over twelve delivered ticks. A test-only
timer deadline wakes blocked bootstrap after eight ticks, proving idle HLT/wake.
The deadline is cleared before tests finish; no general sleep facility is added.

`Smoke.ps1` requires every scheduler PASS marker and minimum tick/switch/yield/
preemption/idle counts, in addition to all old checks. Its default timeout is
90 seconds to accommodate the 32-second scheduler test and extended timer test.
`Phase2.ps1` transitively runs the entire Phase 1/0 suite and preserves evidence.
`Phase3.ps1` provides the same complete run under a Phase 3 entry point.

## Limitations and deferred hardening

Fixed capacity; no heap, priorities, SMP, userspace, join, timed blocking, TLS,
or floating-point context support. Caller-owned entry arguments must outlive their
use. Wake is explicit; callers must coordinate condition checking and blocking
to avoid wake-before-block races. The minimal API does not supply wait queues or
an atomic condition/wait primitive. VMM page tables are retained, not leaked per
thread cycle. Direct-map aliases remain writable/NX under existing Phase 1 policy;
guards protect stack virtual ranges, not accesses through physical aliases.
Future work may add upper guards, stack poisoning/high-water checks, capacity/OOM
fault injection, isolated guard-fault tests for ordinary threads and FP state
when the ABI permits it. Hardware outside QEMU has not been exercised.
