# Planned process and thread model

Status: planned; Phase 0 has no scheduler or multitasking.

A process will own an address space, credentials, file-descriptor table, signal
state, and references to threads. A thread will own execution context, scheduling
state, kernel stack, user stack, TLS, and per-thread signal mask. Represent object
lifetime independently of numeric identifiers to avoid stale-ID reuse bugs.

Bring up exceptions and timer handling before scheduling. Start on one CPU with
explicit runnable/blocked/exited states and a simple scheduler. Specify wakeup
and wait invariants before adding preemption or locks. SMP is a later milestone.

ELF64 loading must validate bounds, overflow, segment permissions and overlap,
map segments, zero BSS, and construct a defined initial stack. A native dynamic
loader in user space will later load shared libraries and resolve relocations.
Define TLS and thread creation ABI before pthreads support.

Later add spawn/exec, wait/reaping, process groups, signals, shared address-space
threads, POSIX fork semantics where feasible, and kernel-backed wait primitives
such as futex-like operations. Wine will require reliable thread synchronization,
timing and exception delivery; those requirements influence contracts, not Phase 0
implementation scope.
