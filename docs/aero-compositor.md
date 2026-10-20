# Aero native desktop

Phase 9B extends Aero's Phase 9A Ring 3 compositor into Seyrix's interactive
window manager. Aero is Seyrix's only desktop environment. Chroma is
permanently discontinued.

The compositor and clients are freestanding C programs built as static ELF64
ET_EXEC files. The compositor owns the existing graphics lease and IPC
channels. The kernel does not manage windows or composite pixels. No GPU,
shared surface, raw device interface, or new Ring 0 privilege is used.

## Process and capability model

The shell starts `aerocomp` through the ordinary spawn path, which carries the
existing graphics capability grant. The compositor queries the validated
display format and dimensions, creates one 128×64 XRGB8888 output surface, and
starts `/bin/aero-one` and `/bin/aero-two` with `spawn_ipc`.

Each child receives only its moved private IPC endpoint and no graphics
capability. Both apps check that `gfx_acquire()` returns `-ACCESS`. Apps own
private pixel arrays in separate address spaces. IPC copies bounded messages;
no app can read another app's pixels, set global focus, or change stacking
order. The compositor assigns each window ID, position, stack order, focus,
and state.

The demo starts two overlapping 320×180 client windows. The compositor accepts
client buffers up to 640×360 and displays at most two windows. Each window owns
a bounded client pixel array. The compositor uses a single 32 KiB composition
tile, not a framebuffer-sized buffer. The tile renderer supports displays up
to 4096×2160 while keeping the kernel surface limit at 128×64 and four surface
slots.

## Coordinates, rendering, and damage

Window and pointer positions use absolute framebuffer-relative desktop
coordinates. Hit tests and rectangle calculations use widened signed
arithmetic before clipping. The compositor clips all changed regions to the
display and client buffers before indexing pixels. Client content can extend
across many composition tiles and overlapping windows can have different
sizes.

For each damaged tile, the compositor paints the background, then visible
windows from bottom to top, then the cursor. Moving, resizing, focusing,
minimizing, restoring, fullscreen changes, and closing redraw affected old and
new regions. Each client pixel message damages only its corresponding content
region; overlapping content is recomposed from the window stack. Fullscreen
uses a full-display damage pass. All rendering remains deterministic software
work bounded by the 128×64 output tile.

The renderer draws square corners. Rounded corners remain a future visual
feature. It does not measure or claim a frame rate.

## Window movement, resizing, and focus

A left press on a title bar raises and focuses that window, then stores the
pointer-to-window offset. Pointer movement preserves that offset. Dragging can
move a window partly offscreen, but keeps at least 32 title-bar pixels visible
and clamps the title bar vertically to the desktop.

The eight border and corner handles resize a window. Interactive client sizes
are bounded to 96×64 through 640×360. The compositor preserves the opposite
edge where possible and clips the result to the display. During a resize, the
current client buffer is scaled to the new content region. Clients that
negotiate resize support receive the final dimensions after button release.

Clicking a window raises it above covered windows. Only the focused visible
window receives keyboard presses. Tab cycles visible windows. Minimized
windows do not receive ordinary focus or input. Mouse events go only to the
topmost window under the pointer and use client-relative coordinates.

## Window controls

The title bar has red close, yellow minimize, and green fullscreen controls.

- **Red:** The compositor sends `CLOSE_REQUEST` to the app. A cooperative app
  responds with `CLOSED` and exits. A channel disconnect or user fault removes
  the window and reclaims the app's resources. The compositor does not kill a
  process through a privileged mechanism.
- **Yellow:** The compositor hides the live window and transfers focus. Press
  F9 to restore the most recently minimized window and focus it. A future Dock
  will provide the normal restore interface.
- **Green:** The window fills the desktop display. The renderer scales the
  existing client buffer to the full content region and preserves the prior
  geometry. The title bar remains visible so green can restore that geometry.
  This is an interim fullscreen state, not a separate Space.

The demo clients also use Escape to request their own orderly closure. Aero
Two's F12 handler deliberately faults that process for crash-containment tests.

## IPC protocol version 1

