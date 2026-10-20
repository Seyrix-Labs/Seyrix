# Native graphics API

The Phase 8E ET_EXEC runtime remains unchanged. Include `<seyrix/graphics.h>`
from the native libc include directory. Syscall 22 uses RDI=operation,
RSI=lease token, RDX=argument; RAX returns a signed result or negative errno.
The existing six-argument syscall assembly supplies the normal native ABI.
Structures contain fixed-width integers, with no kernel or device pointers.

| Operation | Argument | Result |
| --- | --- | --- |
| 0 QUERY | User pointer to 24-byte `gfx_display`; token ignored | 0 |
| 1 ACQUIRE | Ignored | Positive lease token |
| 2 RELEASE | Ignored | 0 |
| 3 CREATE | User pointer to 24-byte `gfx_surface` | Positive surface handle |
| 4 DESTROY | Surface handle by value | 0 |
| 5 PRESENT | User pointer to 16-byte `gfx_present` | 0 |
| 6 EVENT | User pointer to 40-byte `gfx_event` | 1 event, 0 empty |
| 8 WAIT | Ignored | 0 when an event/recovery is available; blocks atomically |
| 9 CLOCK | Ignored | Monotonic diagnostic time in ns; validated TSC or PIT fallback |
| 10 RENDER_TIME | Application-measured render duration in ns | 0 |
| 11 DIAGNOSTICS | User pointer to 104-byte `gfx_diagnostics` | 0 |
| 12 FRAME_TIME | Application-measured cursor update duration in ns | 0 |
| 13 LATENCY_DIAGNOSTICS | User pointer to 336-byte `gfx_latency_diagnostics` | 0 |
| 14 EVENT_RECEIVED | Ignored | 0; mark software delivery after EVENT |
| 15 CURSOR_DONE | Ignored | 0; mark completed cursor presentations |

Only QUERY and ACQUIRE work without the calling PID's current token. Acquisition
requires the existing process stdio capability, inherited through the native
spawn path. This permits shell-launched programs; it is not a user identity or
permission system. A busy display returns -BUSY. Forged, stale or foreign leases
return -ACCESS. Invalid or stale surface handles return -BADF; four occupied
surface slots return -NOSPC. Unsupported dimensions, stride, format or user
address range return -INVAL. Bad descriptor or backing pointers return -FAULT.
No token/handle reuse occurs, including after release; counter exhaustion returns
-OVERFLOW. QUERY returns -NOENT when no validated framebuffer is available.

`gfx_display` fields are width, height, software format, maximum surface width,
maximum surface height and zero reserved word. It describes the public software
format, XRGB8888=1: each uint32_t is `0x00RRGGBB`; high byte is ignored.
Hardware 16/24/32-bit RGB masks remain private and presentation converts them.

`gfx_surface` contains uint64_t buffer followed by uint32_t width, height,
stride and format. The buffer is the application's private RAM, aligned to
four bytes. Width is 1–128, height 1–64 and stride must equal width*4. CREATE
validates arithmetic and the user address range but does not pin or map RAM.
The app must retain the buffer until DESTROY; PRESENT revalidates and copies
all backing bytes. A subsequently unmapped buffer returns -FAULT without any
pixel writes. No device aperture or physical address is returned or accepted.
The kernel has a fixed 32 KiB staging buffer, serialized with IRQ exclusion.

`gfx_present` contains uint64_t handle and signed int32_t x/y placement.
The whole surface is staged before drawing. Placement clips on all four edges,
including extreme signed coordinates. Entirely outside placement succeeds
without stores. The call completes before user code can modify its buffer on
the supported single-vCPU machine. Presentation is not a synchronized frame
swap, does not wait for vertical blank and may tear.

`gfx_pixel` and `gfx_rect` render into bounded tightly packed private buffers.
They clip signed coordinates and use 64-bit extent arithmetic. The caller must
provide width*height valid uint32_t elements; these C helpers do not validate
arbitrary pointers. The demo uses a static tile rather than its one-page stack.

`gfx_event` fields, in order: uint64_t sequence/dropped; uint32_t type/code;
int32_t x/y; uint32_t buttons/value. Sequence is globally increasing across
leases. Dropped is the cumulative loss count for the current lease. Pointer
coordinates are absolute and clamped to [0,width-1]/[0,height-1]. Buttons use
bits 0=left, 1=right, 2=middle. Event types:

* KEY=1: code is a USB HID usage, including modifiers 224–231; value is 1 for
  press, 0 for release. Duplicate report slots do not duplicate transitions.
* MOVE=2: updated absolute position, with current buttons.
* BUTTON=3: code is button index 0–2, value is press/release; buttons contains
  the resulting full button state. Movement precedes button changes within
  a report; button changes are ordered left, right, middle.
* DISCONNECT=4: code is KEYBOARD=1 or MOUSE=2. Held transitions are released
  first where tracked; pointer disconnect clears buttons.
* RESYNC=5: emitted on acquisition and after overflow drains. It provides
  current pointer/buttons and dropped count. Consumers must clear cached key
  state after loss; this version does not export a complete held-key bitmap.

