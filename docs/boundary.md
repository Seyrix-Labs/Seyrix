# Kernel and user-space boundary

Status: planned. Phase 0 runs only a single boot CPU in ring 0.

User processes will have private address spaces and ring 3 execution. Kernel
pages must remain supervisor-only; executable mappings must not be writable by
default. User programs cannot access port I/O, physical memory, or privileged
instructions. Driver authorization must be explicit.

Syscalls will be the primary controlled transition. User pointers are untrusted:
validate ranges and overflow, check mapping permissions, copy through fault-aware
helpers, and never retain raw pointers across blocking operations. Handles and
file descriptors reference kernel-owned objects with defined lifetimes. Validate
permissions on each operation, not only at handle creation.

The planned kernel returns structured status/results. libc translates native
errors and contracts to POSIX return values and thread-local `errno`. Wine will
be a user-space client of those facilities, never a kernel component.

Phase 0's panic stops the boot CPU; it is not an SMP panic implementation, user
exception handler, or recovery mechanism. Those guarantees require later work.
