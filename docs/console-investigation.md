# Console investigation (before optimization)

Source audit, 2026-10-09. Physical symptom is reported by the operator;
no physical timing trace is available yet.

`framebuffer_console_put` clears 192 pixels per printable character using
volatile byte stores, scans the font twice, then paints foreground pixels
over the cleared cell. At 32 bpp this is at least 768 framebuffer byte
stores per character. Every bottom-row advance copies `(rows-1)*16*pitch`
bytes using one volatile device read and one byte store per byte, then
clears the last row. At 1024x768 this copies 3,080,192 bytes per scroll.
This is the strongest evidenced mechanism for the hardware slowdown:
repeated multi-megabyte reads and byte stores into device memory.

`vmm_map_device_page` selects a verified existing UC PAT entry; it never
changes PAT. Framebuffer ownership, NX, supervisor-only pages and inherited
boot mappings are validated. UC device reads cannot benefit from RAM cache.
No evidence establishes a safe WC alias or effective MTRR combination, so
this work preserves all mappings and PAT/MTRR state. Existing early paints
use sfence. Normal console has no per-character fence.

TTY holds local IRQ exclusion over the entire write and serial mirror.
Kernel currently uses one CPU; IRQ exclusion serializes writers but long
device copies delay input and timer service. `log_text` is serial-only;
several hardware diagnostics separately call framebuffer_console_put.
COM1, when present, polls synchronously at 115200 baud (including CRLF).
Absent COM1 returns immediately after initialization detects absence.
Serial throughput is a separate possible bottleneck; rendering benchmarks
must exclude the serial mirror and report that limitation.

Userspace print writes whole strings; integers and echo separators can
issue single-character syscalls. Kernel tty_syscall stages in 256-byte
chunks, but rendering is still per character. There is no retained cell
model, glyph cache, dirty tracking or history. Tab is one space, wrapping
is immediate (an exact-width line followed by newline advances twice).
Pixel bounds and layout/pitch checks already protect the aperture. The
immediate right-margin wrap followed by newline also doubles advances for
exact-width diagnostic records, amplifying device copies in that workload.

PS/2 discards E0 sequences and Pause's remaining five bytes. Shift and caps
are tracked. USB boot reports deduplicate held usages and translate ASCII;
navigation usages are ignored. TTY edits append/backspace only; Home/End
and arrow keys currently have no shell-editing semantics. Plain Home/End
can therefore implement the requested history controls without displacing
an existing editor action. Keyboard IRQ producers enqueue into a bounded
128-entry FIFO; a worker performs TTY processing.

Optimization target: bounded RAM cell/history ring, cached glyph lookup,
single-pass final cell painting with aligned native-width pixel stores,
dirty viewport comparisons and batched writes. Scrolling rotates history
indices and renders changed cells from RAM, never reads framebuffer memory.
Early diagnostics remain independent. QEMU TCG emulates device memory and
does not reproduce physical UC bus latency: real-hardware acceptance must
remain pending even if QEMU measurements improve.

Existing uncommitted AHCI/model/header/tests changes are operator work and
are excluded from this console patch. Destructive regression scripts and
Phase7D acceptance-image generators are not authorized to run.