The fixed queue holds 128 events. Adjacent MOVE events with identical button
state replace the tail with the newest absolute coordinates and sequence.
Every report's clamping is applied before coalescing. Button/key/disconnect
events and pending overflow are barriers. Sequence gaps from coalescing are
normal; the dropped counter counts overflow losses only. Overflow still drops
newest, then emits RESYNC after draining. An invalid EVENT destination does not
consume an event. EVENT remains nonblocking. WAIT registers a single waiter
under syscall IRQ exclusion and sleeps until delivery or lease revocation; a
second distinct waiter returns BUSY. Cleanup wakes and clears the waiter.
Sequence saturation refuses new events rather than wrapping.

`GFX_WAIT_ANY` (operation 17 on syscall 22) waits on the graphics event queue,
an owned IPC receive handle, or both. Pass `(GFX_WAIT_ANY, graphics_token,
ipc_handle, sources, 0, 0)`. `GFX_WAIT_GRAPHICS` is bit 0 and
`GFX_WAIT_IPC` is bit 1; `GFX_WAIT_SOURCES` selects both. A source not selected
must have a zero handle/token. The nonzero supported mask is bounded and
validated. The call returns the ready bitmask, including both bits when both
queues are ready. It does not dequeue a graphics event or IPC message; consume
each through its existing `GFX_EVENT` or `IPC_RECEIVE` operation.

The readiness check, graphics waiter slot and existing IPC receiver waiter slot
are coordinated with IF clear through `thread_block_locked()`. Event producers
enqueue before waking the registered thread. After any wake, the syscall removes
its registrations and checks both predicates again. Graphics overflow/resync
and device-disconnect events count as graphics readiness. A revoked graphics
lease returns ACCESS; a closed/moved IPC handle returns BADF; a disconnected IPC
peer returns PIPE after queued messages drain. If graphics is ready at the same
time the peer has disconnected with no queued message, graphics readiness is
returned first and PIPE is reported by the next wait. A competing graphics
waiter or exhausted bounded IPC waiter slots returns BUSY. No event is consumed
by readiness inspection.

DIAGNOSTICS snapshots queue high water, latest-sample age maximum, coalescing,
drops, delivered report interval extrema/count, presentation count/submitted
pixels, and presentation/render/frame duration maxima plus clock resolution.
Counters reset per acquisition. Render/frame durations are supplied by the
application, not independently verified CPU measurements. The diagnostic clock
uses invariant TSC only after capability and calibration checks, with 1 us output
granularity. Unsupported/unstable sources use delivered PIT periods (about 10 ms),
lose masked time and cannot resolve sub-tick work. Zero durations do not establish
zero latency. No scanout/vsync timestamp is available.

LATENCY_DIAGNOSTICS exposes clock resolution/TSC frequency (zero means PIT) and
ten fixed stage snapshots, each containing count, p50/p95 bucket upper bounds and
maximum. Histograms use powers-of-two microsecond buckets, not exact quantiles.
Nonempty PIT quantiles use UINT64_MAX for unresolved; empty stages have count 0.
EVENT_RECEIVED and CURSOR_DONE associate marks with the most recently delivered
mouse/button event. All three operations require the existing PID/token checks.
See [the native graphics API](native-graphics-api.md) for stage
boundaries, calibration assumptions and physical retest instructions.

Release, process exit, user fault and completed forced termination revoke all
descriptors and queued events, then restore the retained terminal and clear
partial edge cells. Worker-pinned termination retains the existing deferred
lifetime rule. No graphics frame allocation or storage ownership is involved.

USB boot keyboard and one boot mouse are supported. Mouse reports contain at
least the three-byte boot prefix, with only the three button bits; trailing
bytes are ignored, with no wheel or generic report parser.
Malformed reports preserve prior input state and are rejected. PS/2 remains
terminal-only and is suppressed during a lease. Only one boot input interface is configured per physical USB device; a combined
keyboard/mouse device is not guaranteed to expose both functions.
Multiple keyboards do not have
per-device identities in this ABI; applications must not assume independent
held-key state for the same usage across keyboards.

Build and run the independent application:

```powershell
./scripts/Build.ps1
./scripts/Build-App.ps1 -Source ./userland/apps/graphicsdemo/main.c -Output ./build/graphicsdemo.elf
./scripts/New-Image.ps1 -Phase8F
```

Use a QEMU xHCI controller with `usb-kbd` and `usb-mouse`, then enter
`graphicsdemo` at the shell. Move the mouse, click buttons and press Q to exit.
C demonstrates negative clipping. `graphicsdemo fault` tests user fault cleanup.
`graphicsdemo force` works only with the explicit `Build.ps1 -GraphicsTest`
fixture; its test-only operation 7 starts a kernel worker that cancels the owner
with status 125. Ordinary kernels return -INVAL for that operation. The normal
image retains its existing archive membership; `-Phase8F` adds the demo ELF.

Physical graphics/mouse portability is unverified. No compositor, window manager,
GPU acceleration, desktop theme, shared surface or Phase 8G interface is included.
