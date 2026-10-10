# Buffered framebuffer console

The existing framebuffer interface is retained. `framebuffer_console_put`
remains immediately visible; `framebuffer_console_write` accepts an ordered
batch. TTY now submits its existing 256-byte syscall staging chunks as batches.
No framebuffer mapping, PAT, MTRR, storage predicate, IRQ owner, scheduler
policy or DMA interface changes.

The console owns a bounded character-cell ring, reserved once at
`framebuffer_owned` after PMM and owned paging are ready, before IRQ setup.
The selected dimensions determine its capacity: 2,000 history rows plus the
viewport height plus one current row. Each cell is four bytes: ASCII,
foreground palette index, background palette index, attributes (bit 0
reverses colors). The sixteen-entry palette uses validated framebuffer RGB
masks. Ordinary output retains the existing 230-gray-on-black 5x7 font at
scale two (12x16 cell). Glyph rows are indexed once during initialization.

For C columns and R rows, history consumes `(2001+R)*C*4` bytes and the
viewport cache consumes `R*C*4` bytes. One contiguous PMM reservation contains
both, rounded up to 4 KiB pages, with no subsequent growth or allocations.
These are ordinary RAM pages using existing writable, supervisor, NX HHDM
mappings, verified before use; no new virtual mappings or caching changes.
They remain owned for kernel lifetime and are included in the PMM baseline
before scheduler/storage/interactive resource-recovery tests. Allocation
failure halts with a diagnostic, rather than using an unsafe pointer or
silently losing the requested history guarantee. Early framebuffer painting
works independently before this reservation.

Maximum existing layout limits are 16,384 pixels in each dimension: at most
1,365 columns and 1,024 rows. The theoretical reservation ceiling is
22,110,208 bytes (5,398 pages), even before applying the layout's stricter
64 MiB aperture limit. Model metadata, validity flags, glyph rows and palette
add 3,072 bytes; metrics, lock and scalar state add less than 256 bytes.
The complete bounded renderer budget is below 21.1 MiB at the theoretical
maximum. Normal selected dimensions reserve much less:

| Resolution | Columns x rows | RAM pages | Buffers + metadata/tables |
|---|---:|---:|---:|
| 1024x768 | 85 x 48 | 175 | 719,872 bytes |
| 1280x800 | 106 x 50 | 218 | 896,000 bytes |

The initial maximum-size static BSS experiment prevented Limine's UEFI high
memory allocator from loading the kernel at 128 MiB. A captured pre-kernel
panic proved this. Reserving bounded buffers from PMM at owned-paging boot
avoids that bootloader contiguous-load requirement, without allocating from
output, keyboard or interrupt paths. Host tests reserve their own arrays.

No framebuffer shadow raster or heap is used. Keyboard retains its existing
128-byte FIFO. Benchmark working buffers fit the existing kernel stack; its
optional worker is created using the existing thread lifecycle outside IRQ
context, temporarily owning the existing 16-page (65,536-byte) guarded kernel
stack, released on reap. `reserved_bytes` reports pages plus metadata/tables;
scalar counters and locks are within the additional small budget above.

History positions are monotonic row numbers indexed modulo the selected ring capacity.
A console line is a width-sized cell row, created by a hard newline or soft
wrap. A long diagnostic record occupies several retained console lines.
The selected ring retains at least 2,000 completed rows behind the live
viewport, plus its current row. Clearing resets
history and cursor, as an explicit shell action. New output while reviewing
does not change the review position unless that row is overwritten: then the
position advances to the oldest remaining row. No output is diverted into
the old viewport. End returns to live output; Page Down at the live boundary
retains review mode until End.

Dirty flags select candidate rows. A displayed-cell cache compares their
final values and paints only changed cells. Scrolling changes ring/view
indices; it never copies or reads framebuffer pixels. Each dirty cell compares
its cached previous glyph/colors with the new glyph/colors, and writes only
pixels whose final color changed. An invalid cache forces every pixel to be
painted. This avoids repeatedly writing unchanged black backgrounds. Stores
use aligned volatile 32- or 16-bit accesses where valid. RGB24 and unaligned
pitches use byte stores. Pixel bounds
checks remain; row padding is never overwritten. Explicit clear also paints
partial bottom/right cells. One sfence completes each painted batch. There
is no per-character memory barrier and no unsupported cache mode.

IRQ-saving console spinlock serializes complete write batches, rendering and
navigation, including concurrent kernel writers. The current single-CPU
kernel cannot interleave those operations; the atomic lock also serializes
host concurrent tests. It is nonrecursive and must not be called from NMI.
There is no allocator, scheduler wait, sleep or disk operation while held.
Rendering still masks local interrupts for the duration of a batch; removing
device reads and redundant pixels reduces that interval, but hardware must
validate its remaining latency. Serial mirroring retains the existing TTY
semantics and can still dominate output with an active slow UART. `log_text`
remains serial-only; existing explicitly visual kernel diagnostics continue
using the framebuffer API. Early boot checkpoint/probe painting remains
independent of the initialized model and console lock.

Wrapping is delayed until the next printable character, so exact-width text
followed by newline advances once. CR resets the column and pending wrap.
Tab advances to the next eight-column stop, wrapping if needed. Backspace
erases the previous cell, including a pending right-margin character or a
previous retained row; it never crosses the oldest retained row. Unsupported
control characters are ignored as before. Cursor positions are logical;
there was no visible blinking cursor in the original renderer.

PS/2 E0 navigation and USB HID usages map to negative-byte events in the
existing FIFO. The keyboard worker consumes them before TTY stdin processing.
PS/2 make/break, left/right Shift, caps and E1 Pause are maintained; extended
Print Screen fake-shift bytes cannot modify Shift state. Existing ASCII
layout translation is unchanged. USB held-key deduplication is unchanged.
Ordinary unshifted arrow keys retain their previous ignored behavior; TTY
has no cursor-movement editor. Home/End had no editing semantics in either
input path, so plain Home/End implement the requested history controls.

| Key | Action |
|---|---|
| Page Up / Page Down | One viewport backward / forward |
| Shift+Up / Shift+Down | One retained row backward / forward |
| Home | Oldest retained row |
| End | Live output and live-follow mode |

`consolebench` is an additive syscall (15) and shell command, with no ABI
renumbering. It runs in a kernel worker so keyboard/scheduler activity can
continue between render batches. It benchmarks deterministic output without
any storage calls. `consolehistory` writes 2,100 numbered diagnostic records
through ordinary userspace stdout, also without storage calls. The benchmark
does not assert physical success or change authorization policy.
