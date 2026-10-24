# Native display API

Phase 9G.1 adds syscall 26, SEYRIX_SYS_DISPLAY, without changing syscall ABI
version 1 or syscall 22 (GFX_*). Register arguments are RDI=operation,
RSI=primary opaque handle, and RDX=request pointer. RAX returns zero, a positive
result, or a negative Seyrix error.

Every request starts with an 8-byte header:

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | uint32_t | total structure size |
| 4 | uint16_t | structure version, currently 1 |
| 6 | uint16_t | flags, currently zero |

Known structure size is the minimum accepted size. The kernel accepts up to
256 bytes, requires every extension byte and reserved field to be zero, and
copies the full validated request before using it. Output structures retain the
caller size and zero-fill extensions. Unknown versions return
-DISPLAY_ERR_NOTSUP; short, oversized, or nonzero-reserved structures return
-SEYRIX_ERR_INVAL.

## Operations

| Operation | Structure size | RSI | Result |
| --- | ---: | --- | --- |
| DISPLAY_ENUM_DEVICES | 56 | ignored | one device by input index; total reports count |
| DISPLAY_ENUM_OUTPUTS | 96 | device handle | one output by input index; total reports count |
| DISPLAY_QUERY_OUTPUT | 80 | output handle | output state, first mode, generation, capabilities |
| DISPLAY_ENUM_MODES | 64 | output handle | one mode by input index; total reports count |
| DISPLAY_QUERY_CAPS | 64 | device, output, or session handle | capability bits and hard limits |
| DISPLAY_SESSION_ACQUIRE | 32 | output handle | input mode handle and generation; output session handle |
| DISPLAY_SESSION_RELEASE | 8 | session handle | quiesce and release session resources |
| DISPLAY_BUFFER_CREATE | 40 | session handle | input layout; output buffer handle and byte size |
| DISPLAY_BUFFER_COPY | 32 | session handle | buffer handle, source address, and exact byte size |
| DISPLAY_BUFFER_DESTROY | 16 | session handle | destroy an unused buffer |
| DISPLAY_PRESENT | 40 | session handle | buffer, mode generation, sync policy; output sequence |
| DISPLAY_BUFFER_QUERY | 56 | session handle | layout, byte size, state, and last sequence |
| DISPLAY_EVENT_POLL | 80 | session handle | return one event or zero when empty |
| DISPLAY_EVENT_WAIT | 80 | session handle | wait for one event; zero timeout means indefinite |

Exact field order and C types are defined by
kernel/include/seyrix/display_abi.h. Enumeration index, counts, handles,
generations, dimensions, formats, and timing values use fixed-width integers.
Refresh numerator and denominator are both zero when timing is unknown.

## Handles and ownership

Handles encode type in bits 63–56, a zero-based 24-bit slot in bits 55–32, and
a 32-bit generation in bits 31–0. Mode slots combine output slot and mode
index; their generation is the output mode generation. A deleted slot advances
generation. A slot is retired instead of wrapping after generation UINT32_MAX.

Devices own outputs. Outputs own their mode list and one exclusive session
lease. Sessions store the owner PID, output slot, acquired mode generation,
event queue, and byte quota. Sessions own up to three buffers. Buffers own
their page lists and never retain a process pointer or user pointer.

The Display Core lock protects object tables, leases, handles, state, event
queues, and accounting. User copies, page allocation, page clearing, page
release, and backend callbacks run outside that lock. A backend may borrow the
kernel-owned physical page list only for the duration of its synchronous submit
callback; the Core keeps the buffer pages allocated until the backend explicitly
reports safe reuse or successfully quiesces. Backends report the released old
buffer separately from host resource destruction. Generic command completion
does not prove safe buffer reuse. Process exit revokes access first; deferred
process reaping then quiesces the backend and frees buffers before destroying
the process address space. If quiesce fails, the process slot and buffers
remain retained.

Kernel backends can publish a device and its first output atomically with
`display_register_device_output`; failure to reserve either slot leaves both
object tables unchanged. `display_register_device_outputs` provides the same
all-or-nothing publication for a device's bounded output set. Each output keeps
its own mode generation, exclusive session, pending-submission state, byte
quota, and active buffer. Completion callbacks carry the output handle, so a
completion from one output cannot retire another output's buffer. Output-local
disconnects advance only that output's generation; a device-wide reset marks
all outputs uncertain and disconnected.

Session release calls backend quiescence before buffers become reusable.
VirtIO-GPU keeps each output's resources and DMA backing ledger separate while
serializing commands through the device's shared control queue. Releasing one
output's session clears and retires only its resources; a queue, fence, or
device reset failure remains shared and disconnects every output. The kernel
retains or quarantines backing pages until a detach completion or device-wide
quiescence makes reuse safe. A disconnected or uncertain output cannot submit
again until a separately defined recovery path is available.

## Buffers and presentation

The initial format is XRGB8888. Width is at most 1280 and height at most 1024.
Stride must be at least width times four, divisible by four, and at least the
selected mode stride. The 5 MiB per-buffer byte limit takes precedence over
maximum dimensions. The kernel checks stride times height before allocation and
rejects larger payloads. Therefore, a padded stride that pushes a
1280-by-1024 buffer above 5 MiB is rejected safely.

The initial lifecycle is:

FREE -> WRITING -> READY -> QUEUED -> ACTIVE -> RETIRED -> FREE

