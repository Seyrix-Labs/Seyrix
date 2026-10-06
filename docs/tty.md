# TTY

Phase 5C has one permanent system TTY. Normal process creation installs a reserved
stdio capability: fd 0 reads, fd 1 and 2 write. These handles occupy no VFS pool
slots. Close and seek on reserved descriptors return BADF. No kernel pointers
cross the ABI. Regular VFS descriptors still begin at 3.

The framebuffer backend reuses the owned, validated aperture and bitmap renderer.
Cells are 12 by 16 pixels; bounds derive from display dimensions. Newline resets
the column, carriage return resets the column, backspace erases the preceding
cell, and scrolling shifts complete rows. A dedicated clear syscall resets the
screen and cursor. Serial is an independent diagnostic mirror; absent COM1 does
not disable framebuffer output.

Canonical editing retains at most 255 characters plus newline. Backspace on an
empty line has no effect. An overlong line is discarded on Enter with a message
and delivers an empty line. Enter commits one line. Input received while that
completed line remains unread is discarded. Small reads consume a prefix and
retain the remainder. Zero-length reads return zero without blocking.

A single reader publishes its scheduler thread ID with interrupts disabled and
blocks atomically. Enter wakes it. No userspace polling or allocation occurs.
The input worker performs editing and echo outside IRQ context.

TTY state and both line buffers have permanent kernel lifetime. The active reader
is represented only by monotonic thread ID plus numeric PID. Process termination
clears its reader registration before scheduler cancellation, so a later reader
cannot inherit a stale wait. Single-reader contention returns INVAL. There are no
per-process TTY heap objects to release.
