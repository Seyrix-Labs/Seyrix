# Aero native desktop

Aero is Seyrix's only desktop environment. Chroma is permanently discontinued.
Phase 9C adds a Ring 3 desktop shell to the Phase 9B compositor: persistent
menu bar and Dock, a native application launcher, and compositor-owned
application lifecycle state.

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

The bounded application registry contains `/bin/aero-one` and `/bin/aero-two`.
The compositor can run either or both clients, launch them on demand, focus or
restore a running client's window, close it cooperatively, reap it, and launch
it again. Duplicate launch requests focus or restore the existing instance.
The launcher is a shell-owned popup; apps cannot add or impersonate registry
entries. Each window owns a bounded client pixel array. The compositor uses a
single 32 KiB composition tile, not a framebuffer-sized buffer. The tile
renderer supports displays up to 4096×2160 while keeping the kernel surface
limit at 128×64 and four surface slots.

## Desktop shell

The shell is statically linked into the Ring 3 compositor. It renders a
full-width top bar, centered bottom Dock, pop-up menus, launcher, and simple
native-drawn icons in the existing tiled software renderer. It allocates no
framebuffer-sized surface and uses no external icon assets. Shell hit testing
runs ahead of window hit testing, and shell chrome is composed after windows,
so windows cannot cover or receive clicks intended for these controls. The
window work area reserves space below the menu bar and above the Dock. Dragging
and fullscreen bounds respect that work area; fullscreen geometry is saved and
restored as before.

The Dock has launcher, Aero One, and Aero Two entries. It highlights the entry
under the pointer and shows an indicator while that application is running.
Clicking a running app focuses its visible window or restores its minimized
window. Closing or crashing an app clears its indicator after the process is
reaped. The launcher lists the two registered applications and supports mouse,
up/down selection, Enter, Escape, and outside-click cancellation. A failed
launch leaves the launcher open and shows a failure message.

The menu bar contains the Seyrix system menu, active app name, App and Window
menus, and a live count of running apps. System actions open the launcher,
focus the desktop, or request Aero shutdown. App actions focus or launch a
registered app, or request closing the active app. Window actions minimize,
restore the most recently minimized window, and cycle focus. Menus dismiss on
Escape or an outside click. Status deliberately contains no fabricated clock,
network, battery, or audio state; no live API for those values is present in
the current ABI.

Super+L opens the launcher. This uses the verified HID usage values for the
left/right Super key and `L`; Tab remains window focus cycling and F9 restores
the most recently minimized window. Escape dismisses an open launcher or menu
and does not exit fullscreen. The shell consumes its own shortcut and popup
input before it can reach an application.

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
topmost window under the pointer and use client-relative coordinates. Shell
popups and chrome have first claim on both pointer and keyboard input.

## Window controls

The title bar has red close, yellow minimize, and green fullscreen controls.

- **Red:** The compositor sends `CLOSE_REQUEST` to the app. A cooperative app
  responds with `CLOSED` and exits. A channel disconnect or user fault removes
  the window and reclaims the app's resources. The compositor does not kill a
  process through a privileged mechanism.
- **Yellow:** The compositor hides the live window and transfers focus. Press
  F9 to restore the most recently minimized window and focus it. The Dock also
  restores that app when its entry is clicked.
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
compositor reaps terminated children with `wait_nonblock()`. The two private
channels are the deliberate bounded wait set; no kernel wait-set or IPC ABI
change was required for the registered applications.

After both clients exit, the compositor releases and reacquires the graphics
lease, verifies all four surface slots and the `-NOSPC` limit, and checks that
IPC endpoints, handles, queued messages, and waiters are reclaimed.

## Build and verification

Build the Aero image at the canonical ISO path and run Phase 9C acceptance:

```powershell
./scripts/Build-Phase9A.ps1
./tests/Phase9C.ps1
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

The acceptance runner executes deterministic shell and Phase 9B host tests,
the Phase 8F graphics and wait regressions, the Phase 8G IPC regressions, and
the actual compositor and native clients in BIOS QEMU at 64, 128, and 256 MiB
plus UEFI at 128 MiB. QEMU uses one vCPU, q35/TCG, a virtual xHCI keyboard and
mouse, and no physical disks. QMP drives the same graphics input path for
deterministic interaction; screenshots receive pixel checks for the desktop,
launcher, launched apps, running indicators, Dock restoration, dragging,
resize, fullscreen, menus, crash cleanup, and close/relaunch. Evidence is
recorded under `build/verification/phase9c-smoke/`; Phase 9B host regressions
are under `build/verification/phase9b-regression/` and QEMU captures under
`build/verification/phase9b-smoke/`.

Physical graphics and input hardware remain untested. The launcher intentionally
uses an explicit two-app registry rather than filesystem discovery. The shell
does not include Spaces, rounded corners, magnification, minimize animations,
GPU acceleration, or hardware status APIs.
