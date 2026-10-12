# Phase 8F design

One display lease belongs to one live PID. Monotonic nonzero tokens and surface
handles are never reused; exhaustion refuses allocation. Acquisition requires
the existing stdio capability. Terminal output continues updating retained cells
but framebuffer pixel stores are gated during the lease. Release or completed
process termination invalidates surfaces and events, clears the aperture and
redraws terminal history under IRQ exclusion.

Four surface descriptors refer to private user RAM, with dimensions at most
128 by 64 and tightly packed XRGB8888 stride. No backing frames are allocated by
the kernel. Presentation copies the entire bounded surface into a 32 KiB static
staging buffer before any pixel store. Invalid pointers cannot partially paint.
Signed placement clips against the display. Conversion uses existing validated
RGB masks. Tiles allow full-screen drawing within the unchanged 4 MiB budget.
This is tile presentation, not atomic full-frame swap or vertical synchronization.

Input uses 128 fixed events, monotonic sequences, absolute clamped pointer state,
three buttons and raw USB HID key transitions. Queue overflow drops newest and
counts losses; after queued events drain, a resynchronization event exposes
current pointer/buttons and cumulative dropped count. USB boot mice use exactly
three boot bytes; short transfers of other lengths are rejected. Disconnect
releases held device state and reports device kind. One boot pointer is supported
at a time, avoiding ambiguous combined button state. USB keyboard transitions
are delivered before character translation; translation reaches the terminal
only outside graphics mode. No allocation occurs in IRQ input paths.

All operations remain bounded, nonblocking and serialized by the existing
single-vCPU IF-clear syscall/IRQ model. Physical portability, SMP, generic HID
report descriptors, wheel events, compositor and IPC remain outside scope.
