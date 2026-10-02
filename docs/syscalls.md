# Planned syscall architecture

Status: planned; no syscall instructions, tables, or user-space ABI implemented.

Use x86-64 `syscall`/`sysret` where safe, with `iretq` for return cases that cannot
safely use `sysret`. The entry path must immediately switch to a trusted per-thread
kernel stack, save user context, manage interrupt state, and validate return RIP,
RSP, flags, and canonical addresses. `syscall` does not switch stacks by itself.

Proposed native ABI: number in RAX, arguments in RDI/RSI/RDX/R10/R8/R9, result in
RAX, negative native error codes, RCX/R11 clobbered. This is a proposal, not Linux
binary compatibility. Publish versioned syscall numbers and shared ABI headers
only after user-space bring-up; never expose kernel structure layouts.

Start with exit, diagnostic write, and minimal mappings. Later add handles/file
descriptors, processes/threads, waits, synchronization, IPC, signals, filesystem,
sockets, and device APIs. Define blocking, cancellation, restart, and partial I/O
semantics before libc depends on them. Copy-in/out faults must return errors,
not crash the kernel. Tests should include malformed pointers and denied access.