Copy faults return the buffer to FREE. Backend rejection returns a queued
buffer to READY only when the backend confirms it did not retain ownership.
An accepted submission remains QUEUED until its backend callback reports
completion. The callback marks the new buffer ACTIVE; it marks the previous
buffer FREE only when the callback explicitly names that buffer as released.
Disconnected outputs or uncertain completion place backend-owned buffers in
UNCERTAIN; session teardown frees them only after backend quiescence.

Phase 9G.1 supports immediate, unsynchronized submission only. The mock
backend advertises copy submission, but never advertises VBlank, synchronized
presentation, or hardware page flipping. It does not connect to or seize the
Limine framebuffer.

## Security, limits, and errors

The syscall requires PROCESS_CAP_DISPLAY (bit 32). PROCESS_CAP_ALL remains 31,
the initial shell retains its existing grant, and child inheritance does not
include display access. Phase 9G.1 grants no normal process the new bit.
Test-only mock registration, fault injection, and privileged synthetic-process
access compile only in the isolated -DisplayTest profile and host test DLL.

Initial bounds are four devices, eight outputs, 16 modes per output, four
sessions, three buffers per session, 10 MiB allocated per session, 16 MiB
global allocated storage, eight pending submissions globally, one pending
submission per output, and 32 events per session. Output storage is bounded at
16 MiB for ABI v1 and 96 MiB for ABI v2, alongside the existing session and
global limits. Allocation accounting uses page-rounded bytes and preserves an
8 MiB free-PMM reserve. Display buffers use kernel-owned PMM pages. The ABI
exposes no physical address, MMIO mapping, DMA buffer, command queue, or GPU
command stream.

The core uses existing SEYRIX_ERR_* values for common failures. Additional
errors are DISPLAY_ERR_STALE (1001), DISPLAY_ERR_NOTSUP (1002),
DISPLAY_ERR_DISCONNECTED (1003), DISPLAY_ERR_TIMEOUT (1004),
DISPLAY_ERR_CANCELED (1005), and DISPLAY_ERR_UNCERTAIN (1006).
Event-queue overflow sets a sticky uncertainty state and reports a synthetic
DISPLAY_EVENT_OVERFLOW after queued events drain. The session cannot submit
more frames and must be released.

The ordinary production build links the Phase 9G.2 VirtIO-GPU 2D backend, but
registration and activation remain default-off. The pinned BIOS/q35/TCG profile
requires an explicit fw_cfg opt-in and an exact, bounded Ed25519 authorization
from the host evidence verifier, bound to the guest's fresh RDRAND challenge,
run identity, firmware/QEMU hashes, PCI ownership, framebuffer, and the
`virtio-gpu-2d-init` operation. After verification, the guest rechecks live PCI
identity, BAR bases and extents, Command state, framebuffer ownership, and the
PCI capability layout immediately before enabling the transport and queues.
Phase 9G.5D verified default-off, timeout, forged-signature rejection, and
successful transport activation plus display-info/EDID queries in this profile.
It did not exercise resource creation, buffer submission, or scanout changes.

Phase 9G.5E preserves the v1 initialization-only grant and adds signed
authorization protocol v2 operations selected by the QEMU fw_cfg file
`opt/org.seyrix/virtio-gpu/authorization-scope`: `resources-v2` permits bounded
2D resource operations, while `scanout-v2` permits those resource operations
and a separately gated scanout experiment. The production command boundary
checks the grant for every 2D command. `SET_SCANOUT`, including the clear
operation, also requires completion of the resource-only checks, a host QMP
preflight approval, and the dedicated test resource ID. Generic Display Core
prepare/submit callbacks remain disabled from before v2 output registration
through the rest of that boot. This does not change the Display Core ABI and
does not enable general compositor presentation. Phase 9G.5E passed resource
creation, pinned backing attachment, bounded transfers/flushes, detach and
destruction, then a separate headless QEMU output experiment while Standard
VGA remained pixel-identical. The experiment verifies QEMU's virtual output;
physical monitor presentation and VBlank remain unverified. See the
[Phase 9G.5E engineering report](latest-2026-10-23-phase9g5d.md) for evidence
and limits.

The isolated `-VirtioGpuTest` QEMU profile separately exercises the fuller 2D
lifecycle. The driver uses modern VirtIO PCI, a split control queue, XRGB8888
buffers, and the OASIS 1.4 resource protocol. It keeps Core-owned pages
allocated through `RESOURCE_ATTACH_BACKING` and `TRANSFER_TO_HOST_2D`, then
requires a fenced `RESOURCE_DETACH_BACKING` response before treating those
pages as detached. The old Core buffer is released only after the next
`SET_SCANOUT` has completed. `RESOURCE_UNREF` destroys the host resource
separately; an uncertain resource destruction remains tracked until device
reset. A generic VirtIO fence means command processing completed and does not
signal hardware VBlank. No physical GPU is probed or handed off.

The existing Limine framebuffer, graphics lease, `GFX_PRESENT`, Aero
compositor, console, early boot output, and panic output remain on their
existing paths.

Phase 9G.6A adds host-side two-output foundation support to the Display Core
and VirtIO-GPU backend. It does not authorize or establish two-output QEMU
resource or scanout behavior; that validation requires a separate exact-scope
signed grant and successful host preflight.