Transport uses the existing copied `ipc_message` record: version 1, a
256-byte payload, and a 272-byte record. Aero payloads carry protocol version
1 and fixed-width fields. The compositor validates transport headers, exact
control-message sizes, capabilities, app and window IDs, pixel offsets and
counts, resize serials, dimensions, reserved fields, and exact pixel-message
lengths before changing state.

| Message | Direction | Payload and effect |
| --- | --- | --- |
| `REGISTER` / `REGISTERED` | app ↔ compositor | Establishes the private channel and app ID. The former reserved field now carries capability bits; zero remains valid for older Phase 9A clients. |
| `CREATE` / `CREATED` | app ↔ compositor | Requests client dimensions; response supplies a compositor-assigned window ID. |
| `PIXELS` | app → compositor | Window ID, flat pixel offset, and up to 60 XRGB8888 pixels. Each span must fit the current client buffer. |
| `READY` | app → compositor | Marks the initial client image ready. |
| `FOCUS` | compositor → app | Reports whether the assigned window owns keyboard focus. |
| `KEY` | compositor → app | Sends a keyboard usage and press state only to the focused app. |
| `MOUSE` | compositor → app | Sends a hit-tested client-relative mouse event. |
| `CLOSE_REQUEST` / `CLOSED` | app ↔ compositor | Supports both app-requested and compositor-requested orderly closure. |
| `RESIZE` / `RESIZE_ACK` | compositor ↔ app | Negotiated client resize. Each 16-byte payload carries version, dimensions, window ID, and a serial. |

`REGISTER` capability bit `AERO_CAP_RESIZE` (`0x00000001`) enables `RESIZE`.
The app sends a matching `RESIZE_ACK` before sending pixels for the new
dimensions. FIFO delivery keeps earlier pixel messages valid under the old
dimensions. The compositor validates the serial and exact requested geometry
before switching the accepted client buffer size. Older clients with no
resize capability still work; the compositor scales their fixed buffer during
geometry changes.

Each client may create one compositor-assigned window. The protocol carries no
application pointers. The compositor masks the unused high byte of each XRGB
pixel. A malformed message disconnects that app and removes its window without
affecting the compositor or other client.

## Blocking, lifecycle, and recovery

The event loop uses `gfx_wait_any_set()` to atomically wait for graphics input
or either private app endpoint. It blocks while idle rather than polling.
Client sends are nonblocking so a stopped or full client queue cannot stall
input. A disconnected channel is retired after queued messages drain. The
compositor reaps terminated children with `wait_nonblock()`.

After both clients exit, the compositor releases and reacquires the graphics
lease, verifies all four surface slots and the `-NOSPC` limit, and checks that
IPC endpoints, handles, queued messages, and waiters are reclaimed.

## Build and verification

Build the Aero demo image at the canonical ISO path and run Phase 9B acceptance:

```powershell
./scripts/Build-Phase9A.ps1
./tests/Phase9B.ps1
```

To launch Aero interactively in a visible QEMU SDL window, use the existing
Aero-enabled ISO:

```powershell
./scripts/Run-Aero.ps1
```

The launcher prints its complete QEMU command and starts q35/TCG with the same
xHCI controller, USB keyboard, and USB mouse used by the automated tests. At the
Seyrix shell, enter `aerocomp` to start the desktop. If the ISO is missing, run
`./scripts/Build-Phase9A.ps1` first.

The acceptance runner executes deterministic host tests, the Phase 8F graphics
and wait regressions, the Phase 8G IPC regressions, and the actual compositor
in BIOS QEMU at 64, 128, and 256 MiB plus UEFI at 128 MiB. QEMU uses one vCPU,
q35/TCG, a virtual xHCI keyboard and mouse, and no physical disks. QMP
screenshots receive independent pixel checks for overlap, traffic-light
controls, focus isolation, dragging, resize notification, fullscreen,
minimize/restore, and crash containment. Evidence is recorded under
`build/verification/phase9b-final/`.

Physical graphics and input hardware remain untested. The compositor supports
two demo clients; it does not include app discovery, a Dock, menu bar, desktop
switching, rounded corners, animations, or GPU acceleration.
